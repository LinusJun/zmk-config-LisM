/* SPDX-License-Identifier: MIT
 * Display-queue only. One custom grid and one caption, no framebuffer, no
 * per-button objects. All text lives until the next LVGL timer tick. */
#include "keyview.h"
#include "palette.h"
#include "keyview_font.inc"
#include "keyview_regular.inc"
#include "keyview_gridnik.inc"
#include <misc/lv_area_private.h>
#include "column_words.inc"
#include <core/lv_refr_private.h>
#include <stdio.h>
#include <string.h>
extern void lism_wpm_pause(bool paused);
static struct {
    lv_obj_t *grid,*caption,*meter,*bar,*output;
    struct kv_frame keys;
    struct kv_layout map;
    char speed[12];
    int wpm;
    uint8_t flags;
    bool visible,covered;
} kv;
static lv_area_t kv_area(int x,int y,int w,int h){
    return (lv_area_t){.x1=x,.y1=y,.x2=x+w-1,.y2=y+h-1};
}
/* Left uses columns 0..4 then 0..5. Right uses 1..5 then 0..5.
 * The inner thumb keys have their own columns. The 19 mm option leaves
 * the covered position empty without moving adjacent keys. */
enum { KV_GRID_W=276, KV_GRID_H=103, KV_CAP_W=152, KV_CAP_H=24 };
static lv_area_t kv_tile(const lv_area_t *grid,unsigned p){
    bool thumb=p>=30;
    unsigned row=thumb?3:p/10;
    unsigned i=thumb?p-30:p%10, count=thumb?6:5;
    bool right=i>=count;
    unsigned col=right?i-count+(!thumb):i;
    const int pitch=22;
    const int margin=3;
    int x=right ? grid->x2-margin-20-(5-col)*pitch : grid->x1+margin+col*pitch;
    int y=grid->y1+(1+26*row);
    return kv_area(x,y,21,23);
}
/* Move siblings only on a live/meter transition. The old OPERATOR positions
 * are restored for both WPM and standalone views. Keep slot 5 off the curve. */
