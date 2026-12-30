/* SPDX-License-Identifier: MIT */
#include "game_hold.h"
#include "model.h"
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/behavior.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <lism_disconnect.h>
#include <errno.h>
#include <string.h>

/* Keep the native KP press and release path intact. A latch contributes a
 * usage only to the outgoing copy of the report, never the physical bitmap.
 * Clearing it cannot release a key that another binding is still holding. */
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_HID_REPORT_TYPE_HKRO) && !IS_ENABLED(CONFIG_ZMK_USB_BOOT));
#define WINDOW_MS 250u
#define ENABLED 0x8000u
#define DURATION 0x7fffu
#define DEFAULT_DURATION_MS 1500u
#define DEFAULT_KEY (ENABLED | DEFAULT_DURATION_MS)
#define DISABLED_PAIR ((DEFAULT_DURATION_MS<<16)|DEFAULT_DURATION_MS)
static const uint8_t usage[2]={0x09,0x1d}; /* F, Z */
static uint32_t prefs=(DEFAULT_KEY<<16)|DEFAULT_KEY;
enum phase { IDLE, FIRST_DOWN, WAIT_SECOND, SECOND_DOWN };
struct hold {
    uint32_t first, until;
    uint8_t source, phase, latch_source;
    /* Timing of a new pair is independent of an existing synthetic hold. */
    bool latched;
};
static struct hold keys[2];
static void timeout(struct k_work *);
static K_WORK_DELAYABLE_DEFINE(expiry,timeout);
static bool future(uint32_t t,uint32_t now){return (int32_t)(t-now)>0;}
static bool valid_pair(uint32_t pair){
    for(unsigned i=0;i<2;i++){
        uint16_t ms=(pair>>(16*i))&DURATION;
        if(ms<500 || ms>5000 || ms%100)return false;
    }
    return true;
}
/* Called under irq_lock on this single-core target. There is only one work
 * item. A stale wakeup can only re-evaluate the latest absolute deadlines. */
static void schedule(uint32_t now){
    uint32_t min_ms=UINT32_MAX;
    for(unsigned i=0;i<2;i++)if(keys[i].latched){
        uint32_t remain=future(keys[i].until,now)?keys[i].until-now:0;
        if(remain<min_ms)min_ms=remain;
    }
    if(min_ms!=UINT32_MAX)k_work_reschedule(&expiry,K_MSEC(min_ms));
}
static void flush(void){zmk_endpoint_send_report(HID_USAGE_KEY);}
static void timeout(struct k_work *work){
    ARG_UNUSED(work);
    bool send=false;
    unsigned k=irq_lock();
    uint32_t now=k_uptime_get_32();
    for(unsigned i=0;i<2;i++)if(keys[i].latched && !future(keys[i].until,now)){
        keys[i].latched=false;send=true;
    }
    schedule(now);irq_unlock(k);
    if(send)flush();
}
void lism_game_overlay(uint8_t *codes,size_t count){
    unsigned k=irq_lock();
    uint32_t now=k_uptime_get_32();
    for(unsigned i=0;i<2;i++){
        if(!keys[i].latched || !future(keys[i].until,now))continue;
        if(memchr(codes,usage[i],count))continue;
        uint8_t *slot=memchr(codes,0,count);
        if(slot)*slot=usage[i];
        else { keys[i].latched=false; keys[i].phase=IDLE; } /* Never displace a real key or resume later. */
    }
    irq_unlock(k);
}
void lism_game_forget_taps(void){
    unsigned k=irq_lock();
    for(unsigned i=0;i<2;i++)if(keys[i].phase==WAIT_SECOND || keys[i].phase==FIRST_DOWN)keys[i].phase=IDLE;
    irq_unlock(k);
}
bool lism_game_idle(void){
    unsigned k=irq_lock();
    bool idle=true;
    for(unsigned i=0;i<2;i++)if(keys[i].latched || keys[i].phase==SECOND_DOWN)idle=false;
    irq_unlock(k);return idle;
}
static void clear(int source,bool report){
    bool send=false;
    unsigned k=irq_lock();
    for(unsigned i=0;i<2;i++){
        /* A remapped copy on another half may be starting its own pair.
         * Only a new completed double tap may transfer a hold. */
        if(source<0 || keys[i].latch_source==source){
            send|=keys[i].latched;
            keys[i].latched=false;
        }
        if(source<0 || keys[i].source==source)keys[i].phase=IDLE;
    }
    irq_unlock(k);
    if(report && send)flush();
}
void lism_game_reset(bool report){clear(-1,report);}
void lism_game_source_gone(uint8_t source){clear(source,true);}
static int layer_changed(const zmk_event_t *event){
    ARG_UNUSED(event);lism_game_reset(true);return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_game_layer,layer_changed);
