/* SPDX-License-Identifier: MIT
 * All state below belongs to the display worker. The radio and HID producer
 * continue writing the original snapshot, even while effects are visible. */
#include "keyview_splash.inc"
enum { KV_TRAILS=3, KV_NO_KEY=255 };
struct kv_effect {
    uint32_t started;
    uint8_t pos,phase,shade;
};
static struct {
    struct kv_effect trail[KV_TRAILS];
    uint32_t popup_started, released;
    uint8_t popup, next, burst;
    bool fading;
} kfx = {.popup=KV_NO_KEY};
/* Use existing structure padding. No per-pixel masks in RAM. */
_Static_assert(sizeof(kfx)==36,"effect static memory budget");
static const uint32_t kv_paint[8]={
    0xff7565,0x56efac,0xb281ff,0xffcb55,0x61baff,0xff75b0,0x9ee75b,0x8095ff
};
static const uint8_t kv_alpha[]={0,232,248,194,138,80,34};
static const uint32_t kv_highlight[8]={
    0x55d3ff,0xffd355,0x93e798,0x78bbff,0xc5abff,0xff8ab0,0xffaf75,0x8cdff6
};
#define KV_PRESS_INK 0x091522
static inline uint64_t kv_bit(unsigned p){return UINT64_C(1)<<p;}
static lv_area_t kv_popup_area(const lv_area_t *a){
    /* Upper three rows end at x=113 and restart at x=166. */
    return kv_area(a->x1+121,a->y1+19,34,36);
}
static inline lv_area_t kv_fx_area(lv_area_t a){
    return kv_area((a.x1+a.x2)/2-32,(a.y1+a.y2)/2-32,64,64);
}
static inline lv_area_t kv_hit_area(lv_area_t full){
    return kv_area(full.x1+10,full.y1+10,44,44);
}
static lv_area_t kv_burst_area(const lv_area_t *a){
    return kv_area(a->x1+112,a->y1+3,52,68);
}
static void kv_puddle(lv_layer_t *dst,lv_area_t area,const lv_image_dsc_t *mask,
                      uint8_t shade,uint8_t opacity){
    lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);
    d.src=mask;d.recolor=lv_color_hex(kv_paint[shade&7]);
    d.recolor_opa=LV_OPA_COVER;d.opa=opacity;
    lv_draw_image(dst,&d,&area);
}
static bool kv_can_animate(unsigned p){
    if((p==33 && (kv.map.modules&1)) || (p==38 && (kv.map.modules&2)) ||
       (p==39 && (kv.map.modules&2) && (kv.flags&KV_LARGE_BALL)))return false;
    return kv.map.names[p][0] || (kv.map.via & kv_bit(p));
}
static uint8_t kv_phase(uint32_t age){
    return age<55?1:age<145?2:age<220?3:age<320?4:age<430?5:age<550?6:0;
}
static uint8_t kv_current(unsigned p){
    for(unsigned i=0;i<KV_TRAILS;i++)
        if(kfx.trail[i].phase && kfx.trail[i].pos==p)return kfx.trail[i].phase;
    return 0;
}
static void kv_clear_fx(void){
    memset(&kfx,0,sizeof(kfx));kfx.popup=KV_NO_KEY;
}
static uint64_t kv_animate(const struct kv_input *in,bool rebuild,bool entering,bool *popup_changed,uint64_t *small){
    if(!rebuild && kfx.popup==KV_NO_KEY && !in->pulse[0] && !in->pulse[1] &&
       !kfx.trail[0].phase && !kfx.trail[1].phase && !kfx.trail[2].phase)return 0;
    uint32_t now=lv_tick_get();
    uint64_t cuts=kv_bits(in->cut),delta=0;
    if(rebuild)kv_clear_fx();
    if(entering)return 0; /* Never play back pulses collected under a hidden page. */
    for(unsigned i=0;i<KV_TRAILS;i++){
        struct kv_effect *fx=&kfx.trail[i];
        if(!fx->phase)continue;
        uint8_t phase=(cuts&kv_bit(fx->pos))?0:kv_phase(now-fx->started);
        if(phase!=fx->phase){delta|=kv_bit(fx->pos);fx->phase=phase;}
    }
    if(kfx.popup!=KV_NO_KEY){
        uint64_t bit=kv_bit(kfx.popup);
        if(!kfx.fading && !(kv_bits(in->down)&bit)){kfx.fading=true;kfx.released=now;}
        if((cuts&bit) || now-kfx.popup_started>=280 || (kfx.fading && now-kfx.released>=100)){
            kfx.popup=KV_NO_KEY;*popup_changed=true;
        }
    }
    /* Keep the center steady under its label. Only dim it at release.
     * A cut must invalidate the entire former stamp immediately. */
    if(kfx.burst){
        uint8_t phase=kfx.trail[KV_TRAILS-1].phase;
        uint8_t next=!phase?0:kfx.popup!=KV_NO_KEY?2:phase<4?5:0;
        if(next!=kfx.burst){kfx.burst=next;*popup_changed=true;}
    }
    /* A single snapshot may include a chord. Each cap stays lit; choose
     * one deterministic label in the empty center for simultaneous edges. */
    uint64_t pulse=kv_bits(in->pulse)&~cuts&((UINT64_C(1)<<KV_BODY)-1);
    if(rebuild && !pulse)pulse=kv.map.via & kv_bits(in->down) & ~cuts;
    while(pulse){
        unsigned p=__builtin_ctzll(pulse);pulse&=pulse-1;
        if(!kv_can_animate(p))continue;
        /* Back-to-front, already sorted when drawing. Reuse a matching
         * or free slot before removing the least recent live puddle. */
        unsigned slot=0;
        for(unsigned j=0;j<KV_TRAILS;j++){
            const struct kv_effect *f=&kfx.trail[j];
            if(f->phase && f->pos==p){slot=j;break;}
            if(!f->phase)slot=j;
        }
        if(kfx.trail[slot].phase)delta|=kv_bit(kfx.trail[slot].pos);
        for(unsigned j=slot+1;j<KV_TRAILS;j++)kfx.trail[j-1]=kfx.trail[j];
        kfx.trail[KV_TRAILS-1]=(struct kv_effect){.started=now,.pos=p,.phase=1,.shade=kfx.next};
        kfx.next=(kfx.next+1)&7;kfx.burst=2;
        /* A repeated or evicted position must erase the previous full mask. */
        if(!(delta&kv_bit(p)))*small|=kv_bit(p);
        delta|=kv_bit(p);
        kfx.popup=p;kfx.popup_started=now;kfx.released=now;
        kfx.fading=!(kv_bits(in->down)&kv_bit(p));
        *popup_changed=true;
    }
    return delta;
}
static const char *kv_via(unsigned p){
    static const char names[][4]={"NAV","MRK","DEV"};
    if(kv.map.active_layer<2 || kv.map.active_layer>4 || !(kv.map.via&kv_bit(p)))return NULL;
    return names[kv.map.active_layer-2];
}
static void kv_popup(lv_layer_t *dst,lv_area_t box){
    unsigned p=kfx.popup;
    const char *label=kv_via(p),*s=kv.map.names[p];
    kv_box(dst,box,kv_highlight[kv.map.active_layer&7u],6,0);
    if(label)kv_text(dst,box,label,&lv_font_montserrat_12,KV_PRESS_INK);
    else if(!s[1])kv_text(dst,box,s,kv_alnum(s[0])?&FG_Medium_20:&cafe_big,KV_PRESS_INK);
    else if(s[0]=='L' && s[1]>='0' && s[1]<='7' && !s[2])kv_text(dst,box,s+1,&kv_layericons,KV_PRESS_INK);
    else if(!s[2] && s[0]=='F')kv_text(dst,box,s,&lv_font_montserrat_14,KV_PRESS_INK);
    else kv_legend(dst,box,s,KV_PRESS_INK);
}
