from pathlib import Path
import shutil
from source_util import replace,function
from prepare_wpm_display import prepare as wpm
from prepare_display_recovery import prepare as recovery
from prepare_palette import install as palette_install

def prepare(display,root):
    recovery(display/'drivers/display/display_st7789v.c')
    folder=display/'boards/shields/prospector_adapter/src/layouts/operator'
    wpm(folder/'wpm_meter.c')
    f=folder/'output.c';s=f.read_text()
    s='#include "'+str(root/'src/ble_route/status.h')+'"\n'+s
    old=function(s,'update_output_widget')
    new=replace(old,'    bool is_usb = (active_transport == ZMK_TRANSPORT_USB);','''    struct lism_status_view remote=lism_ble_status_view();
    for(int i=0;i<ZMK_BLE_PROFILE_COUNT;i++)lv_obj_set_style_border_width(widget->slots[i],0,0);
    if(remote.state!=LISM_STATUS_NONE){
        set_usb_btn_state(widget->usb_btn,false);set_ble_btn_state(widget->ble_btn,false);
        for(int i=0;i<ZMK_BLE_PROFILE_COUNT;i++)set_slot_active(widget->slots[i],false);
        if(remote.state==LISM_STATUS_ONLINE){
            set_ble_btn_state(widget->ble_btn,true);
            lv_obj_set_style_bg_color(widget->ble_btn,lv_color_hex(LISM_STATUS_GREEN),0);
            lv_obj_set_style_bg_color(widget->slots[remote.profile],lv_color_hex(LISM_STATUS_GREEN),0);
        }else if(remote.state==LISM_STATUS_WAITING){
            lv_obj_set_style_border_color(widget->ble_btn,lv_color_hex(LISM_STATUS_GREEN),0);
            lv_obj_set_style_border_color(widget->slots[remote.profile],lv_color_hex(LISM_STATUS_GREEN),0);
            lv_obj_set_style_border_width(widget->slots[remote.profile],2,0);
        }
        return;
    }
    bool is_usb = (active_transport == ZMK_TRANSPORT_USB);''')
    s=replace(s,old,new)
    anchor='static int endpoint_changed_listener(const zmk_event_t *eh) {'
    worker='''static bool output_cache_valid;
static struct lism_status_view output_cached_view;
static uint8_t output_cached_profile;
static enum zmk_transport output_cached_transport;
void lism_ble_output_refresh(void){
    struct lism_status_view view=lism_ble_status_view();
    uint8_t profile=view.state==LISM_STATUS_NONE?active_profile_index:0;
    enum zmk_transport transport=view.state==LISM_STATUS_NONE?active_transport:ZMK_TRANSPORT_BLE;
    if(output_cache_valid && view.state==output_cached_view.state && view.profile==output_cached_view.profile &&
       profile==output_cached_profile && transport==output_cached_transport)return;
    output_cache_valid=true;output_cached_view=view;output_cached_profile=profile;output_cached_transport=transport;
    struct zmk_widget_output *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets,widget,node)update_output_widget(widget);
}
static void output_refresh_work(struct k_work *work){ARG_UNUSED(work);lism_ble_output_refresh();}
K_WORK_DEFINE(output_refresh,output_refresh_work);
'''
    s=replace(s,anchor,worker+anchor)
    loop='''        struct zmk_widget_output *widget;
        SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
            update_output_widget(widget);
        }'''
    for name in ['endpoint_changed_listener','ble_active_profile_changed_listener']:
        old=function(s,name)
        s=replace(s,old,replace(old,loop,'        k_work_submit_to_queue(zmk_display_work_q(),&output_refresh);'))
    f.write_text(s)
    f=folder/'wpm_meter.c';s=f.read_text()
    s=replace(s,'    lv_obj_set_size(widget->obj, 260, 90);','''    lv_obj_set_size(widget->obj,260,84);
    lv_obj_remove_flag(widget->obj,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(widget->obj,LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(widget->obj,lv_color_black(),0);
    lv_obj_set_style_bg_opa(widget->obj,LV_OPA_COVER,0);''')
    s=replace(s,'int bar_height = 90;','int bar_height = 84;')
    s=replace(s,'static void wpm_smooth_work_handler(struct k_work *work) {','''static bool lism_wpm_paused;
static void wpm_smooth_work_handler(struct k_work *work) {
    if(lism_wpm_paused)return;''')
    s=replace(s,'    target_wpm = (float)state.wpm;','''    target_wpm = (float)state.wpm;
    if(lism_wpm_paused)return;''')
    s+='''
/* Only the display work queue touches the widget or its smoothing state. */
void lism_wpm_pause(bool value){
    lism_wpm_paused=value;
    if(!value){
        displayed_wpm=target_wpm;
        peak_position=peak_hold_counter=peak_decay_counter=0;
        int bars=((int)target_wpm*WPM_BAR_COUNT)/WPM_MAX;
        wpm_meter_render(bars>WPM_BAR_COUNT?WPM_BAR_COUNT:bars);
    }
}
'''
    s=s.replace('    lv_obj_align(widget->wpm_label, LV_ALIGN_TOP_LEFT, -7, -9);','    lv_obj_align(widget->wpm_label,LV_ALIGN_TOP_LEFT,-7,0);')
    s=s.replace('    lv_obj_align(widget->layer_label, LV_ALIGN_BOTTOM_RIGHT, 9, 7);','    lv_obj_align(widget->layer_label,LV_ALIGN_BOTTOM_RIGHT,0,0);')
    # Restrict redraws to the meter; no perpetual full-panel refresh.
    s=s.replace('        if (dirty) wpm_meter_render(0);','''        if (dirty) {
            wpm_meter_render(0);struct zmk_widget_wpm_meter *widget;
            SYS_SLIST_FOR_EACH_CONTAINER(&widgets,widget,node)lv_obj_invalidate(widget->obj);
        }''')
    f.write_text(s)
    f=folder/'display_colors.h';s=f.read_text().replace('DISPLAY_COLOR_LAYER_TEXT       0xffffff','DISPLAY_COLOR_LAYER_TEXT       0xe0e0e0').replace('DISPLAY_COLOR_SLOT_TEXT        0xffffff','DISPLAY_COLOR_SLOT_TEXT        0x7b7d93');f.write_text(s)
    f=folder/'status_screen.c';s=f.read_text();s=s.replace('#include <fonts.h>','#include <fonts.h>\nextern void lism_ble_display_create(lv_obj_t *screen,lv_obj_t *meter,lv_obj_t *bar,lv_obj_t *output);')
    s=s.replace('static struct zmk_widget_battery_circles battery_circles_widget;','')
    s=s.replace('10, 42','10, 36').replace('10, 142','10, 130')
    s=s.replace('    zmk_widget_battery_circles_init(&battery_circles_widget, screen);','    /* Telemetry rings are created by the role-aware BLE display. */').replace('    lv_obj_set_pos(zmk_widget_battery_circles_obj(&battery_circles_widget), 11, 170);','')
    s=replace(s,'    return screen;','    lism_ble_display_create(screen,zmk_widget_wpm_meter_obj(&wpm_meter_widget),zmk_widget_layer_display_obj(&layer_display_widget),zmk_widget_output_obj(&output_widget));\n    return screen;');f.write_text(s)

    palette_install(folder,root)
