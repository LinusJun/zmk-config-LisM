"""Create a desktop LVGL replay. Read the compiled role's OPERATOR source.
The keymap, task timing, display code and fonts come from this workspace.
Only host inputs and state (BLE, batteries, WPM, key events) are simulated.
"""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
src=root/'source/src'
op=root/'workspace/display-work/boards/shields/prospector_adapter/src/layouts/operator'
def part(file,start,end=None):
    text=file.read_text()
    i=text.index(start)
    return text[i:text.index(end,i) if end else None]+'\n'

fixture=Path(__file__).with_name('main.c')
dis=src/'ble_route/display.c'
mod=op/'modifier_indicator.c'
out=op/'output.c'
dot=op/'layer_display.c'
locks=src/'prospector_lock_indicators.c'
code=part(fixture,'#include <assert.h>','#include "ble_route/keyview_draw.inc"').replace('return 68;', 'return sim_wpm;').replace('static int zmk_wpm_get_state','static int sim_wpm;\nstatic int zmk_wpm_get_state')
code=code[:code.index('static lv_obj_t *arcs[3]')]
code+=r'''
#include "display_colors.h"
LV_FONT_DECLARE(FG_Medium_20);
LV_FONT_DECLARE(DINish_Medium_24);
#define IS_ENABLED(x) (x)
#define CONFIG_LISM_HOME_JOYSTICKS home
#define ZMK_BLE_PROFILE_COUNT 5
#define LAYER_DOT_COUNT 8
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(x[0]))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define BIT(x) (1u<<(x))
#define atomic_get(x) (*(x))
#define ARG_UNUSED(x) (void)(x)
static unsigned connected_mask, battery_seen;
static bool home;
#include "ble_route/palette.h"
uint32_t lism_ble_ink=LISM_BLE_ONLINE_INK;
static uint8_t batteries[4]={84,67,52,0};
static void refresh(lv_timer_t *timer);
'''
code+=part(dis,'static lv_obj_t *arcs','static bool page')
code+=part(dis,'static uint8_t ring_count','static int event(')
code+='#include "ble_route/keyview_draw.inc"\n'
code+=part(dis,'static lv_obj_t *label','static uint8_t old_power')
code+='static void refresh(lv_timer_t *timer){\n'+part(dis,'ARG_UNUSED(timer);','    bool requested=')
code+='''icon_tint(icons[0],LISM_PAINT(0xb1e5f0,0xe0e7ef));icon_tint(icons[1],LISM_SUBTLE);
if(icons[2])icon_tint(icons[2],LISM_PAINT(0xb1e5f0,0xe0e7ef));}
'''
code+=part(dis,'void lism_ble_display_create','    details=box(')+'    refresh(NULL);\n}\n'
code+=part(mod,'static lv_obj_t *create_mod_label','int zmk_widget_modifier_indicator_init')
code+=part(locks,'#define COLOR_INACTIVE LISM_SUBTLE','#else')
code+=part(locks,'static void create_separator','static bool create_lock_indicator_row')
code+=part(out,'static void set_usb_btn_state','static void update_output_widget')
code+=part(out,'static lv_obj_t *create_toggle_btn','int zmk_widget_output_init')
code+=part(fixture,'static void flush','static void check_modules')
code+=r'''
static lv_obj_t *dots[8], *mods[6], *slots[5];
static void decorate(lv_obj_t *screen,lv_obj_t *w){
    const char *titles[6]={"GUI","ALT","CTL","SFT","CAP","NUM"};
    lv_obj_t *row=rect(screen,10,8,260,24,0);
    lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    for(int i=0;i<6;i++){
        if(i)create_separator(row);
        mods[i]=create_mod_label(row,titles[i]);
    }
    lv_obj_t *bar=rect(screen,10,130,260,6,0);
'''
code+=part(dot,'    int dot_width','    sys_slist_append').replace('widget->dots','dots').replace('widget->obj','bar')
code+='    lv_obj_t *output=rect(screen,148,170,116,62,0);lv_obj_t *usb_btn,*ble_btn;\n'
code+=part(out,'    widget->usb_btn = create_toggle_btn','    if (sys_slist_is_empty').replace('widget->obj','output').replace('widget->','')
code+=r'''
    set_usb_btn_state(usb_btn,home);set_ble_btn_state(ble_btn,!home);
    for(int i=0;i<5;i++)set_slot_active(slots[i],!i,i);
    lv_obj_set_style_text_color(mods[5],lv_color_hex(COLOR_NUM_ACTIVE),0);
    lism_ble_display_create(screen,w,bar,output);
}
static FILE *trace;
static void frame(unsigned ms, unsigned next, int key, int wpm){
    static int previous=-1;
    if(previous>=0)kv_edge(&input,previous,false);
    if(key>=0)kv_edge(&input,key,true);
    previous=key;layer=next;sim_wpm=wpm;
    for(unsigned i=0;i<8;i++)
        lv_obj_set_style_bg_color(dots[i],lv_color_hex(i==layer?(lism_vivid?lism_scanner_layer(i):DISPLAY_COLOR_LAYER_DOT_ACTIVE):DISPLAY_COLOR_LAYER_DOT_INACTIVE),0);
    lv_obj_set_style_text_color(mods[3],lv_color_hex(layer==1&&key==10?DISPLAY_COLOR_MOD_ACTIVE:DISPLAY_COLOR_MOD_INACTIVE),0);
    step(35);step(35);step(35);
    assert(kv.visible && !kv_remote && kv.keys.shown==(key<0?0:UINT64_C(1)<<key));
    assert(fwrite(&ms,4,1,trace)==1 && fwrite(fb,1,sizeof(fb),trace)==sizeof(fb));
}
'''
code+=part(fixture,'int main(int argc','    for(int i=0;i<26;').replace('0x090c10','0x000000').replace('lv_obj_t *s=lv_screen_active();','lv_display_set_theme(d,NULL);lv_obj_t *s=lv_screen_active();')
code+=r'''
    lism_vivid=(argc<3);
    home=!strcmp(role,"home");connected_mask=battery_seen=home?7:3;
    prefs=KV_ENABLED|KV_LARGE_BALL;
    decorate(s,w);step(220);step(35);
    snprintf(path,sizeof(path),"verification/%s-%s.frames",role,lism_vivid?"screen":"classic");
    trace=fopen(path,"wb");assert(trace);
    frame(1150,0,-1,0);
    const int letters[]={18,7,11,26}; /* L I S M */
    for(int i=0;i<4;i++){frame(280,0,letters[i],10*(i+1));frame(100,0,-1,10*(i+1));}
    frame(450,0,34,45);frame(140,0,-1,45);
    frame(460,0,37,46);frame(140,0,-1,46);
    frame(440,0,32,46);frame(140,0,-1,46);
    frame(440,0,30,46);frame(240,0,-1,46);
    frame(390,0,31,46);frame(390,0,40,46);frame(270,0,-1,46);
    for(int i=42;i<=45;i++)frame(300,0,i,46);
    frame(410,0,-1,46);
    frame(900,2,-1,40);frame(410,2,11,40);frame(440,2,31,40);frame(280,2,-1,40);
    frame(800,1,-1,32);frame(400,1,2,32);frame(430,1,10,32);
    for(int key=16;key<=18;key++){frame(480,1,key,32);frame(150,1,-1,32);}
    frame(580,1,-1,32);
    for(int i=0;i<8;i++)frame(750,i,1,24);
    frame(1000,0,-1,24);
    fclose(trace);
    if(!lism_vivid){printf("PASS %s classic replay\n",role);return 0;}
    for(unsigned p=0;p<=100;p++){
        batteries[0]=p;refresh(NULL);
        uint32_t rgb=p>=80?0x00cc66:p>=60?0x66cc00:p>=40?0xffcc00:p>=20?0xff8800:0xff3333;
        assert(lv_color_to_u16(lv_obj_get_style_text_color(values[0],0))==lv_color_to_u16(lv_color_hex(rgb)));
        assert(lv_color_to_u16(lv_obj_get_style_bg_color(badges[0],0))==0);
        assert(lv_color_to_u16(lv_obj_get_style_arc_color(arcs[0],LV_PART_INDICATOR))==lv_color_to_u16(lv_color_hex(rgb)));
    }
    connected_mask&=~1u;refresh(NULL);
    assert(!strcmp(lv_label_get_text(values[0]),"-"));
    connected_mask|=1u;batteries[0]=84;refresh(NULL);
    assert(!strcmp(lv_label_get_text(values[0]),"84"));
    printf("PASS %s 101 battery levels, offline, online\n",role);
    /* The widget-mode test has intentionally conspicuous rectangular
     * sentinels. Repeat with the real footer and a partially updated screen,
     * comparing the result of each transition with a clean full redraw. */
    for(unsigned i=0;i<26;i++)
        rect(w,1+i*10,0,8,i<13?84:40,i<7?0xc69dbb:0x3b527c);
    for(unsigned i=0;i<32;i++){
        if(i&1)kv_remote=true;
        else prefs=0;
        step(225);step(35);
        assert(!kv.visible && !paused);
        assert(lv_obj_get_y(kv.bar)==130 && lv_obj_get_y(kv.output)==170);
        assert(lv_obj_get_x(kv.output)==148 && lv_obj_get_y(icons[0])==143);
        assert(lv_obj_get_y(arcs[0])==172);
        memcpy(saved,fb,sizeof(fb));lv_obj_invalidate(s);step(35);
        assert(!memcmp(saved,fb,sizeof(fb)));
        kv_remote=false;prefs=KV_ENABLED|((i&2)?KV_LARGE_BALL:0);
        kv_edge(&input,i,true);layer=i%8;
        step(225);step(35);
        assert(kv.visible && paused && kv.keys.shown==(UINT64_C(1)<<i));
        assert(lv_obj_get_y(kv.bar)==141 && lv_obj_get_y(kv.output)==173);
        assert(lv_obj_get_x(kv.output)==146 && lv_obj_get_y(icons[0])==151);
        assert(lv_obj_get_y(arcs[0])==(home?184:176));
        memcpy(saved,fb,sizeof(fb));lv_obj_invalidate(s);step(35);
        assert(!memcmp(saved,fb,sizeof(fb)));
        kv_cut(&input,i);step(35);
        assert(pixels==(i<30?625:483));
    }
    lv_mem_monitor_t mon;lv_mem_monitor(&mon);
    printf("PASS %s 64 full footer comparisons, no missed invalidation, simulated peak %u / %u bytes\n",
        role,(unsigned)mon.max_used,(unsigned)mon.total_size);
printf("PASS %s 280x240 RGB565 replay\n",role);
}
'''
(root/'verification/replay.c').write_text(code)
