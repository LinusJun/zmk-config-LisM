    uint8_t starting=prefs;
    static uint16_t origin[240][280];
    assert(kv.visible && paused);
    lv_obj_set_style_bg_color(dots[0],lv_color_hex(lism_vivid?lism_scanner_layer(0):DISPLAY_COLOR_LAYER_DOT_ACTIVE),0);step(35);
    memcpy(origin,fb,sizeof(fb));
    lv_area_t a;lv_obj_get_coords(kv.grid,&a);
    for(unsigned p=0;p<42;p++){
        lv_area_t k=kv_tile(&a,p),fx=kv_fx_area(k);
        assert(k.x2-k.x1==20 && k.y2-k.y1==22 && fx.x2-fx.x1==63 && fx.y2-fx.y1==63);
        lv_area_t pop=kv_popup_area(&a);assert(!kv_intersects(&k,&pop));
    }
    snprintf(path,sizeof(path),"verification/r29/%s-%d-%d-%d.raw",role,rows,lism_vivid,!!(prefs&KV_LARGE_BALL));
    FILE *out=fopen(path,"wb");assert(out);run(out);fclose(out);
    assert(!memcmp(origin,fb,sizeof(fb)));
    assert(peak_run<=4*64*64+52*68);
    for(int i=0;i<24;i++){step(33);assert(!pixels);}
    kv_edge(&input,12,true);kv_edge(&input,12,false);
    step(33);assert(kv.keys.shown==KB(12) && kfx.popup==12 && pixels==44*44+52*68);exact();
    step(33);assert(kv.keys.shown==KB(12));exact();
    step(33);assert(kv.keys.shown==0);exact();
    /* Independently require visible pigment well beyond the old 23x25 rim,
     * two colors outside the center label and an opaque cap. */
    {
        lv_area_t key=kv_tile(&a,12),box=kv_popup_area(&a),burst=kv_burst_area(&a);
        int far=0,paint=0;uint16_t lo=0xffff,hi=0;
        for(int y=a.y1;y<=a.y2;y++)for(int x=a.x1;x<=a.x2;x++){
            if(fb[y][x]==origin[y][x])continue;
            if(x<110 && (abs(x-(key.x1+10))>=19||abs(y-(key.y1+11))>=19))far++;
            if(x>=burst.x1&&x<=burst.x2&&y>=burst.y1&&y<=burst.y2 &&
                (x<box.x1||x>box.x2||y<box.y1||y>box.y2)){
                paint++;if(fb[y][x]<lo)lo=fb[y][x];if(fb[y][x]>hi)hi=fb[y][x];
            }
        }
        assert(far>20 && paint>200 && hi>lo);
        assert(fb[box.y1+5][box.x1+5]==lv_color_to_u16(lv_color_hex(kv_highlight[0])));
        uint8_t latest=kfx.trail[KV_TRAILS-1].shade;
        assert(latest!=kfx.next && latest!=((kfx.next+2)&7));
    }
    for(int i=0;i<18;i++){step(33);exact();}
    assert(!memcmp(fb,origin,sizeof(fb)));
    for(unsigned k=0;k<8;k++){
        chord(k,0);step(33);exact();
        for(unsigned pos=0;pos<46;pos++){
            kv_edge(&input,pos,true);step(33);exact();
            if(pos>=42||pos==33||pos==38||(pos==39&&(prefs&KV_LARGE_BALL)))assert(kfx.popup==KV_NO_KEY);
            if(pos==39 && (prefs&KV_LARGE_BALL)){
                lv_area_t b=kv_tile(&a,pos);
                for(unsigned y=b.y1;y<=b.y2;y++)for(unsigned x=b.x1;x<=b.x2;x++)assert(!fb[y][x]);
            }
            kv_cut(&input,pos);step(33);exact();assert(!kv.keys.shown&&kfx.popup==KV_NO_KEY);
        }
    }
    uint64_t prev_down=0,prev_press=0;
    for(unsigned i=0;i<128;i++){
        unsigned p=i%30;chord(0,KB(p)|KB((p+1)%30)|KB((p+5)%30));step(33);exact();
        /* A sub-frame press remains visible for one extra display tick only. */
        uint64_t want=KB(p)|KB((p+1)%30)|KB((p+5)%30);
        assert(kv_bits(input.down)==want && kv.keys.shown==(want|prev_press));
        prev_press=want & ~prev_down;
        prev_down=want;
    }
    for(unsigned i=0;i<2;i++){step(33);exact();assert(kv.keys.shown==prev_down);}
    chord(0,0);step(33);exact();assert(kv.keys.shown==0);
    settle();
    for(unsigned i=0;i<64;i++){
        chord(i%8,(UINT64_C(1)<<46)-1);step(33);exact();
        assert(kv.keys.shown==kv_bits(input.down));settle();
    }
    chord(0,0);step(33);kv_edge(&input,2,true);step(33);
    page=true;step(200);kv_edge(&input,2,false);kv_edge(&input,8,true);kv_edge(&input,8,false);
    page=false;step(33);exact();assert(!memcmp(fb,origin,sizeof(fb)));
    for(unsigned i=0;i<32;i++){
        chord(i%8,KB(i%30));step(33);
        kv_remote=i&1;prefs=kv_remote?starting:0;step(222);exact();assert(!kv.visible&&!paused);
        kv_remote=false;prefs=starting;chord(0,0);step(222);exact();
        assert(kv.visible&&paused&&!memcmp(fb,origin,sizeof(fb)));
    }
    kv_edge(&input,12,true);step(33);kv_cut(&input,12);step(33);exact();
    model.bindings[0][0]=model.bindings[0][1];revision++;step(33);
    assert(!strcmp(kv.map.names[0],"W"));
    model.modules[0]=model.modules[1]=0;revision++;step(33);exact();
    assert(!kv.map.modules && fb[124][219]!=0);
    for(unsigned p=0;p<=100;p++){
        batteries[0]=p;refresh(NULL);step(33);exact();
    }
    extern void trace_peak(const char *file);
    snprintf(path,sizeof(path),"verification/r29/%s-%d-%d-%d.peak",role,rows,lism_vivid,!!(starting&KV_LARGE_BALL));
    trace_peak(path);
    lv_mem_monitor_t m;lv_mem_monitor(&m);
    printf("PASS %s buffer=%u theme=%d large=%d checks=%u peak_local=%u px trace_local=%u flushes=%u host_heap=%u/%u\n",
        role,rows,lism_vivid,!!(starting&KV_LARGE_BALL),verified,peak_run,summed,flushes,(unsigned)m.max_used,(unsigned)m.total_size);
    return 0;
}