ZMK_SUBSCRIPTION(lism_game_layer,zmk_layer_state_changed);

bool lism_game_binding(const struct zmk_behavior_binding *b,const struct zmk_behavior_binding_event *ev,bool down){
    /* Follow the resolved Game binding, including remaps and duplicate keys.
     * No combos, macros, hold-taps, modifiers or actions on other layers. */
    if(ev->layer!=1 || ev->position>=LISM_MODEL_KEYS || !b || !b->behavior_dev ||
       b->param2 || strcmp(b->behavior_dev,DEVICE_DT_NAME(DT_NODELABEL(kp))))return false;
    unsigned i;
    if(b->param1==(0x70000u|usage[0]))i=0;
    else if(b->param1==(0x70000u|usage[1]))i=1;
    else return false;
    bool can=zmk_keymap_highest_layer_active()==1 && !lism_disconnect_in_progress() && zmk_endpoint_is_connected();
    bool send=false;
    unsigned k=irq_lock();
    struct hold *h=&keys[i];
    uint16_t cfg=(uint16_t)(prefs>>(i*16));
    uint32_t now=k_uptime_get_32(),t=(uint32_t)ev->timestamp;
    if(!can || !(cfg&ENABLED)){
        send=h->latched;h->latched=false;h->phase=IDLE;
    }else if(down){
        /* Drop an expired overlay even if the system timer has not run yet. */
        if(h->latched && !future(h->until,now)){
            h->latched=false;send=true;
        }
        if(h->phase==FIRST_DOWN || h->phase==SECOND_DOWN) {
            /* Overlapping aliases are not a pair of taps. Leave HID to ZMK. */
            h->phase=IDLE;
        }else if(h->phase==WAIT_SECOND && h->source==ev->source && t-h->first<=WINDOW_MS){
            /* A fresh double tap during a hold needs a new key-down edge for
             * the next item. Release only this overlay before stock KP runs.
             * A single re-press never cancels or extends the deadline. */
            if(h->latched){h->latched=false;send=true;}
            h->phase=SECOND_DOWN;
            h->until=now+(cfg&DURATION);
        }else{
            h->phase=FIRST_DOWN;h->first=t;
        }
        h->source=ev->source;
    }else if(h->source==ev->source){
        if(h->phase==SECOND_DOWN){
            h->latched=future(h->until,now) && zmk_hid_keyboard_is_pressed(usage[i]);
            h->phase=IDLE;
            if(h->latched){h->latch_source=h->source;schedule(now);}
        }else if(h->phase==FIRST_DOWN){
            h->phase=(t-h->first<=WINDOW_MS && zmk_hid_keyboard_is_pressed(usage[i]))?WAIT_SECOND:IDLE;
        }
    }
    irq_unlock(k);
    if(send)flush();
    return false; /* Do not swallow a real press or release. */
}

/* Atomic NVS record outside the 10,592-byte keymap. R8–R11 snapshots, old
 * clients and imports never write this record. Unknown/corrupt data fails off. */
static int load_game(const char *name,size_t len,settings_read_cb read,void *arg){
    if(strcmp(name,"v1"))return -ENOENT;
    uint8_t raw[4];
    prefs=DISABLED_PAIR;
    if(len==4 && read(arg,raw,sizeof(raw))==4 && valid_pair(sys_get_le32(raw)))prefs=sys_get_le32(raw);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(lism_game_hold,"lism_game",NULL,load_game,NULL,NULL);
int lism_game_control(unsigned op,uint32_t value,uint32_t expected,void *reply,size_t *length){
    if(op==18){
        if(!valid_pair(value))return -EINVAL;
        if(expected!=prefs)return -ESTALE;
        if(value!=prefs){
            uint8_t raw[4];sys_put_le32(value,raw);
            int rc=settings_save_one("lism_game/v1",raw,sizeof(raw));
            if(rc)return rc;
            unsigned k=irq_lock();
            prefs=value;
            irq_unlock(k);
            lism_game_reset(true);
        }
    }else if(op!=17 || value || expected)return -EINVAL;
    uint8_t *p=reply;
    p[0]=1;p[1]=3;sys_put_le16(WINDOW_MS,p+2);sys_put_le32(prefs,p+4);*length=8;
    return 0;
}
