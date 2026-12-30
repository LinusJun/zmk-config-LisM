/* SPDX-License-Identifier: MIT */
#include "plus.h"
#include "config.h"
#include "radio.h"
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/ble.h>
#include <zmk/keymap.h>
#include <zmk/event_manager.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/studio/core.h>
#include <zmk/endpoints.h>
#include <string.h>
#if defined(CONFIG_SHIELD_LISM_R)
#include <ble_route/mode.h>
#endif
const struct lism_extra *lism_settings;
static uint32_t touched;
void lism_plus_activity(void){touched=k_uptime_get_32();}
uint8_t lism_backlight(void){
    const struct lism_extra *x=lism_settings;
    if(!x)return 90;
    if(x->dim_seconds && k_uptime_get_32()-touched>=1000U*x->dim_seconds)
        return MIN(x->brightness,x->dim_percent);
    return x->brightness;
}
static bool owns(void){
#if defined(CONFIG_SHIELD_LISM_R)
    return lism_ble_running() && lism_ble_direct();
#else
    return true;
#endif
}
struct peer {
    struct bt_gatt_read_params read;
    struct lism_hand_ack ack;
    uint32_t generation, reading;
    bool busy, sent;
    uint8_t attempts;
};
static struct peer peers[2];
static struct lism_hand_prefs desired;
static void sync_worker(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(sync_work,sync_worker);
void lism_peer_changed(unsigned i){
    if(i>=2)return;
    unsigned k=irq_lock();
    struct peer *p=&peers[i];p->generation++;p->attempts=0;p->sent=false;
    memset(&p->ack,0,sizeof(p->ack));irq_unlock(k);
    k_work_reschedule(&sync_work,K_MSEC(250));
}
static uint8_t read_done(struct bt_conn *conn,uint8_t err,struct bt_gatt_read_params *read,
                         const void *data,uint16_t len){
    ARG_UNUSED(conn);
    struct peer *p=CONTAINER_OF(read,struct peer,read);
    unsigned k=irq_lock();
    if(p->generation==p->reading){
        if(!err && data && len>=sizeof(p->ack))memcpy(&p->ack,data,sizeof(p->ack));
        if(err || p->ack.error || memcmp(&p->ack.prefs,&desired,sizeof(desired)))p->sent=false;
    }
    p->busy=false;irq_unlock(k);
    k_work_reschedule(&sync_work,K_MSEC(300));
    return BT_GATT_ITER_STOP;
}
static void sync_worker(struct k_work *work){
    ARG_UNUSED(work);
    if(!owns() || !lism_settings)return;
    bool retry=false;
    for(unsigned i=0;i<(IS_ENABLED(CONFIG_SHIELD_LISM_R)?1:2);i++){
        struct peer *p=&peers[i];
        unsigned k=irq_lock();
        struct lism_hand_prefs want=desired;
        uint32_t gen=p->generation;
        bool skip=p->busy || p->attempts>=12 || (!p->ack.error && !memcmp(&want,&p->ack.prefs,sizeof(want)));
        irq_unlock(k);
        if(skip || !want.version)continue;
        uint16_t handle=0;struct bt_conn *conn=lism_peer_conn(i,&handle);
        if(!conn)continue;
        p->attempts++;
        if(bt_conn_get_security(conn)<BT_SECURITY_L2){retry=true;}
        else if(!p->sent){
            /* Keep the R25 preference packet byte-identical. Old halves
             * reject the separate tagged adjustment without losing CPI. */
            int rc=bt_gatt_write_without_response(conn,handle,&want,sizeof(want),false);
            if(!rc){
                const uint8_t power[]={0x26,1,(uint8_t)lism_hand_power(i)};
                rc=bt_gatt_write_without_response(conn,handle,power,sizeof(power),false);
            }
            k=irq_lock();if(!rc && p->generation==gen)p->sent=true;irq_unlock(k);
            retry=true;
        }else{
            p->read=(struct bt_gatt_read_params){.func=read_done,.handle_count=1,.single={.handle=handle}};
            p->reading=gen;p->busy=true;
            if(bt_gatt_read(conn,&p->read)){p->busy=false;retry=true;}
        }
        bt_conn_unref(conn);
    }
    if(retry)k_work_reschedule(&sync_work,K_MSEC(350));
}
void lism_apply_route(void){
    if(!lism_settings || !owns())return;
#if defined(CONFIG_SHIELD_LISM_R)
    lism_radio_power(lism_hand_power(2));
    lism_hand_request(&desired);
#endif
    lism_peer_changed(0);lism_peer_changed(1);
}

/* Explicit selection is delayed until the RPC reply has left. The erase
 * token is single-use, bound to this session and to the selected peer. */
static struct {
    uint32_t token,epoch,expires;
    uint8_t slot,action;
    bt_addr_le_t address;
    int result;
} command;
static void profile_work(struct k_work *work){
    ARG_UNUSED(work);
    unsigned slot=command.slot,action=command.action;
    int rc=-ESTALE;
    if(owns() && lism_config_input_idle() && command.epoch==lism_studio_transport_epoch() &&
       zmk_studio_core_get_lock_state()==ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED &&
       !bt_addr_le_cmp(&command.address,zmk_ble_profile_address(slot))){
        if(action==1)rc=zmk_ble_prof_select(slot);
        else if(action==2)rc=zmk_ble_prof_disconnect(slot);
        else if(action==3 && zmk_ble_active_profile_index()==slot && !zmk_ble_profile_is_open(slot)){
            zmk_ble_clear_bonds();rc=zmk_ble_profile_is_open(slot)?0:-EIO;
        }
    }
    command.result=rc;command.action=0;
}
K_WORK_DELAYABLE_DEFINE(profile_job,profile_work);
/* This hardware keeps a single HID ACL. One bounded failover on a radio
 * timeout, never a background scan. No changes while USB is preferred. */
static bool startup, fallback;
static uint8_t original, candidate, auto_target=255;
static uint32_t manual_until;
static void automatic(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(auto_job,automatic);
void lism_profile_manual(uint8_t slot){
    if(slot<5 && slot==auto_target){auto_target=255;return;}
    auto_target=255;
    startup=fallback=false;manual_until=k_uptime_get_32()+9000;
    k_work_cancel_delayable(&auto_job);
}
static void choose(uint8_t slot){
    auto_target=slot;
    if(zmk_ble_prof_select(slot))auto_target=255;
#if !defined(CONFIG_SHIELD_LISM_R)
    auto_target=255;
#endif
}
static void automatic(struct k_work *work){
    ARG_UNUSED(work);
    if(!lism_settings || !owns() || command.action){startup=fallback=false;return;}
    unsigned pref=lism_settings->startup_profile;
    if(startup){
        if(pref>=1 && pref<=5 && !zmk_ble_profile_is_open(pref-1) &&
           !zmk_ble_active_profile_is_connected()){
            if(!lism_config_input_idle()){k_work_reschedule(&auto_job,K_MSEC(500));return;}
            choose(pref-1);
        }
        startup=false;return;
    }
    if(pref!=6 || zmk_endpoint_get_preferred_transport()!=ZMK_TRANSPORT_BLE ||
       zmk_ble_active_profile_is_connected() || zmk_ble_active_profile_is_open()){
        fallback=false;return;
    }
    /* Held keys, including Game, must never consume the attempt/return.
     * Recheck connection and manual intent every time before switching. */
    if(!lism_config_input_idle()){
        k_work_reschedule(&auto_job,K_MSEC(500));return;
    }
    if(fallback){
        fallback=false;
        if(zmk_ble_active_profile_index()==candidate && !zmk_ble_profile_is_open(original))choose(original);
        return;
    }
    if(zmk_ble_active_profile_index()!=original)return;
    for(unsigned d=1;d<5;d++){
        candidate=(original+d)%5;
        if(zmk_ble_profile_is_open(candidate))continue;
        fallback=true;choose(candidate);k_work_reschedule(&auto_job,K_SECONDS(8));break;
    }
}
static void peer_down(struct bt_conn *conn,uint8_t reason){
    if(!lism_settings || !owns() || command.action || fallback || lism_settings->startup_profile!=6 ||
       (reason!=0x08 && reason!=0x3e) || (manual_until && (int32_t)(manual_until-k_uptime_get_32())>0))return;
    int i=zmk_ble_profile_index(bt_conn_get_dst(conn));
    if(i<0 || i>=5 || i!=zmk_ble_active_profile_index())return;
    original=i;startup=false;k_work_reschedule(&auto_job,K_SECONDS(4));
}
BT_CONN_CB_DEFINE(lism_autoselect)={.disconnected=peer_down};
static unsigned layer_attempt;
static void layer_worker(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(layer_job,layer_worker);
static void layer_worker(struct k_work *work){
    ARG_UNUSED(work);
    if(!lism_settings || !owns() || !zmk_ble_active_profile_is_connected() ||
       zmk_endpoint_get_selected().transport!=ZMK_TRANSPORT_BLE)return;
    int i=zmk_ble_active_profile_index();
    if(i<0 || i>=5)return;
    unsigned layer=lism_settings->profile_layers[i];
    if(!layer || layer>8)return;
    if(!lism_config_input_idle()){
        if(++layer_attempt<15)k_work_reschedule(&layer_job,K_MSEC(180));
        return;
    }
    zmk_keymap_layer_to(layer-1,false);
}
static int policy_event(const zmk_event_t *event){
    ARG_UNUSED(event);layer_attempt=0;k_work_reschedule(&layer_job,K_MSEC(400));
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_policy,policy_event);
ZMK_SUBSCRIPTION(lism_policy,zmk_ble_active_profile_changed);
ZMK_SUBSCRIPTION(lism_policy,zmk_endpoint_changed);
void lism_plus_changed(const struct lism_extra *x,bool boot){
    struct lism_hand_prefs next={x->cpi,x->idle_seconds,x->sleep_minutes,1,x->led_mode,x->led_percent,x->led_color};
    unsigned k=irq_lock();lism_settings=x;bool diff=memcmp(&next,&desired,sizeof(next));desired=next;irq_unlock(k);
    if(diff)lism_apply_route();
    lism_plus_activity();
    if(boot){lism_options_start();k_work_reschedule(&layer_job,K_SECONDS(3));startup=true;k_work_reschedule(&auto_job,K_MSEC(2500));}
}
int lism_plus_control(unsigned op,uint32_t arg,uint32_t token,uint8_t *reply,size_t *n){
    if(op==13){
        if(arg==1)lism_apply_route();
        uint8_t active=zmk_ble_active_profile_index();
        if(active>=5)return -ERANGE;
        memset(reply,0,16);reply[0]=active;
        for(uint8_t i=0;i<5;i++){
            if(!zmk_ble_profile_is_open(i))reply[1]|=BIT(i);
            if(zmk_ble_profile_is_connected(i))reply[2]|=BIT(i);
        }
        for(int i=0;i<2;i++){
            struct lism_hand_ack a;
            unsigned k=irq_lock();a=peers[i].ack;irq_unlock(k);
#if defined(CONFIG_SHIELD_LISM_R)
            if(i==1)lism_hand_ack(&a);
#endif
            if(a.prefs.version && !memcmp(&a.prefs,&desired,sizeof(desired))){
                reply[3+i]=a.error?2:1;
                if(i==1)sys_put_le16(a.cpi,reply+6);
            }
        }
        if(!command.action){
            command.slot=active;command.token=sys_rand32_get()|1;
            command.expires=k_uptime_get_32()+30000;command.epoch=lism_studio_transport_epoch();
            command.address=*zmk_ble_profile_address(active);sys_put_le32(command.token,reply+8);
        }
        sys_put_le32(command.action?-EINPROGRESS:command.result,reply+12);*n=16;return 0;
    }
    unsigned slot=arg&255,action=arg>>8;
    if(slot>=5 || action<1 || action>3 || command.action || !token || token!=command.token ||
       (int32_t)(command.expires-k_uptime_get_32())<=0 || command.epoch!=lism_studio_transport_epoch() ||
       command.slot!=zmk_ble_active_profile_index() ||
       bt_addr_le_cmp(&command.address,zmk_ble_profile_address(command.slot)))return -ESTALE;
    if(action==3 && (slot!=command.slot || zmk_ble_profile_is_open(slot)))return -EINVAL;
    command.token=0;command.action=action;command.slot=slot;command.address=*zmk_ble_profile_address(slot);
    lism_profile_manual(UINT8_MAX);k_work_reschedule(&profile_job,K_MSEC(650));return 0;
}

/* Coalesce rapid changes. Optional LED feedback may be dropped under load;
 * queue no radio work from the input path when the switch is off. */
#include <zmk/events/layer_state_changed.h>
static void send_layer(struct k_work *w){
    ARG_UNUSED(w);
    if(!owns() || !lism_layer_flash())return;
    const uint8_t cmd[]={0x26,2,zmk_keymap_highest_layer_active()};
#if defined(CONFIG_SHIELD_LISM_R)
    lism_flash_layer(cmd[2]);
#endif
    for(unsigned i=0;i<(IS_ENABLED(CONFIG_SHIELD_LISM_R)?1:2);i++){
        uint16_t h=0;struct bt_conn *c=lism_peer_conn(i,&h);
        if(!c)continue;
        if(h && bt_conn_get_security(c)>=BT_SECURITY_L2)
            (void)bt_gatt_write_without_response(c,h,cmd,sizeof(cmd),false);
        bt_conn_unref(c);
    }
}
static K_WORK_DELAYABLE_DEFINE(led_job,send_layer);
static int layer_indicator(const zmk_event_t *ev){
    ARG_UNUSED(ev);
    if(lism_layer_flash())k_work_reschedule(&led_job,K_MSEC(60));
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_led_layer,layer_indicator);
ZMK_SUBSCRIPTION(lism_led_layer,zmk_layer_state_changed);
