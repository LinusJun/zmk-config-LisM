/* SPDX-License-Identifier: MIT
 * Actual on-device LVGL grid, extracted on-device model, 20% partial RGB565 VDB.
 * Use separate footer fixtures to catch stale pixels when changing modes. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <lvgl.h>
#include "ble_route/keyview_labels.h"
static struct lism_model model;
static bool page,kv_remote,paused;
static uint8_t prefs;
bool lism_vivid=true;
static unsigned layer,revision=1;
static struct kv_input input;
static unsigned updates, pixels;
static uint16_t fb[240][280],saved[240][280],buf[48*280];
static int zmk_wpm_get_state(void){return 68;}
static int zmk_keymap_layer_default(void){return 0;}
static int zmk_keymap_layer_state(void){return 1u<<layer;}
void lism_wpm_pause(bool p){paused=p;}
uint8_t lism_view_flags(void){return prefs;}
void lism_view_take(struct kv_input *out){
    *out=input;memset(input.pulse,0,8);memset(input.cut,0,8);
}
int lism_view_layout(struct kv_layout *out,uint32_t state,uint8_t base){
    if(out->revision==revision && out->layers==(state|1u))return 0;
    kv_describe(out,&model,revision,state,base);return 1;
}
static lv_obj_t *arcs[3], *icons[3];
static uint8_t ring_count;
#include "ble_route/keyview_draw.inc"
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *m){
    assert(a->x1>=0 && a->x2<280 && a->y1>=0 && a->y2<240);
    int w=a->x2-a->x1+1;
    for(int y=a->y1;y<=a->y2;y++)memcpy(&fb[y][a->x1],m+(y-a->y1)*w*2,w*2);
    updates++;pixels+=(a->y2-a->y1+1)*w;
    lv_display_flush_ready(d);
}
static void step(unsigned t){
    updates=pixels=0;lv_tick_inc(t);lv_timer_handler();lv_refr_now(NULL);
}
static void dump(const char *role,const char *name){
    char file[140];snprintf(file,sizeof(file),"verification/%s-%s.rgb565",role,name);
    FILE *f=fopen(file,"wb");assert(f && fwrite(fb,1,sizeof(fb),f)==sizeof(fb));fclose(f);
}
static lv_obj_t *rect(lv_obj_t *p,int x,int y,int w,int h,unsigned rgb){
    lv_obj_t *o=lv_obj_create(p);lv_obj_remove_style_all(o);
    lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_color(o,lv_color_hex(rgb),0);
    lv_obj_set_style_bg_opa(o,255,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);return o;
}
static void check_modules(void){
    lv_area_t bounds;lv_obj_get_coords(kv.grid,&bounds);
    for(unsigned p=33;p<=38;p+=5){
        lv_area_t a=kv_tile(&bounds,p);
        for(int i=0;i<=a.x2-a.x1;i++){
            assert(!fb[a.y1][a.x1+i] && !fb[a.y2][a.x1+i]);
        }
        for(int i=0;i<=a.y2-a.y1;i++){
            assert(!fb[a.y1+i][a.x1] && !fb[a.y1+i][a.x2]);
        }
        assert(fb[a.y1+11][a.x1+10]);
    }
}
static void check_symbols(const char *role){
    static uint16_t origin[240][280];
    memcpy(origin,fb,sizeof(fb));
    check_modules();
    for(unsigned i=0;i<4;i++){
        kv_edge(&input,42+i,true);step(35);check_modules();
        assert(pixels==21*23);
        kv_edge(&input,42+i,false);step(35);step(35);
        assert(!memcmp(origin,fb,sizeof(fb)));
    }
    kv_edge(&input,38,true);step(35);check_modules();
    assert(pixels==21*23 && memcmp(origin,fb,sizeof(fb)));
    kv_cut(&input,38);step(35);
    assert(!memcmp(origin,fb,sizeof(fb)));
    for(int i=30;i<=41;i++)kv_edge(&input,i,true);
    step(35);check_modules();dump(role,"bottom");
    for(int i=30;i<=41;i++)kv_cut(&input,i);
    step(35);assert(!memcmp(origin,fb,sizeof(fb)));
    struct kv_layout saved_layout=kv.map;
    kv.map.modules=0;memset(kv.map.hold,0,sizeof(kv.map.hold));
    const size_t n=sizeof(kv_symbols_lookup)/sizeof(kv_symbols_lookup[0]);
    assert(n==46);
    lv_area_t grid;lv_obj_get_coords(kv.grid,&grid);
    for(size_t offset=0;offset<n;offset+=42){
        for(unsigned i=0;i<42;i++)
            strcpy(kv.map.names[i],kv_symbols_lookup[(i+offset)%n].name);
        lv_obj_invalidate(kv.grid);step(35);
        if(!offset)dump(role,"symbols");
        for(unsigned p=0;p<42;p++){
            lv_area_t a=kv_tile(&grid,p);
            uint16_t bg=fb[a.y1+1][a.x1+4];
            unsigned ink=0;
            int w=a.x2-a.x1+1,h=a.y2-a.y1+1;
            for(int y=1;y<h-1;y++)for(int x=1;x<w-1;x++){
                if(x==1 || x==w-2 || y==1 || y==h-2){
                    if((x>=4 && x<=w-5) || (y>=4 && y<=h-5))assert(fb[a.y1+y][a.x1+x]==bg);
                }else if(fb[a.y1+y][a.x1+x]!=bg)ink++;
            }
            assert(ink>=22);
        }
    }
    strcpy(kv.map.names[0],"SF12");
    lv_obj_invalidate(kv.grid);step(35);
    kv.map=saved_layout;
    lv_obj_invalidate(kv.grid);step(35);check_modules();
    assert(!memcmp(origin,fb,sizeof(fb)));
    puts("PASS 46 icons, no module boxes, all directions, highlights, restore without stale pixels");
}
/* In the native framebuffer a hint must never become part of the main
 * symbol. Check all tap symbols in their own 21 x 23 tile without markers. */