static void kv_footer(bool live){
    lv_obj_set_y(kv.bar,live?141:130);
    lv_obj_set_pos(kv.output,live?146:148,live?173:170);
    for(unsigned i=0;i<ring_count;i++){
        lv_obj_set_y(arcs[i],live?(ring_count==3?184:176):172);
        lv_obj_set_y(icons[i],live?151:143);
    }
}
static void kv_box(lv_layer_t *dst,lv_area_t a,uint32_t color,int radius,uint32_t line){
    lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(color);d.radius=radius;
    if(line){d.border_width=1;d.border_color=lv_color_hex(line);}
    lv_draw_rect(dst,&d,&a);
}
static void kv_text(lv_layer_t *dst,lv_area_t a,const char *text,const lv_font_t *font,uint32_t rgb){
    if(!text[0])return;
    lv_draw_label_dsc_t d;lv_draw_label_dsc_init(&d);
    d.text=text;d.font=font;d.color=lv_color_hex(rgb);d.align=LV_TEXT_ALIGN_CENTER;
    int width=a.x2-a.x1+1,len=strlen(text);
    if(len>1){
        int excess=lv_text_get_width(text,len,font,0)-width;
        if(excess>0)d.letter_space=-(excess+len-2)/(len-1);
    }
    a.y1+=(a.y2-a.y1+1-lv_font_get_line_height(font))/2;
    lv_draw_label(dst,&d,&a);
}
/* Icon IDs are private to this font. Keep the model's ASCII names intact. */
LV_FONT_DECLARE(FG_Medium_20);
static bool kv_alnum(char c){return (c>='A' && c<='Z') || (c>='0' && c<='9');}
static void kv_legend(lv_layer_t *dst,lv_area_t k,const char *s,uint32_t ink){
    if(!s[0])return;
    if(!s[1]){
        bool grid=kv_alnum(s[0]);
        kv_text(dst,k,s,grid?&kv_gridnik:&reg_legend_1,ink);return;
    }
    for(unsigned i=0;i<sizeof(kv_symbols_lookup)/sizeof(kv_symbols_lookup[0]);i++){
        if(s[0]==kv_symbols_lookup[i].name[0] && !strcmp(s,kv_symbols_lookup[i].name)){
            kv_text(dst,k,kv_symbols_lookup[i].text,&reg_symbols,ink);
            return;
        }
    }
    kv_text(dst,k,s,!s[2]?&reg_legend_2:!s[3]?&reg_legend_3:&reg_legend_4,ink);
}
/* Keep the existing status strip and palette independent of key animations. */
static const struct kv_palette { uint32_t fill, edge; } kv_colors[8]={
    {0x43f5c1,0x43f5c1}, /* Base */
    {0xffd34d,0xffdd72}, /* Game */
    {0x7fd6ff,0x7fd6ff}, /* Nav */
    {0xff9ecf,0xff9ecf}, /* Mark */
    {0x48efdd,0x48efdd}, /* Device */
    {0xffab67,0xffab67}, /* GameJoystick */
    {0xa7baff,0xa7baff}, /* StickWASD */
    {0xeab0ff,0xeab0ff}, /* Layer 7 */
};
/* Scanner layer IDs 0-7. The strip keeps its R28 hue. */
static const struct kv_palette kv_bright[8]={
    {0xff9b9b,0xff9b9b}, {0xffd93d,0xffd93d}, {0x6bcf7f,0x6bcf7f}, {0x4d96ff,0x4d96ff},
    {0xb19cd9,0xb19cd9}, {0xff6b9d,0xff6b9d}, {0xff9f43,0xff9f43}, {0x87ceeb,0x87ceeb},
};
uint32_t lism_scanner_layer(unsigned index){ return kv_bright[index & 7u].fill; }
static inline const struct kv_palette *kv_tints(void){
    return lism_vivid?kv_bright:kv_colors;
}
/* Match compact display tokens, never a single printable letter. */
static bool kv_accent(const char *s){
    if(!s[0] || !s[1])return false;
    if(!s[2] && (s[0]=='B' || s[0]=='K' || s[0]=='R') && s[1]>='1' && s[1]<='9')return true;
    if(!s[2] && s[0]=='M' && (s[1]=='L' || s[1]=='M' || s[1]=='R'))return true;
    return !strcmp(s,"USB") || !strcmp(s,"BLE") || !strcmp(s,"Rx") || !strcmp(s,"KB");
}
#include "keyview_fx.inc"
static bool kv_intersects(const lv_area_t *a,const lv_area_t *b){
    return a->x2>=b->x1 && a->x1<=b->x2 && a->y2>=b->y1 && a->y1<=b->y2;
}
static void kv_draw(lv_event_t *ev){
    lv_layer_t *dst=lv_event_get_layer(ev);
    lv_obj_t *obj=lv_event_get_target(ev);
    lv_area_t a;lv_obj_get_coords(obj,&a);
    const struct kv_palette *colors=kv_tints();
    const struct kv_palette *tint=&colors[kv.map.active_layer&7u];
    if(obj==kv.caption){
        kv_text(dst,kv_area(a.x1,a.y1,78,24),kv.map.title,&lv_font_montserrat_14,LISM_PAINT(0xdde7f0,tint->fill));
        kv_text(dst,kv_area(a.x1+80,a.y1,72,24),kv.speed,&lv_font_montserrat_12,LISM_PAINT(0xad9aca,LISM_WHITE));
        return;
    }
    const lv_area_t *clip=&dst->_clip_area;
    bool stick=kv.map.modules&1, ball=kv.map.modules&2;
    const uint32_t highlight=kv_highlight[kv.map.active_layer&7u];
    const uint32_t text_white=0xffffff,secondary=0xc9ccd1;
    /* Paint below the caps. LVGL clips the original stamp coordinates to
     * the grid and to each individual partial buffer, including the edges. */
    for(unsigned j=0;j<KV_TRAILS;j++){
        const struct kv_effect *f=&kfx.trail[j];
        if(!f->phase)continue;
        lv_area_t area=kv_fx_area(kv_tile(&a,f->pos));
        const lv_image_dsc_t *stamp=(f->shade&1)?&ink_spread1:&ink_spread0;
        if(f->phase==1){
            area=kv_hit_area(area);
            stamp=(f->shade&1)?&ink_hit1:&ink_hit0;
        }
        if(kv_intersects(&area,clip))kv_puddle(dst,area,stamp,f->shade,kv_alpha[f->phase]);
    }
    const lv_area_t center=kv_burst_area(&a);
    if(kfx.burst && kv_intersects(&center,clip)){
        uint8_t opacity=kv_alpha[kfx.burst];
        kv_puddle(dst,center,&ink_pop0,kfx.next,opacity);
        kv_puddle(dst,center,&ink_pop1,kfx.next+2,opacity);
    }
    /* No cap overlaps this 52-pixel-wide gap. Repaint the label last here,
     * even if the clip was invalidated by an adjacent physical key. */
    if(kfx.popup!=KV_NO_KEY){
        lv_area_t box=kv_popup_area(&a);
        if(kv_intersects(&box,clip))kv_popup(dst,box);
    }
    if(clip->x1>=center.x1 && clip->x2<=center.x2 && clip->y2<a.y1+78)return;
    unsigned dirs=stick?(kv.keys.shown>>42)&15u:0;
    /* Restrict partial updates to the intersecting rows. Include the
     * one-pixel halo even when LVGL splits a strip across a key edge. */
    unsigned first=(unsigned)(clip->y1>a.y1?clip->y1-a.y1:0)/26;
    unsigned last=(unsigned)(clip->y2-a.y1)/26;
    unsigned end=last>=3?KV_BODY:10*(last+1);
    for(unsigned p=first*10;p<end;p++){
        if(p==39 && ball && (kv.flags&KV_LARGE_BALL))continue;
        lv_area_t k=kv_tile(&a,p);
        if(k.x1>clip->x2 || k.x2<clip->x1 || k.y1>clip->y2 || k.y2<clip->y1)continue;
        int x=k.x1, cx=(k.x1+k.x2)/2, cy=(k.y1+k.y2)/2;
        bool on=(kv.keys.shown & (UINT64_C(1)<<p)) || (p==33 && dirs);
        const char *s=kv.map.names[p];
        /* Let the black grid show through the two modules, even on a press.
         * The grid redraws the clip before us so no old keycap can remain. */
        if(p==33 && stick){
            kv_box(dst,kv_area(cx-4,cy-4,9,9),on?highlight:text_white,5,0);
            for(int i=0;i<4;i++){
                static const int8_t dx[]={0,8,0,-8},dy[]={-8,0,8,0};
                kv_box(dst,kv_area(cx-1+dx[i],cy-1+dy[i],3,3),(dirs&(1u<<i))?highlight:0xb4b4b4,1,0);
            }
        }else if(p==38 && ball){
            kv_box(dst,kv_area(cx-8,cy-8,17,17),on?highlight:0xcacaca,9,on?highlight:0xe5e5e5);
            kv_box(dst,kv_area(cx-4,cy-5,5,4),text_white,2,0);
        }else{
            bool blank=!s[0];
            uint8_t hold=kv.map.hold[p];
            const uint32_t ink=text_white, corner=secondary;
            lv_area_t rim=k;
            ++rim.x1; --rim.x2; ++rim.y1;--rim.y2;
            const bool fn=hold>=5||(!blank && s[1] && (s[0]!='F' || s[1]<'0' || s[1]>'9'))||kv_accent(s);
            if(on){
                const uint8_t phase=kv_current(p);
                if(phase==2){rim.x1+=2;rim.x2-=2;rim.y1+=2;rim.y2-=2;}
                else if(phase==1){++rim.x1;--rim.x2;++rim.y1;--rim.y2;}
                kv_box(dst,rim,highlight,4,0);
            }else{
                uint32_t face=blank?0x101214:fn?0x2b3946:0x232529;
                uint32_t edge=blank?0x282a2c:fn?0x445665:0x383b40;
                kv_box(dst,rim,face,4,edge);
            }
            if(on && kv_via(p)){
                kv_legend(dst,k,kv_via(p),KV_PRESS_INK);
                continue;
            }
            /* One static character per code. LVGL keeps these pointers until
             * the deferred draw job has finished. There is no frame allocation. */
            static const char hints[][2]={"A","B","C","D","E","F","G","H","I","J","K","L"};
            if(!on && p>=10 && p<20 && !blank && hold && hold<=4){
                kv_legend(dst,kv_area(x,k.y1,21,15),s,ink);
                kv_text(dst,kv_area(x,k.y2-9,21,8),hints[hold-1],&words,secondary);
                continue;
            }else if(!blank && hold && hold<=4 && !(p>=10 && p<20)){
                kv_text(dst,kv_area(x+13,k.y1+2,6,7),hints[hold-1],&kv_modicons,
                        on?KV_PRESS_INK:corner);
            }else if(!on && !blank && hold>=5 && hold<=12){
                /* Upper-right digit identifies the hold layer. */

                kv_text(dst,kv_area(x+13,k.y1+2,5,7),hints[hold-1],&kv_modicons,
                        secondary);
            }
            /* L0..L7 are reserved for standalone layer actions by kv_name. */
            if(s[0]=='L' && s[1]>='0' && s[1]<='7' && !s[2]){

                kv_text(dst,k,s+1,&kv_layericons,on?KV_PRESS_INK:text_white);
            }else{
                if(!on && hold>=5 && hold<=12){k.y1+=3;k.y2+=3;}
                kv_legend(dst,k,s,on?KV_PRESS_INK:ink);
            }
        }
    }
}
static void kv_update(lv_timer_t *timer){
    if(page){if(!kv.covered)kv_clear_fx();kv.covered=true;return;}
    uint8_t flags=lism_view_flags();
    bool show=(flags & KV_ENABLED) && !kv_remote;
    bool entering=show && (!kv.visible || kv.covered);
    if(show!=kv.visible){
        kv.visible=show;
        kv_footer(show);
        lism_wpm_pause(show);
        if(show){
            lv_obj_add_flag(kv.meter,LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(kv.grid,LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(kv.caption,LV_OBJ_FLAG_HIDDEN);
        }else{
            kv_clear_fx();
            lv_obj_add_flag(kv.grid,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(kv.caption,LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(kv.meter,LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(kv.meter);
        }
        lv_timer_set_period(timer,show?33:200);
    }
    kv.covered=false;
    if(!show)return;
    int changed=lism_view_layout(&kv.map,zmk_keymap_layer_state(),zmk_keymap_layer_default());
    struct kv_input in;lism_view_take(&in);
    uint64_t delta=kv_step(&kv.keys,&in,entering);
    bool rebuild=entering || flags!=kv.flags || changed>0;
    kv.flags=flags;
    bool popup_changed=false;
    uint64_t small=0,animated=kv_animate(&in,rebuild,entering,&popup_changed,&small);
    delta|=animated;
    if(rebuild)lv_obj_invalidate(kv.grid);
    else if(delta || popup_changed){
        if((delta>>42) && (kv.map.modules&1))delta|=UINT64_C(1)<<33;
        /* Pinned LVGL expands lv_obj_invalidate_area to the full widget on
         * untransformed objects. Use the display clip directly, only on this
         * active, fixed-coordinate screen. Coalesce large chords so the
         * invalidation queue never overflows into a full-panel update. */
        if(lv_obj_is_visible(kv.grid)){
            lv_area_t bounds;lv_obj_get_coords(kv.grid,&bounds);
            unsigned areas=0;
            if(popup_changed){
                lv_area_t popup=kv_burst_area(&bounds);
                lv_inv_area(lv_obj_get_display(kv.grid),&popup);
                areas++;
            }
            for(unsigned p=0;p<KV_BODY;p++)if(delta&(UINT64_C(1)<<p)){
                if(++areas>8){lv_obj_invalidate(kv.grid);break;}
                lv_area_t k=kv_tile(&bounds,p);
                if(animated&kv_bit(p)){
                    lv_area_t full=kv_fx_area(k);
                    if(small&kv_bit(p))full=kv_hit_area(full);
                    if(!lv_area_intersect(&k,&bounds,&full))continue;
                }
                lv_inv_area(lv_obj_get_display(kv.grid),&k);
            }
        }
    }
    int wpm=zmk_wpm_get_state();
    if(rebuild || wpm!=kv.wpm){
        kv.wpm=wpm;snprintf(kv.speed,sizeof(kv.speed),"%u WPM",(unsigned)wpm%1000);
        lv_obj_invalidate(kv.caption);
    }
}
static lv_obj_t *kv_panel(lv_obj_t *screen,int x,int y,int w,int h){
    lv_obj_t *o=lv_obj_create(screen);lv_obj_remove_style_all(o);
    lv_obj_set_size(o,w,h);lv_obj_set_pos(o,x,y);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(o,lv_color_black(),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(o,kv_draw,LV_EVENT_DRAW_MAIN,NULL);
    return o;
}
static void kv_create(lv_obj_t *screen,lv_obj_t *meter,lv_obj_t *bar,lv_obj_t *output){
    kv.meter=meter;kv.bar=bar;kv.output=output;
    kv.grid=kv_panel(screen,2,34,KV_GRID_W,KV_GRID_H);
    kv.caption=kv_panel(screen,10,149,KV_CAP_W,KV_CAP_H);
    lv_timer_t *timer=lv_timer_create(kv_update,200,NULL);
    kv_update(timer);
}
