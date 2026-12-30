/* SPDX-License-Identifier: MIT */
#include "mode.h"
#include <ota/ota.h>
#if defined(CONFIG_SHIELD_LISM_R)
#include <studio/plus.h>
#include <studio/config.h>
#endif
#include "chord.h"
#include <zephyr/settings/settings.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>
#include <zmk/events/position_state_changed.h>
#if defined(CONFIG_SHIELD_LISM_R)
#include <zmk/ble.h>
#include <zmk/hid.h>
#include <zmk/endpoints.h>
#include <zmk/keymap.h>
#include <zmk/pointing/input_split.h>
#include <zmk/ble/profile.h>
#include "host.h"
extern bool lism_ble_hog_idle(void);
#include <zmk/keys.h>
#include <zmk/ble.h>
#include <zmk/usb.h>
#include <zmk/split/bluetooth/service.h>
#endif
LOG_MODULE_REGISTER(lism_ble_mode,CONFIG_ZMK_LOG_LEVEL);
static K_MUTEX_DEFINE(route_lock);
static bool ready,changing,closing,disconnect_started;
static uint8_t mode,target;
static int target_profile=-1;
static uint8_t physical[16];
static int64_t closed_at;
static uint32_t sync_transaction;
static void mode_work_fn(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(mode_work,mode_work_fn);
bool lism_ble_direct(void){return mode!=0;}
bool lism_ble_running(void){return ready && !changing;}
uint8_t lism_ble_mode(void){return mode;}
bool lism_ble_control_enabled(void){
    return LISM_RIGHT && lism_ble_running() && lism_ble_companion_ready() &&
        (mode!=0 || lism_ble_coord_pending());
}
static bool any(const uint8_t *bitmap){for(unsigned i=0;i<16;i++)if(bitmap[i])return true;return false;}
#if defined(CONFIG_SHIELD_LISM_R)
static uint8_t applied[16],sources[128];
static struct lism_mode_chord chord;
static atomic_t input_fenced,ble_fenced;
static void emit(void *unused,uint32_t position,bool pressed,int64_t timestamp){
    ARG_UNUSED(unused);
    struct zmk_split_transport_peripheral_event raw={.type=ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_KEY_POSITION_EVENT,
        .data.key_position_event={.position=position,.pressed=pressed}};
    /* Keep the snapshot current while locally interpreting this matrix.
     * The service selects no receiver in direct mode, so it sends no copy. */
    zmk_split_transport_peripheral_bt_report_event(&raw);
    if(lism_ble_running() && mode){
        WRITE_BIT(applied[position/8],position%8,pressed);sources[position]=ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL;
        lism_ble_replay(&(struct zmk_position_state_changed){.source=ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
            .position=position,.state=pressed,.timestamp=timestamp});
    }
}
static void chord_request(void *unused,uint8_t selection){
    ARG_UNUSED(unused);
    if(lism_ota_installing())return;
    if(selection==0){lism_ble_receiver_auto();lism_ble_request(0,-1);}
    else if(selection<=4)lism_ble_request(1,selection-1);
    else if(selection==5 || selection==6){if(!lism_ble_receiver_select(selection-5))lism_ble_request(0,-1);}
    else if(selection==7){lism_ble_enroll();lism_ble_request(0,-1);}
}
static void chord_work_fn(struct k_work *work){
    ARG_UNUSED(work);k_mutex_lock(&route_lock,K_FOREVER);lism_mode_chord_tick(&chord,k_uptime_get());
    int64_t next=lism_mode_chord_deadline(&chord);
    if(next>=0)k_work_reschedule(k_work_delayable_from_work(work),K_MSEC(MAX(1,next-k_uptime_get())));
    k_mutex_unlock(&route_lock);
}
K_WORK_DELAYABLE_DEFINE(chord_work,chord_work_fn);
/* Called before Studio's short IRQ critical section. Never wait for input. */
bool lism_ble_studio_guard(void) {
    if(k_mutex_lock(&route_lock,K_NO_WAIT))return false;
    if(!ready || changing || closing || any(physical) || chord.down[0] || chord.down[1] ||
       chord.paired || chord.armed || chord.selector_down || chord.bypass_anchors ||
       k_work_busy_get(&chord_work.work) || k_work_busy_get(&mode_work.work)) {
        k_mutex_unlock(&route_lock);return false;
    }
    return true;
}
void lism_ble_studio_unguard(void) {k_mutex_unlock(&route_lock);}
#endif
bool lism_ble_event(zmk_event_t *event){
    const struct zmk_position_state_changed *pos=as_zmk_position_state_changed(event);
    if(!pos || pos->position>=128)return false;
    k_mutex_lock(&route_lock,K_FOREVER);
    if(pos->source==ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL){
#if defined(CONFIG_SHIELD_LISM_R)
        bool was_idle=!any(physical);
#endif
        WRITE_BIT(physical[pos->position/8],pos->position%8,pos->state);
#if defined(CONFIG_SHIELD_LISM_R)
        lism_ble_note_activity();
        if(ready){
            bool allow_begin=false;
            if(mode)allow_begin=zmk_keymap_highest_layer_active()==0;
            else{
                struct bt_conn *receiver=lism_ble_data_connection();allow_begin=!receiver;
                if(receiver)bt_conn_unref(receiver);
            }
            lism_mode_chord_route_event(&chord,pos->position,pos->state,pos->timestamp,allow_begin && was_idle);
            int64_t next=lism_mode_chord_deadline(&chord);
            if(next>=0)k_work_reschedule(&chord_work,K_MSEC(MAX(1,next-k_uptime_get())));}
        k_mutex_unlock(&route_lock);return true;
#endif
    }
#if defined(CONFIG_SHIELD_LISM_R)
    if(pos->source==0 && lism_ble_running() && mode){
        WRITE_BIT(applied[pos->position/8],pos->position%8,pos->state);sources[pos->position]=0;
        lism_ble_replay(pos);
    }
    k_mutex_unlock(&route_lock);return true;
#else
    k_mutex_unlock(&route_lock);return false;
#endif
}
/* Serialize the short commit handoff with mode selection. Never hold this
 * lock for staging, attestation or the actual flash copy. */
bool lism_ota_route_guard(void) {
#if defined(CONFIG_SHIELD_LISM_R)
    return lism_ble_studio_guard();
#else
    if(k_mutex_lock(&route_lock,K_NO_WAIT))return false;
    if(!ready || changing || closing || any(physical) || k_work_busy_get(&mode_work.work)) {
        k_mutex_unlock(&route_lock);return false;
    }
    return true;
#endif
}
void lism_ota_route_release(void) { k_mutex_unlock(&route_lock); }
int lism_ble_request(uint8_t next,int profile){
    if(next>1 || profile>=5 || profile< -1)return -EINVAL;
    if(!(LISM_LEFT || LISM_RIGHT))return -ENOTSUP;
    k_mutex_lock(&route_lock,K_FOREVER);
    if(changing || lism_ota_installing()){k_mutex_unlock(&route_lock);return -EBUSY;}
    bool reselect=lism_ble_receiver_selection_changed();
    if(ready && mode==next && profile<0 && !reselect){
#if defined(CONFIG_SHIELD_LISM_R)
        lism_ble_coord_request(next);
#endif
        k_mutex_unlock(&route_lock);return 0;
    }
    target=next;target_profile=profile;
    /* Leave the current path live until all local keys are released. */
    k_work_reschedule(&mode_work,K_NO_WAIT);k_mutex_unlock(&route_lock);return 0;
}
void lism_ble_mode_synced(uint8_t next,uint32_t transaction){
    sync_transaction=transaction;(void)lism_ble_request(next,-1);
}
#if defined(CONFIG_SHIELD_LISM_R)
static const struct device fence_device;
static void input_fence_cb(struct input_event *event,void *unused){
    ARG_UNUSED(event);ARG_UNUSED(unused);lism_ble_pointer_reset();lism_ble_listener_reset();atomic_set(&input_fenced,1);
}
INPUT_CALLBACK_DEFINE(&fence_device,input_fence_cb,NULL);
static void ble_fence_cb(struct k_work *work){ARG_UNUSED(work);lism_ble_hog_purge();atomic_set(&ble_fenced,1);}
K_WORK_DEFINE(ble_fence,ble_fence_cb);
#endif
static void mode_work_fn(struct k_work *work){
    ARG_UNUSED(work);k_mutex_lock(&route_lock,K_FOREVER);
    if(!ready)goto done;
    if(!closing){
        if(any(physical)){
            /* Keep an accepted companion transaction pending until release.
             * A long Game hold must not silently cancel the requested mode. */
            goto retry;
        }
        changing=true;closing=true;disconnect_started=false;closed_at=k_uptime_get();lism_ble_new_generation();
        lism_ble_service_purge();
#if defined(CONFIG_SHIELD_LISM_R)
        /* Synthetic cleanup releases only keys applied to the old HID route. */
        extern void lism_ble_release_begin(uint8_t source);
        extern void lism_ble_release_end(void);
        for(unsigned source=0;source<2;source++){
            uint8_t id=source?ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL:0;lism_ble_release_begin(id);
            for(unsigned p=0;p<128;p++)if((applied[p/8]&BIT(p%8)) && sources[p]==id)
                lism_ble_replay(&(struct zmk_position_state_changed){.source=id,.position=p,.state=false,.timestamp=k_uptime_get()});
            lism_ble_release_end();
        }
        memset(applied,0,sizeof(applied));
        lism_ble_central_enable(false);
        lism_ble_coord_wake();
        atomic_clear(&input_fenced);atomic_clear(&ble_fenced);
        /* Ordered fences run on the same queues as normal output/input. */
        /* Ordinary output is gated, but old-host neutral snapshots bypass
         * that gate and retain their original connection/profile. */
        if(mode){
            struct zmk_hid_keyboard_report_body k={0};struct zmk_hid_consumer_report_body c={0};struct zmk_hid_mouse_report_body m={0};
            uint8_t profile=zmk_ble_active_profile_index();
            zmk_hog_send_keyboard_report_to_profile(&k,profile);
            zmk_hog_send_consumer_report_to_profile(&c,profile);
            zmk_hog_send_mouse_report_to_profile(&m,profile);
        }
        lism_ble_host_update();
#endif
    }
    if(!disconnect_started){
#if defined(CONFIG_SHIELD_LISM_R)
        if(mode && !lism_ble_hog_idle() && k_uptime_get()-closed_at<500)goto retry;
#endif
        lism_ble_link_close_data();disconnect_started=true;closed_at=k_uptime_get();
    }
    if(!lism_ble_link_data_closed()){
        if(k_uptime_get()-closed_at>1000){lism_ble_link_close_data();closed_at=k_uptime_get();}
        goto retry;
    }
#if defined(CONFIG_SHIELD_LISM_R)
    if(!atomic_get(&input_fenced))input_report(&fence_device,INPUT_EV_DEVICE,0,0,true,K_NO_WAIT);
    if(!atomic_get(&ble_fenced))k_work_submit(&ble_fence);
    if(!lism_ble_central_drained() || !atomic_get(&input_fenced) || !atomic_get(&ble_fenced))goto retry;
    zmk_hid_keyboard_clear();zmk_hid_consumer_clear();zmk_hid_mouse_clear();
    if(target_profile>=0)zmk_ble_prof_select(target_profile);
    /* Direct keyboard operation is BLE-only; USB on a half is charging/logging. */
    zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
#endif
    /* Keys newly pressed during closing must never leak into the next host. */
    if(any(physical))goto retry;
#if defined(CONFIG_SHIELD_LISM_R)
    lism_mode_chord_init(&chord,emit,chord_request,NULL);
#endif
    mode=target;target_profile=-1;changing=closing=false;
    settings_save_one("lism_ble/mode",&mode,sizeof(mode));
#if defined(CONFIG_SHIELD_LISM_R)
    lism_sequences_cancel();lism_pointer_reset();lism_apply_route();
    lism_ble_coord_request(mode);lism_ble_central_enable(lism_ble_control_enabled());lism_ble_host_update();
#endif
    lism_ble_link_wake();LOG_INF("BLE mode %s",mode?"standalone":"receiver");
    goto done;
retry:k_work_reschedule(&mode_work,K_MSEC(20));
done:k_mutex_unlock(&route_lock);
}
static int load(const char *name,size_t len,settings_read_cb read,void *arg){
    if(strcmp(name,"mode"))return -ENOENT;
    uint8_t next;if(len!=1 || read(arg,&next,1)!=1 || next>1)return -EINVAL;
    mode=target=next;return 0;
}
static void boot(struct k_work *work){
    ARG_UNUSED(work);k_mutex_lock(&route_lock,K_FOREVER);
#if defined(CONFIG_SHIELD_LISM_R)
    lism_mode_chord_init(&chord,emit,chord_request,NULL);
    zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
#endif
    ready=true; /* Neither half waits for a companion at boot. */
#if defined(CONFIG_SHIELD_LISM_R)
    lism_apply_route();lism_ble_coord_request(mode);
    lism_ble_central_enable(lism_ble_control_enabled());lism_ble_host_update();
#endif
    lism_ble_link_wake();k_mutex_unlock(&route_lock);
}
K_WORK_DEFINE(boot_work,boot);
static int commit(void){k_work_submit(&boot_work);return 0;}
SETTINGS_STATIC_HANDLER_DEFINE(lism_ble_mode,"lism_ble",NULL,load,commit,NULL);
#if defined(CONFIG_SHIELD_LISM_R)
void lism_ble_route_input(struct input_event *event){
    k_mutex_lock(&route_lock,K_FOREVER);
    if(lism_ble_running()){
        if(mode)zmk_input_split_report_peripheral_event(1,event->type,event->code,event->value,event->sync);
        else zmk_split_transport_peripheral_bt_report_event(&(struct zmk_split_transport_peripheral_event){
            .type=ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_INPUT_EVENT,
            .data.input_event={.reg=1,.type=event->type,.code=event->code,.value=event->value,.sync=event->sync}});
    }
    k_mutex_unlock(&route_lock);
}
int lism_ble_profile_select(uint8_t index){return lism_ble_request(1,index);}
#endif