static void check_centered_bottom(void){
    lv_area_t bounds;lv_obj_get_coords(kv.grid,&bounds);
    struct kv_layout normal=kv.map;
    memset(kv.map.hold,0,sizeof(kv.map.hold));
    lv_obj_invalidate(kv.grid);step(35);
    for(unsigned p=30;p<42;p++){
        if(p==33 || p==38)continue;
        lv_area_t a=kv_tile(&bounds,p);
        int xmin=21,ymin=23,xmax=0,ymax=0;
        for(int y=2;y<=20;y++)for(int x=2;x<=18;x++){
            uint16_t color=fb[a.y1+y][a.x1+x],bg=fb[a.y1+1][a.x1+5];
            /* Ignore the solid face of each role, irrespective of hue. */
            if(abs((color>>11)-(bg>>11))<3 && abs(((color>>5)&63)-((bg>>5)&63))<5 &&
               abs((color&31)-(bg&31))<3)continue;
            if(x<xmin)xmin=x;if(x>xmax)xmax=x;
            if(y<ymin)ymin=y;if(y>ymax)ymax=y;
        }
        assert(xmin<xmax && ymin<ymax);
        assert(abs(xmin+xmax-20)<=1 && abs(ymin+ymax-22)<=1);
    }
    kv.map=normal;lv_obj_invalidate(kv.grid);step(35);
    puts("PASS 10 centered bottom legends including return, delete, escape, space and F keys");
}
static void check_layer_digits(const char *role){
    struct lism_model_binding orig[8];
    lv_area_t bounds;lv_obj_get_coords(kv.grid,&bounds);
    struct lism_model_binding enter=model.bindings[0][37];
    for(int t=0;t<8;t++){
        orig[t]=model.bindings[0][10+t];enter.param1=t;
        model.bindings[0][10+t]=enter;
    }
    revision++;step(35);
    struct kv_layout normal=kv.map;
    static const char *direct[]={"to_layer","momentary_layer","toggle_layer","sticky_layer"};
    for(int t=0;t<8;t++){
        assert(kv.map.hold[10+t]==5+t);
        for(int k=0;k<4;k++){
            kv_name(kv.map.names[t],direct[k],t,0);
            assert(kv.map.names[t][0]=='L' && kv.map.names[t][1]=='0'+t && !kv.map.names[t][2]);
        }
    }
    lv_obj_invalidate(kv.grid);step(35);
    dump(role,"digits");
    for(int t=0;t<8;t++){
        lv_area_t a=kv_tile(&bounds,t),b=kv_tile(&bounds,10+t);
        uint16_t ink=lv_color_to_u16(lv_color_hex(kv_tints()[t].fill));
        kv.map.active_layer=t;
        for(unsigned pressed=0;pressed<2;pressed++){
            if(pressed){kv_edge(&input,t,true);kv_edge(&input,10+t,true);step(35);}
            unsigned main=0,small=0;
            for(int y=0;y<5;y++)for(int x=0;x<3;x++){
                unsigned m=fb[a.y1+9+y][a.x1+11+x]==ink;
                unsigned n=fb[b.y1+19+y][b.x1+3+x]==ink;
                main+=m;small+=n;
                assert(n==m);
            }
            assert(main>=5 && main==small);
            if(pressed){
                assert(fb[b.y1+19][b.x1+2]!=ink);
                assert(fb[b.y1+4][b.x1+2]==lv_color_to_u16(lv_color_hex(KV_PRESSED)));
                assert(fb[a.y1+4][a.x1+1]==lv_color_to_u16(lv_color_hex(KV_PRESSED)));
            }
        }
        kv_cut(&input,t);kv_cut(&input,10+t);step(35);
    }
    for(int i=0;i<8;i++)model.bindings[0][10+i]=orig[i];
    kv.map=normal;revision++;step(35);
    puts("PASS target digits 0..7, one shared palette, idle, matching press color, 4 layer behaviors");
}
static void check_holds_and_color(const char *role){
    static uint16_t origin[240][280];
    memcpy(origin,fb,sizeof(fb));
    static const uint8_t expected[42]={
        [10]=4,[11]=3,[12]=1,[13]=2,[16]=2,[17]=1,[18]=3,[19]=4,
        [30]=9,[34]=7,[35]=8,[36]=8,[37]=7,[41]=9,
    };
    assert(!memcmp(kv.map.hold,expected,sizeof(expected)));
    lv_area_t bounds;lv_obj_get_coords(kv.grid,&bounds);
    for(int p=10;p<42;p++){
        if(!expected[p])continue;
        /* For a fixed layout hint changes must not move the primary ink. */
        lv_area_t a=kv_tile(&bounds,p);
        kv.map.hold[p]=0;
        lv_obj_invalidate(kv.grid);step(35);
        unsigned changed=0;
        for(int y=0;y<240;y++)for(int x=0;x<280;x++){
            if(fb[y][x]==origin[y][x])continue;
            if(x>=a.x1+2 && x<=a.x1+7 && y>=a.y2-7 && y<=a.y2-1){changed++;continue;}
            assert(!"Changing a hold hint must not recolor or shift the keycap");
        }
        assert(changed>=7);
        kv.map.hold[p]=expected[p];lv_obj_invalidate(kv.grid);step(35);
        assert(!memcmp(origin,fb,sizeof(fb)));
    }
    /* Change an actual binding with a held action, remove it, swap a hold
     * layer and restore. Main legends and corner hints must follow revision. */
    struct lism_model_binding a=model.bindings[0][10],del=model.bindings[0][30];
    model.bindings[0][10]=model.bindings[0][13];
    model.bindings[0][30]=model.bindings[0][34];
    revision++;step(35);
    assert(kv.map.hold[10]==2 && kv.map.hold[30]==7 && !strcmp(kv.map.names[10],"F"));
    model.bindings[0][10]=model.bindings[0][14];revision++;step(35);
    assert(!kv.map.hold[10] && !strcmp(kv.map.names[10],"G"));
    model.bindings[0][10]=a;model.bindings[0][30]=del;
    revision++;step(35);assert(!memcmp(origin,fb,sizeof(fb)));
    uint16_t theme[8];
    kv_edge(&input,1,true);
    for(int i=0;i<8;i++){
        layer=i;step(35);assert(kv.map.active_layer==i);
        lv_area_t a=kv_tile(&bounds,1);
        /* Sample inside the keycap rim, outside the dedicated layer plate. */
        theme[i]=fb[a.y1+5][a.x1];
        assert(theme[i]==lv_color_to_u16(lv_color_hex(kv_tints()[i].edge)));
        assert(fb[a.y1+5][a.x1+1]==lv_color_to_u16(lv_color_hex(KV_PRESSED)));
        for(int prev=0;prev<i;prev++)assert(theme[i]!=theme[prev]);
        if(i==1){
            for(int j=10;j<20;j++)assert(!kv.map.hold[j]);
            assert(kv.map.hold[41]==9 && !kv.map.hold[34]);
        }
        if(i==7)assert(!memcmp(kv.map.hold,expected,sizeof(expected)));
    }
    layer=0;kv_cut(&input,1);step(35);
    assert(!memcmp(origin,fb,sizeof(fb)));
    kv_edge(&input,10,true);step(35);dump(role,"home-row");
    kv_cut(&input,10);step(35);assert(!memcmp(origin,fb,sizeof(fb)));
    puts("PASS 8 colors on held key rim, matching Scanner fill, center invariant, 14 hold legends, live remap, fallthrough and clean restoration");
}
int main(int argc,char **argv){
    const char *role=argc>1?argv[1]:"work";
    char path[100];snprintf(path,sizeof(path),"verification/fixtures/%s-model.bin",role);
    FILE *f=fopen(path,"rb");assert(f && fread(&model,1,sizeof(model),f)==sizeof(model));fclose(f);
    assert(model.magic==LISM_MODEL_MAGIC && model.bytes==sizeof(model));
    lv_init();lv_display_t *d=lv_display_create(280,240);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf,NULL,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    lv_obj_t *s=lv_screen_active();lv_obj_remove_style_all(s);
    lv_obj_set_style_bg_opa(s,255,0);lv_obj_set_style_bg_color(s,lv_color_hex(0x090c10),0);
    lv_obj_t *w=rect(s,10,36,260,84,0);
    for(int i=0;i<26;i++)rect(w,i*10+1,0,8,i<13?84:40,i<7?0xc69dbb:0x3b527c);
    lv_obj_t *bar=rect(s,10,130,260,6,0x556699),*output=rect(s,148,170,116,62,0x070e25);
    ring_count=!strcmp(role,"home")?3:2;
    for(unsigned i=0;i<ring_count;i++){
        icons[i]=rect(s,171+36*i,143,26,19,0x567889);
        unsigned size=ring_count==3?40:58;
        arcs[i]=rect(s,11+i*(size+5),172,size,size,0x456aed);
    }
    prefs=KV_ENABLED;
    kv_create(s,w,bar,output);step(202);step(35);
    assert(paused && kv.visible && !strcmp(kv.map.names[0],"Q"));
    lv_area_t grid;lv_obj_get_coords(kv.grid,&grid);
    for(int i=0;i<42;i++){
        lv_area_t k=kv_tile(&grid,i);
        assert(k.x1>=6 && k.x2<=273 && k.y1>=35 && k.y2<=135);
        assert(k.x2-k.x1==(i<30?24:20) && k.y2-k.y1==(i<30?24:22));
        for(int j=0;j<i;j++){
            lv_area_t z=kv_tile(&grid,j);
            assert(z.x2+1<k.x1 || z.y2+1<k.y1);
        }
    }
    assert(kv_tile(&grid,5).x1-kv_tile(&grid,4).x2-1==10);
    assert(kv_tile(&grid,36).x1-kv_tile(&grid,35).x2-1==6);
    assert(lv_obj_get_y(bar)==141 && lv_obj_get_y(output)==173 && lv_obj_get_y(kv.caption)==149);
    assert(lv_obj_get_y(icons[0])==151 && lv_obj_get_y(arcs[0])==(ring_count==3?184:176));
    puts("PASS 42 non-overlapping tiles, 10 px/6 px gutters and live footer positions");
    dump(role,"startup");
    puts("PASS live layout on initial draw without a configuration client");
    prefs=0;step(221);
    assert(!paused && !kv.visible);
    assert(lv_obj_get_y(bar)==130 && lv_obj_get_y(output)==170 && lv_obj_get_x(output)==148);
    assert(lv_obj_get_y(arcs[0])==172 && lv_obj_get_y(icons[0])==143);
    memcpy(saved,fb,sizeof(saved));
    prefs=1;step(210);step(35);
    assert(paused && kv.visible && kv.map.modules==3 && !strcmp(kv.map.names[0],"Q"));
    dump(role,"base");
    assert(fb[40][10]==lv_color_to_u16(lv_color_hex(KV_FACE)));
    assert(kv_accent("B1") && kv_accent("USB") && kv_accent("MM") && !kv_accent("B") && !kv_accent("K"));
    check_centered_bottom();check_layer_digits(role);
    check_holds_and_color(role);
    check_symbols(role);
    kv_edge(&input,0,true);kv_edge(&input,0,false);step(35);
    dump(role,"pressed");
    fprintf(stderr,"short tap shown=%lu pixels=%u updates=%u\n",(unsigned long)kv.keys.shown,pixels,updates);
    assert(kv.keys.shown==1 && pixels==25*25);
    printf("%s tap pixels=%u / 67200, %u flushes\n",role,pixels,updates);
    step(35);assert(kv.keys.shown==1 && !pixels);step(35);assert(!kv.keys.shown && pixels);
    for(int i=0;i<40;i++){step(35);assert(!updates);}
    for(int i=0;i<8;i++){
        layer=i;step(35);printf("%s ",kv.map.title);
        for(int j=0;j<42;j++)printf(" %s",kv.map.names[j]);puts("");
        if(i==4)dump(role,"device");
        if(i==2)dump(role,"nav");
        if(i==3)dump(role,"mark");
    }
    prefs=3;layer=1;kv_edge(&input,2,true);kv_edge(&input,11,true);kv_edge(&input,16,true);
    kv_edge(&input,42,true);step(35);assert(kv.keys.shown>>42==1);
    dump(role,"game");
    assert(!strcmp(kv.map.names[32],"Z")&&!strcmp(kv.map.names[35],"F"));
    kv_cut(&input,42);kv_cut(&input,2);kv_cut(&input,11);step(35);
    assert(kv.keys.shown==(1u<<16));kv_cut(&input,16);step(35);assert(!kv.keys.shown);
    assert(fb[124][219]==0);
    layer=0;model.bindings[0][0]=model.bindings[0][1];revision++;step(35);
    assert(!strcmp(kv.map.names[0],"W"));
    model.modules[0]=model.modules[1]=0;revision++;step(35);
    assert(!kv.map.modules && fb[124][219]!=0);
    page=true;kv_edge(&input,4,true);kv_edge(&input,4,false);step(100);page=false;step(100);
    assert(!kv.keys.shown);
    for(int i=0;i<300;i++){
        for(int p=0;p<58;p++)kv_edge(&input,p,!!(i&1));
        layer=i%8;step(36);
        assert(pixels<=270*103+152*24);
    }
    for(int i=0;i<100;i++){
        for(int p=0;p<46;p++)kv_edge(&input,p,!!(i&1));
        step(36);assert(pixels<=270*103);
    }
    for(int i=0;i<36;i++){
        kv_remote=true;step(220);assert(!kv.visible && !paused && !memcmp(saved,fb,sizeof(fb)));
        kv_remote=false;step(220);assert(kv.visible);
        prefs=0;step(222);assert(!paused && !memcmp(saved,fb,sizeof(fb)));
        prefs=1;step(230);assert(kv.visible);
    }
    lv_mem_monitor_t m;lv_mem_monitor(&m);
    printf("LVGL host peak=%u/%u, free now=%u. PASS short press, idle, 8 layers, dynamic remap, disconnect, covered page, modules, 300 bursts, 100 full chords, 72 restorations\n",
        (unsigned)m.max_used,(unsigned)m.total_size,(unsigned)m.free_size);
    return 0;
}
