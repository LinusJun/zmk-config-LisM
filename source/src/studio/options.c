/* SPDX-License-Identifier: MIT
 * R26 device preferences are independent of the stable keymap image.
 * Host index 0 is USB, 1..5 are the local BLE profiles. */
#include "radio.h"
#include "plus.h"
#include "config.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/keymap.h>
#include <zmk/layout_shift.h>
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <cormoran/os-detection/os_detection.h>
#include <cormoran/zmk/watchdog.h>
#include <string.h>
#ifdef CONFIG_SHIELD_LISM_R
#include <ble_route/mode.h>
#endif

struct options {
    uint8_t version;
    int8_t power[3]; /* owner, left and right */
    char name[16];
    uint8_t map[6], os[6], wheel[8], reverse, os_layer[6], layer_flash;
};
BUILD_ASSERT(sizeof(struct options)==48);
static struct options opts={.version=1,.power={8,8,8},.wheel={0,0,2,3,4}};
static bool malformed;
static bool valid(const struct options *p){
    if(p->version!=1 || p->layer_flash>1 || p->reverse>1 || p->name[15])return false;
    for(unsigned i=0;i<3;i++)if(!lism_power_valid(p->power[i]))return false;
    for(unsigned i=0;i<6;i++)if(p->os[i]>5 || p->map[i]>5 || p->os_layer[i]>8)return false;
    for(unsigned i=0;i<8;i++)if(p->wheel[i]==1 || p->wheel[i]>4)return false;
    for(unsigned i=0;i<16;i++){
        uint8_t c=p->name[i];
        if(c && (c<32 || c>126 || (i && !p->name[i-1])))return false;
    }
    return !p->name[0] || p->name[0]!=' ';
}
static int load(const char *name,size_t length,settings_read_cb read,void *arg){
    if(strcmp(name,"v1"))return -ENOENT;
    struct options p;
    if(length!=sizeof(p) || read(arg,&p,sizeof(p))!=sizeof(p) || !valid(&p)){
        malformed=true;return 0;
    }
    opts=p;return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(lism_options,"lism_options",NULL,load,NULL,NULL);
static uint8_t host(void){
    return zmk_endpoint_get_selected().transport==ZMK_TRANSPORT_USB?0:
        MIN(5,zmk_ble_active_profile_index()+1);
}
static uint8_t os_at(uint8_t i){
    return opts.os[i]?opts.os[i]:zmk_os_detection_current();
}
static void maps(void){
    uint8_t i=host(),x=opts.map[i],os=os_at(i);
    zmk_layout_shift_set_active(ZMK_LAYOUT_SHIFT_MAP(layout_shift_map_us_to_jis), x&1);
    zmk_layout_shift_set_active(ZMK_LAYOUT_SHIFT_MAP(layout_shift_map_swap_ctrl_cmd),
        (x&2) || ((x&4) && (os==ZMK_OS_MACOS || os==ZMK_OS_IOS)));
}
static uint8_t attempts;
static void host_layer(struct k_work *w){
    ARG_UNUSED(w);
#ifdef CONFIG_SHIELD_LISM_R
    if(!lism_ble_direct())return;
#endif
    uint8_t i=host();
    if(i && (!zmk_ble_active_profile_is_connected() || !lism_settings ||
             lism_settings->profile_layers[i-1]))return;
    uint8_t os=os_at(i),layer=os<6?opts.os_layer[os]:0;
    if(!layer)return;
    if(!lism_config_input_idle()){
        if(++attempts<15)k_work_reschedule(k_work_delayable_from_work(w),K_MSEC(200));
        return;
    }
    zmk_keymap_layer_to(layer-1,false);
}
static K_WORK_DELAYABLE_DEFINE(host_job,host_layer);
static int changed(const zmk_event_t *e){
    ARG_UNUSED(e);maps();attempts=0;k_work_reschedule(&host_job,K_MSEC(500));
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_layout,changed);
ZMK_SUBSCRIPTION(lism_layout,zmk_endpoint_changed);
ZMK_SUBSCRIPTION(lism_layout,zmk_ble_active_profile_changed);
ZMK_SUBSCRIPTION(lism_layout,zmk_os_changed);
static int name_error;
static void advertise(struct k_work *w){
    ARG_UNUSED(w);
    char name[17];
    unsigned k=irq_lock();
    strcpy(name,opts.name[0]?opts.name:CONFIG_BT_DEVICE_NAME);
    irq_unlock(k);
    name_error=strcmp(name,bt_get_name())?zmk_ble_set_device_name(name):0;
}
static K_WORK_DELAYABLE_DEFINE(name_job,advertise);
void lism_options_start(void){
    lism_radio_power(opts.power[0]);changed(NULL);
    if(opts.name[0])k_work_reschedule(&name_job,K_MSEC(250));
}
int8_t lism_hand_power(unsigned i){return i<2?opts.power[i+1]:opts.power[0];}
uint8_t lism_wheel_mode(void){
    uint8_t i=zmk_keymap_highest_layer_active();
    return i<8?opts.wheel[i]:0;
}
bool lism_wheel_override(uint8_t layer){return layer==lism_wheel_mode() && layer!=0;}
bool lism_wheel_reverse(void){return opts.reverse;}
extern struct bt_conn *lism_ota_conn(unsigned i,uint16_t *handle);
static void diagnostics(uint8_t *o,size_t *n){
    memset(o,0,80);
    o[0]=1;o[1]=host();o[2]=zmk_os_detection_current();o[3]=lism_applied_tx();
    for(unsigned i=0;i<5;i++){
        uint16_t h=0;
        struct bt_conn *conn=i==4?zmk_ble_active_profile_conn():lism_ota_conn(i,&h);
        o[4+i]=(uint8_t)lism_radio_rssi(conn);
        if(conn)bt_conn_unref(conn);
    }
    uint32_t t;
    o[9]=lism_last_disconnect(&t);sys_put_le32(t,o+10);
    o[14]=name_error!=0;
    for(unsigned i=0;i<6;i++){
        struct zmk_watchdog_incident_record x;
        if(zmk_watchdog_store_get(i,&x))break;
        uint8_t *b=o+16+9*i;
        *b=x.type;sys_put_le32(x.boot_ordinal,b+1);sys_put_le32(x.uptime_s,b+5);o[15]++;
    }
    *n=16+o[15]*9;
}
int lism_options_command(unsigned op,uint32_t expected,const void *data,size_t length,uint8_t *out,size_t *size){
    if(op!=29 && length)return -EINVAL;
    if(op==30){diagnostics(out,size);return 0;}
    if(malformed)return -EBADMSG;
    uint32_t previous=crc32_ieee((void *)&opts,sizeof(opts));
    if(op==29){
        if(expected!=previous)return -ESTALE;
        if(length!=sizeof(opts) || !valid(data))return -EINVAL;
        if(memcmp(data,&opts,sizeof(opts))){
            struct options old=opts;
            int rc=settings_save_one("lism_options/v1",data,length);
            if(rc)return rc;
            unsigned k=irq_lock();memcpy(&opts,data,length);irq_unlock(k);
            if(old.power[0]!=opts.power[0])lism_radio_power(opts.power[0]);
            if(old.power[1]!=opts.power[1] || old.power[2]!=opts.power[2])lism_apply_route();
            if(strcmp(old.name,opts.name))k_work_reschedule(&name_job,K_MSEC(250));
            if(memcmp(old.wheel,opts.wheel,8) || old.reverse!=opts.reverse)lism_pointer_reset();
            maps();
        }
    }
    sys_put_le32(crc32_ieee((void *)&opts,sizeof(opts)),out);
    memcpy(out+4,&opts,sizeof(opts));*size=4+sizeof(opts);return 0;
}

bool lism_layer_flash(void){return opts.layer_flash;}
