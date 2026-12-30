/* SPDX-License-Identifier: MIT
 * All LVGL work is invoked by its display timer. Bluetooth listeners only
 * update telemetry; no RX thread performs rendering. No RSSI polling. */
#include <lvgl.h>
#include <string.h>
#include <zmk/keymap.h>
#include <zmk/wpm.h>
#include <studio/plus.h>
#include <zephyr/drivers/led.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/split_central_status_changed.h>
#include <zmk/endpoints.h>
#include <zmk/ble.h>
#include <zmk/usb.h>
#include <zephyr/sys/atomic.h>
#include "status.h"
#include "keyview.h"
bool lism_vivid = true;
uint32_t lism_ble_ink = LISM_WHITE;
extern void lism_modifiers_recolor(void);
extern void lism_locks_recolor(void);
extern void lism_wpm_recolor(void);
extern void lism_layers_recolor(void);
extern void lism_output_recolor(void);
static void kv_recolor(void);
LV_FONT_DECLARE(DINish_Medium_24);
static atomic_t connected_mask,battery_seen,direct_intent,direct_until;
static uint8_t batteries[4];
static lv_obj_t *arcs[3],*values[3],*badges[3],*icons[3],*details,*details_text;
static uint8_t shown_role[3]={255,255,255},shown_pct[3];
static bool shown_live[3];
static uint32_t shown_icons[3]={UINT32_MAX,UINT32_MAX,UINT32_MAX};
static bool page, kv_remote;
static uint8_t ring_count;
static int event(const zmk_event_t *ev){
    const struct zmk_peripheral_battery_state_changed *b=as_zmk_peripheral_battery_state_changed(ev);
    if(b && b->source<4){batteries[b->source]=b->state_of_charge;atomic_or(&battery_seen,BIT(b->source));}
    const struct zmk_split_central_status_changed *c=as_zmk_split_central_status_changed(ev);
    if(c && c->slot<CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS){
        if(c->connected){atomic_or(&connected_mask,BIT(c->slot));if(c->slot==1){atomic_clear(&direct_intent);lism_ble_status_clear();}}
        else {atomic_and(&connected_mask,~BIT(c->slot));atomic_and(&battery_seen,~BIT(c->slot));}
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_ble_display,event);
ZMK_SUBSCRIPTION(lism_ble_display,zmk_peripheral_battery_state_changed);
ZMK_SUBSCRIPTION(lism_ble_display,zmk_split_central_status_changed);
void lism_ble_ui_mode(bool direct){atomic_set(&direct_until,k_uptime_get_32()+30000);atomic_set(&direct_intent,direct);}
static lv_obj_t *label(lv_obj_t *parent,const char *text,int x,int y,const lv_font_t *font){
    lv_obj_t *o=lv_label_create(parent);lv_label_set_text(o,text);lv_obj_set_pos(o,x,y);
    lv_obj_set_style_text_font(o,font,0);lv_obj_set_style_text_color(o,lv_color_hex(LISM_PAINT(0x7b7d93,0xe1f2ff)),0);return o;
}
static lv_obj_t *box(lv_obj_t *parent,int x,int y,int w,int h,int border){
    lv_obj_t *o=lv_obj_create(parent);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_border_width(o,border,0);
    lv_obj_set_style_border_color(o,lv_color_hex(LISM_SUBTLE),0);lv_obj_set_style_radius(o,2,0);return o;
}
static void icon_tint(lv_obj_t *obj,uint32_t c){
    for(unsigned i=0;i<ARRAY_SIZE(icons);i++)if(icons[i]==obj){
        if(shown_icons[i]==c)return;
        shown_icons[i]=c;break;
    }
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++){
        lv_obj_t *p=lv_obj_get_child(obj,i);lv_obj_set_style_border_color(p,lv_color_hex(c),0);
        if(lv_obj_get_style_bg_opa(p,0))lv_obj_set_style_bg_color(p,lv_color_hex(c),0);
    }
}
static uint8_t old_power=255;
uint8_t lism_screen_duty(void){return old_power;}
static void refresh(lv_timer_t *timer){
    static uint8_t old_page=255;
    uint8_t power=lism_backlight();
    if(power!=old_power && !led_set_brightness(DEVICE_DT_GET_ONE(pwm_leds),DT_NODE_CHILD_IDX(DT_NODELABEL(disp_bl)),power))old_power=power;
    if(lism_settings && old_page!=lism_settings->page){
        old_page=lism_settings->page;page=old_page;
        if(page)lv_obj_remove_flag(details,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);
    }
    /* Flush all color caches on a palette edge, including inactive widgets.
     * This stays on the existing LVGL timer and does no work per key event. */
    const bool vivid=lism_view_vivid();
    if(vivid!=lism_vivid){
        lism_vivid=vivid;
        memset(shown_role,0xff,sizeof(shown_role));
        lism_modifiers_recolor();
        lism_locks_recolor();
        lism_wpm_recolor();
        lism_layers_recolor();
        lism_output_recolor();
        kv_recolor();
        lv_obj_set_style_text_color(details_text,lv_color_hex(LISM_PAINT(0x7b7d93,0xe1f2ff)),0);
    }
    ARG_UNUSED(timer);unsigned mask=atomic_get(&connected_mask),seen=atomic_get(&battery_seen);
    for(unsigned i=0;i<ring_count;i++){
        unsigned role=i==2 && !(mask&BIT(2)) && (mask&BIT(3))?3:i;
        bool live=(mask&BIT(role)) && (seen&BIT(role));uint8_t pct=MIN(batteries[role],100);
        if(shown_role[i]==role && shown_pct[i]==pct && shown_live[i]==live)continue;
        shown_role[i]=role;shown_pct[i]=pct;shown_live[i]=live;
        uint32_t color=live?(pct<=20?0xc08040:0x54806c):0x383c42;
        uint32_t track=live?(pct<=20?0x584028:0x2a4036):0x282c30;
        if(lism_vivid){
            color=live?lism_scanner_battery(pct):0x657080;
            track=live?0x242a32:0x20252b;
        }
        lv_obj_set_style_arc_color(arcs[i],lv_color_hex(track),LV_PART_MAIN);
        lv_obj_set_style_arc_color(arcs[i],lv_color_hex(color),LV_PART_INDICATOR);lv_arc_set_value(arcs[i],live?pct:0);
        unsigned width=live?(ring_count==3?4:6):2;
        lv_obj_set_style_arc_width(arcs[i],width,LV_PART_MAIN);lv_obj_set_style_arc_width(arcs[i],width,LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(badges[i],lv_color_hex(LISM_PAINT(color,0x000000)),0);
        lv_obj_set_style_text_color(values[i],lv_color_hex(LISM_PAINT(0x000000,color)),0);
        if(live)lv_label_set_text_fmt(values[i],"%u",pct);else lv_label_set_text(values[i],"-");
        lv_obj_align(values[i],LV_ALIGN_CENTER,0,0);
    }
    bool requested=atomic_get(&direct_intent) && (int32_t)(atomic_get(&direct_until)-k_uptime_get_32())>0;
    if(mask&BIT(1))lism_ble_status_clear();
    struct lism_status_view remote=lism_ble_status_view();
    bool observed=remote.state!=LISM_STATUS_NONE;
    kv_remote=observed;
    struct zmk_endpoint_instance ep=zmk_endpoint_get_selected();
    bool host=ep.transport==ZMK_TRANSPORT_USB?zmk_usb_is_hid_ready():zmk_ble_active_profile_is_connected();
    /* Use the existing host sample. is_open() reads the local bond table.
     * A change in link state need not change the selected slot or transport. */
    if(lism_vivid && !observed && ep.transport==ZMK_TRANSPORT_BLE){
        uint32_t ink=host?LISM_BLE_ONLINE_INK:zmk_ble_active_profile_is_open()?LISM_WHITE:LISM_BLUE;
        if(ink!=lism_ble_ink){lism_ble_ink=ink;lism_output_recolor();}
    }
    icon_tint(icons[0],!observed && host && (mask&3)?LISM_PAINT(0xb1e5f0,0xe0e7ef):LISM_SUBTLE);
    icon_tint(icons[1],remote.state==LISM_STATUS_ONLINE?LISM_STATUS_GREEN:
        remote.state==LISM_STATUS_WAITING?LISM_WAIT:
        !observed && requested && (k_uptime_get_32()/500)%2?LISM_WAIT:LISM_SUBTLE);
    lism_ble_output_refresh();
    if(icons[2])icon_tint(icons[2],mask&12?LISM_PAINT(0xb1e5f0,0xe0e7ef):LISM_SUBTLE);
    if(page){
        char standalone[60];
        if(remote.state==LISM_STATUS_ONLINE || remote.state==LISM_STATUS_WAITING)
            snprintf(standalone,sizeof(standalone),"Standalone: BLE %u %s",remote.profile+1,remote.state==LISM_STATUS_ONLINE?"connected":"waiting");
        else snprintf(standalone,sizeof(standalone),"Standalone: %s",remote.state==LISM_STATUS_STALE?"status unavailable":requested?"requested":"not observed");
        char lines[280];snprintf(lines,sizeof(lines),"%s\n\nLeft: %s\nRight: %s\n%s\n%s\n\nDevice + screen key: back",
            IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)?"HOME / BLE":"WORK / BLE",mask&1?"connected":"offline",mask&2?"connected":"offline",
            IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)?(mask&12?"Joystick: connected":"Joystick: offline"):"Left / right only",
            standalone);
        lv_label_set_text(details_text,lines);
    }
}
void lism_ble_screen_toggle(void){if(!details)return;lism_plus_activity();page=!page;if(page)lv_obj_remove_flag(details,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);refresh(NULL);}
#include "keyview_draw.inc"
static void kv_recolor(void){
    lv_obj_invalidate(kv.grid);
    lv_obj_invalidate(kv.caption);
}
void lism_ble_display_create(lv_obj_t *screen,lv_obj_t *meter,lv_obj_t *bar,lv_obj_t *output){
    ring_count=IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)?3:2;
    for(unsigned i=0;i<ring_count;i++){
        int d=ring_count==3?40:58,x=11+i*(ring_count==3?44:66),badge=ring_count==3?21:25;
        arcs[i]=lv_arc_create(screen);lv_obj_set_size(arcs[i],d,d);lv_obj_set_pos(arcs[i],x,172);
        lv_obj_remove_style(arcs[i],NULL,LV_PART_KNOB);lv_obj_remove_flag(arcs[i],LV_OBJ_FLAG_CLICKABLE);
        lv_arc_set_rotation(arcs[i],0);lv_arc_set_bg_angles(arcs[i],270,180);lv_arc_set_range(arcs[i],0,100);
        lv_obj_set_style_arc_width(arcs[i],2,LV_PART_MAIN);lv_obj_set_style_arc_width(arcs[i],2,LV_PART_INDICATOR);
        badges[i]=box(arcs[i],0,0,badge,badge,0);lv_obj_set_style_bg_opa(badges[i],LV_OPA_COVER,0);
        values[i]=label(badges[i],"-",0,0,ring_count==3?&lv_font_montserrat_14:&DINish_Medium_24);
        lv_obj_set_style_text_color(values[i],lv_color_black(),0);
        lv_obj_set_style_text_letter_space(values[i],-1,0);lv_obj_align(values[i],LV_ALIGN_CENTER,0,0);
    }
    icons[0]=box(screen,171,143,26,19,0);box(icons[0],6,5,14,13,2);box(icons[0],9,0,8,7,2);
    icons[1]=box(screen,206,143,28,19,0);box(icons[1],0,2,27,15,1);
    for(unsigned r=0;r<2;r++)for(unsigned c=0;c<5;c++)box(icons[1],3+c*5,5+r*5,3,3,1);
    if(IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)){
        icons[2]=box(screen,243,143,26,19,0);box(icons[2],3,13,22,4,1);box(icons[2],12,5,3,10,1);box(icons[2],9,0,9,8,2);
    }
    kv_create(screen,meter,bar,output);
    details=box(screen,0,0,280,240,0);lv_obj_set_style_bg_color(details,lv_color_black(),0);lv_obj_set_style_bg_opa(details,LV_OPA_COVER,0);
    details_text=label(details,"",15,20,&lv_font_montserrat_14);lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(refresh,250,NULL);refresh(NULL);
}
