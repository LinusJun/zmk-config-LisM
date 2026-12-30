static unsigned verified;
static void exact(void){
    unsigned last_pixels=pixels,last_updates=updates;
    memcpy(saved,fb,sizeof(fb));
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    if(memcmp(saved,fb,sizeof(fb))){
        for(int y=0;y<240;y++)for(int x=0;x<280;x++)
            if(saved[y][x]!=fb[y][x]){
                fprintf(stderr,"incremental mismatch %d at %d,%d %04x vs %04x layer=%u ticks=%u\n",verified,x,y,saved[y][x],fb[y][x],layer,lv_tick_get());
                abort();
            }
    }
    pixels=last_pixels;updates=last_updates;verified++;
}
static void chord(unsigned next,uint64_t bits){
    if(layer!=next){
        layer=next;
        for(unsigned i=0;i<8;i++)
            lv_obj_set_style_bg_color(dots[i],lv_color_hex(i==layer?(lism_vivid?lism_scanner_layer(i):DISPLAY_COLOR_LAYER_DOT_ACTIVE):DISPLAY_COLOR_LAYER_DOT_INACTIVE),0);
    }
    for(unsigned p=0;p<KV_COUNT;p++){
        bool want=(bits>>p)&1;
        if(want!=((kv_bits(input.down)>>p)&1))kv_edge(&input,p,want);
    }
}
#define KB(pos) (UINT64_C(1)<<(pos))
static void settle(void){
    for(unsigned p=0;p<KV_COUNT;p++)kv_cut(&input,p);
    step(35);exact();
    assert(!kv.keys.shown && kfx.popup==KV_NO_KEY);
    for(int i=0;i<KV_TRAILS;i++)assert(!kfx.trail[i].phase);
}
static unsigned peak_run,summed,flushes;
static void scene(FILE *f,unsigned frames,unsigned l,uint64_t keys){
    unsigned old=layer;
    chord(l,keys);
    for(unsigned i=0;i<frames;i++){
        step(33);
        assert(kv.keys.shown==keys);
        if(i||old==layer){
            if(pixels>peak_run)peak_run=pixels;
            summed+=pixels;flushes+=updates;
        }
        exact();
        assert(fwrite(fb,sizeof(fb),1,f)==1);
    }
}
static void status(unsigned num, unsigned active){
    for(unsigned i=0;i<5;i++){
        set_slot_active(slots[i],i==num,i);
        lv_color_t c=lv_obj_get_style_text_color(lv_obj_get_child(slots[i],0),0);
        assert(lv_color_to_u32(c)==lv_color_to_u32(lv_color_hex(i==num?lism_slot_ink(i):LISM_PAINT(0,DISPLAY_COLOR_SLOT_TEXT))));
        for(unsigned j=0;j<i;j++)assert(lism_slot_ink(i)!=lism_slot_ink(j));
    }
    for(unsigned i=0;i<6;i++){
        uint32_t color=i==5?COLOR_NUM_ACTIVE:i==4?COLOR_CAPS_ACTIVE:DISPLAY_COLOR_MOD_ACTIVE;
        lv_obj_set_style_text_color(mods[i],lv_color_hex((active&(1u<<i))?color:DISPLAY_COLOR_MOD_INACTIVE),0);
    }
    step(1);exact();
}
static void run(FILE *f){
    scene(f,25,0,0);
    scene(f,5,0,KB(11));scene(f,17,0,0);
    const unsigned letters[]={16,12,15,12,24,2,6};
    for(unsigned i=0;i<sizeof(letters)/sizeof(*letters);i++)scene(f,4,0,KB(letters[i]));
    scene(f,24,0,0);
    status(1,0x3f);
    scene(f,12,0,KB(21));scene(f,14,0,KB(21)|KB(22));scene(f,20,0,0);
    status(2,0x20);
    scene(f,14,2,KB(34));scene(f,11,2,KB(34)|KB(2));scene(f,13,2,KB(34)|KB(2)|KB(11));
    scene(f,6,2,KB(34));scene(f,10,0,0);
    status(3,0x20);
    scene(f,12,4,KB(30));scene(f,6,4,KB(30)|1);scene(f,19,1,0);
    status(4,0x20);
    scene(f,11,1,KB(2));scene(f,20,1,KB(2)|KB(13));scene(f,15,1,0);
    scene(f,8,1,KB(31));status(0,0x20);scene(f,10,0,0);
}
