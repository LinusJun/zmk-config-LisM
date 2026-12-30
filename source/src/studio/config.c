/* SPDX-License-Identifier: MIT */
#include "config.h"
#include "plus.h"
#include "game_hold.h"
#include "axis.h"
#include "motion.h"
#include "radio.h"
#include <zephyr/settings/settings.h>
#include "../../config/lism_stick.h"
#include <zmk/events/layer_state_changed.h>
#include "engine.h"
#include "storage.h"
#include "undo.h"
#include <ota/ota.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/random/random.h>
#include <zephyr/logging/log.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/studio/core.h>
#include <zmk/keymap.h>
#include <zmk/behavior.h>
#include <drivers/behavior.h>
#include <zephyr/input/input.h>
#include <zephyr/sys/byteorder.h>
#include <lism_disconnect.h>
#if defined(CONFIG_SHIELD_LISM_R)
#include <ble_route/mode.h>
#endif
LOG_MODULE_DECLARE(zmk,CONFIG_ZMK_LOG_LEVEL);

/* Only the live image persists in the steady state. Its address never changes.
 * Draft and rollback allocations use libc, independent of the LVGL pool. */
#if defined(CONFIG_SHIELD_LISM_DONGLE)
#include "../ble_route/keyview_labels.h"
static struct kv_input kv_input;
#endif
static struct lism_model active;
static struct undo_batch *undo;
static struct lism_model *editing;
static struct lism_model_holdtap stock_holdtap[2];
BUILD_ASSERT(IS_ENABLED(CONFIG_COMMON_LIBC_MALLOC) && CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE < 0,
             "Studio drafts require the unused SRAM arena");
static int export_error;
static const char *resolved_names[LISM_MODEL_NAMES];
static struct lism_studio_status status;
static bool ready, saving, save_failed;
static bool positions[LISM_MODEL_KEYS];
static uint8_t position_sources[LISM_MODEL_KEYS];
static unsigned event_depth;
static uint32_t epoch=1, request_epoch, edit_epoch, edit_revision, edit_token;
static int64_t lease_deadline;
static int save_result, init_error;
K_MUTEX_DEFINE(config_lock);
K_SEM_DEFINE(save_done,0,1);
static struct k_work_q storage_queue;
K_THREAD_STACK_DEFINE(storage_stack,2048);

unsigned lism_studio_role(void) {
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    return IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)?1:2;
#else
    return 3;
#endif
}
/* A transport boundary revokes access synchronously, even in a UART ISR.
 * Lock-state notifications run later on a thread, never inside that ISR. */
static bool relock_pending;
#if defined(CONFIG_SHIELD_LISM_DONGLE)
#define USB_CONFIG_V1 0x31425355u /* "USB1", little endian */
static uint32_t usb_epoch;
/* Only the serialized Studio command handler touches this field. A fresh
 * USB1 grant must start its own PROBE, even on the same CDC connection. */
static uint32_t usb_ota_nonce;
static int64_t usb_until;
bool lism_studio_usb_granted(void) {
    unsigned key=irq_lock();
    bool active=usb_epoch && epoch==usb_epoch && lism_studio_request_current() &&
                k_uptime_get()<usb_until && lism_usb_live();
    irq_unlock(key);
    return active;
}
static void usb_begin(uint32_t offset,uint32_t boot,uint32_t revision,
                      size_t length,void *reply,size_t *reply_length) {
    unsigned key=irq_lock();
    usb_epoch=0;
    usb_ota_nonce=0;
    if(offset==USB_CONFIG_V1 && !length && boot==status.boot_id &&
       revision==status.active_revision && lism_studio_request_current() && lism_usb_live()) {
        usb_epoch=epoch;
        usb_until=k_uptime_get()+CONFIG_ZMK_STUDIO_LOCK_IDLE_TIMEOUT_SEC*1000;
        sys_put_le32(USB_CONFIG_V1,reply);
        *reply_length=4;
    }
    irq_unlock(key);
}
#endif
#if defined(CONFIG_SHIELD_LISM_DONGLE)
/* USB1 in the Studio offset opts into a local-only receiver update. It is
 * a routing tag, never proof of access. The live CDC grant, request epoch
 * and the image signature are checked independently. Never unlock Studio. */
static int usb_ota_access(const uint8_t *req,size_t length) {
    if(!req || length<OTA_PREFIX || length>OTA_MAX)return -EINVAL;
    if(req[0]!=OTA_ROLE || !lism_studio_usb_granted())return -EACCES;
    if(req[1]==OTA_ID || req[1]==OTA_PROBE)return 0;
    if(!usb_ota_nonce || sys_get_le32(req+2)!=usb_ota_nonce)return -ESTALE;
    return 0;
}
#endif
static void relock_worker(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(relock_work,relock_worker);
static void request_relock(void) {
    unsigned key=irq_lock();relock_pending=true;irq_unlock(key);
    k_work_reschedule(&relock_work,K_NO_WAIT);
}
static void relock_worker(struct k_work *work) {
    ARG_UNUSED(work);uint32_t captured=epoch;
    zmk_studio_core_lock();
    unsigned key=irq_lock();
    bool locked=captured==epoch && zmk_studio_core_get_lock_state()==ZMK_STUDIO_CORE_LOCK_STATE_LOCKED;
    if(locked)relock_pending=false;
    irq_unlock(key);
    if(!locked)k_work_reschedule(&relock_work,K_MSEC(1));
}
void lism_studio_transport_changed(void) {
    unsigned key=irq_lock();epoch++;if(!epoch)epoch=1;relock_pending=true;
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    usb_epoch=0;
#endif
    irq_unlock(key);
    extern void lism_stream_lost(void);
    lism_stream_lost();
    k_work_reschedule(&relock_work,K_NO_WAIT);
}
uint32_t lism_studio_transport_epoch(void) { return epoch; }
void lism_studio_request_epoch(uint32_t value) { request_epoch=value; }
bool lism_studio_request_current(void) { return request_epoch && request_epoch==epoch; }

int lism_studio_model_binding(struct lism_model *m,struct lism_model_binding *out,
                             const struct zmk_behavior_binding *binding) {
    int name=lism_model_add_name(m,binding->behavior_dev);
    if(name<0){export_error=name;return name;}
    *out=(struct lism_model_binding){name,0,binding->param1,binding->param2};return 0;
}
/* Export only the immutable stock tables. Hold-tap is the sole mutable
 * defaults source, so retain its 40 original bytes before applying a model.
 * Do not call validate() on a READ: it changes resolved_names. */
static int factory_image(struct lism_model *m) {
    export_error=0;
    lism_model_init(m,status.role);
    lism_studio_keymap_export(m);
    lism_studio_combo_export(m);
    memcpy(m->holdtap,stock_holdtap,sizeof(stock_holdtap));
    return export_error;
}
struct zmk_behavior_binding lism_studio_native_binding(const struct lism_model *m,const struct lism_model_binding *b) {
    ARG_UNUSED(m);
    return (struct zmk_behavior_binding){.behavior_dev=resolved_names[b->name],.param1=b->param1,.param2=b->param2};
}
/* The pinned ZMK metadata rejects keyboard K_BACK (0x07:0xf1), and
 * behavior-input-two-axis publishes no parameter metadata. Keep the exact
 * LisM stock values, also when loading an existing snapshot or editing it.
 * Resolve devices first and never relax generic behavior or HID validation. */
static int validate_lism_binding(const struct zmk_behavior_binding *b) {
    if (b->param2 == 0 && b->param1 == 0x000700f1u &&
        !strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(kp)))) {
        return 0;
    }
    if (!strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(stick_scroll)))) {
        const uint32_t plus = LISM_4WAY_SCROLL_SPEED;
        const uint32_t minus = (uint16_t)(-LISM_4WAY_SCROLL_SPEED);
        const uint32_t v = b->param1;
        return (!b->param2 && (v == plus || v == minus ||
                v == (plus << 16) || v == (minus << 16))) ? 0 : -EINVAL;
    }
    return zmk_behavior_validate_binding(b);
}
static int validate(struct lism_model *m) {
    int rc=lism_model_validate(m,lism_studio_role());if(rc)return rc;
    for(unsigned i=0;i<m->names_count;i++) {
        const struct device *dev=zmk_behavior_get_binding(m->names[i]);
        if(!dev){LOG_ERR("Studio missing behavior %s",m->names[i]);return -ENOTSUP;}
        resolved_names[i]=dev->name;
    }
    for(unsigned l=0;l<LISM_MODEL_LAYERS;l++)for(unsigned p=0;p<LISM_MODEL_KEYS;p++) {
        struct zmk_behavior_binding b=lism_studio_native_binding(m,&m->bindings[l][p]);
#if defined(CONFIG_SHIELD_LISM_R) && !IS_ENABLED(CONFIG_ZMK_USB)
        /* The shared layout includes both receiver USB keys. The BLE-only
         * owner omits OUT_USB metadata. Retain only those two stock slots,
         * never a new USB assignment or an arbitrary outputs argument. */
        if (l==4 && (p==12 || p==17) && b.param1==1 && b.param2==0 &&
            !strcmp(b.behavior_dev,DEVICE_DT_NAME(DT_NODELABEL(out)))) continue;
#endif
        rc=validate_lism_binding(&b);
        if(rc<0){
            LOG_ERR("Studio invalid L%u P%u %s %u %u (%d)",l,p,b.behavior_dev,b.param1,b.param2,rc);
            return rc;
        }
    }
    for(unsigned i=0;i<LISM_MODEL_COMBOS;i++)if(m->combos[i].count) {
        struct zmk_behavior_binding b=lism_studio_native_binding(m,&m->combos[i].binding);
        rc=validate_lism_binding(&b);
        if(rc<0){
            LOG_ERR("Studio invalid combo %u %s %u %u (%d)",i,b.behavior_dev,b.param1,b.param2,rc);
            return rc;
        }
    }
    return 0;
}
void lism_studio_event_enter(zmk_event_t *event,uint8_t start) {
    unsigned key=irq_lock();event_depth++;
    struct zmk_position_state_changed *pos=as_zmk_position_state_changed(event);
    if(!start && as_zmk_layer_state_changed(event))lism_pointer_reset();
    if(!start && pos && pos->state)lism_plus_activity();
    if(!start && pos && pos->position<LISM_MODEL_KEYS){positions[pos->position]=pos->state;position_sources[pos->position]=pos->source;}
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    if(!start && pos)kv_edge(&kv_input,pos->position,pos->state);
#endif
    irq_unlock(key);
}
void lism_studio_event_exit(void) { unsigned key=irq_lock();event_depth--;irq_unlock(key); }
void lism_studio_release_source(uint8_t source) {
    lism_game_source_gone(source);
    lism_sequences_cancel();
    if(source==1)lism_pointer_reset();
    unsigned key=irq_lock();for(unsigned p=0;p<LISM_MODEL_KEYS;p++)if(position_sources[p]==source){
        positions[p]=false;
#if defined(CONFIG_SHIELD_LISM_DONGLE)
        kv_cut(&kv_input,p);
#endif
    }
    irq_unlock(key);
}
#if defined(CONFIG_SHIELD_LISM_DONGLE)
void lism_view_take(struct kv_input *out) {
    unsigned key=irq_lock();
    *out=kv_input;
    kv_input.pulse[0]=kv_input.pulse[1]=kv_input.cut[0]=kv_input.cut[1]=0;
    irq_unlock(key);
}
int lism_view_layout(struct kv_layout *out,uint32_t state,uint8_t base) {
    if(k_mutex_lock(&config_lock,K_NO_WAIT))return -EAGAIN;
    int changed=-EAGAIN;
    if(ready && base<LISM_MODEL_LAYERS){
        uint32_t bits=(state|(1u<<base))&((1u<<LISM_MODEL_LAYERS)-1);
        changed=bits!=out->layers || status.active_revision!=out->revision;
        if(changed)kv_describe(out,&active,status.active_revision,state,base);
    }
    k_mutex_unlock(&config_lock);
    return changed;
}
#endif
bool lism_studio_position_allowed(zmk_event_t *event) {
#if defined(CONFIG_SHIELD_LISM_R)
    if(!lism_ble_direct())return true; /* Receiver owns module preferences. */
#endif
    struct zmk_position_state_changed *p=as_zmk_position_state_changed(event);
    if(!p)return true;
    unsigned module=p->position>=52?3:p->position>=46?2:p->position>=42?0:4;
    return module==4 || lism_studio_module_enabled(module);
}
static bool quiescent(void) {
    if(!lism_game_idle() || !lism_sequences_idle() || event_depth || lism_disconnect_in_progress() || !lism_studio_combo_idle() ||
       !lism_studio_holdtap_idle() || !lism_studio_behavior_queue_idle())return false;
    for(unsigned i=0;i<LISM_MODEL_KEYS;i++)if(positions[i])return false;
    return true;
}
bool lism_config_input_idle(void){
    unsigned k=irq_lock();bool idle=ready && quiescent();irq_unlock(k);return idle;
}
/* Only called under config_lock in thread context. Expiry is also serviced
 * when the editor goes away without sending ABORT or a new RPC. An old timer
 * always rechecks the current epoch and deadline before retiring a draft. */
static void edit_end(void) {
    if(editing)free(editing);
    editing=NULL;
}
static void edit_reap(void) {
    if(editing && (edit_epoch!=epoch || lease_deadline<k_uptime_get()))edit_end();
}
static void edit_timeout(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(edit_timer,edit_timeout);
static void edit_timeout(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&config_lock,K_FOREVER);
    edit_reap();
    if(editing) {
        int64_t wait=lease_deadline-k_uptime_get()+1;
        k_work_reschedule_for_queue(&storage_queue,&edit_timer,K_MSEC(MAX(wait,1)));
    }
    k_mutex_unlock(&config_lock);
}
/* USB DFU is deliberately separate from the Studio RPC stream. Hold the
 * same lock as SET/APPLY/SAVE until the update reservation is visible. */
static bool boot_reserved;
const char *lism_update_permit(bool reserve) {
    if (k_mutex_lock(&config_lock, K_NO_WAIT)) return "busy";
    const char *state = "ready";
    edit_reap();
    if (!ready || boot_reserved || lism_ota_installing() || saving || editing) state = "busy";
    else if (save_failed || undo) state = "dirty";
    else {
        bool owner = true;
#if defined(CONFIG_SHIELD_LISM_R)
        owner = lism_ble_direct();
        if (lism_ble_coord_pending()) state = "busy";
#endif
        unsigned k = irq_lock();
        if (owner && (relock_pending ||
           zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED)) state = "locked";
        else if (!quiescent()) state = "busy";
        if (reserve && !strcmp(state,"ready")) boot_reserved=true;
        irq_unlock(k);
    }
    k_mutex_unlock(&config_lock);
    return state;
}
#if defined(CONFIG_SHIELD_LISM_R)
/* A split right hand has no direct Studio host. Reserve it under the same
 * mutex as the serial and local Studio commit paths. */
int lism_ota_peer_commit(struct bt_conn *conn,const uint8_t *req,size_t n,uint8_t *out) {
    if(k_mutex_lock(&config_lock,K_NO_WAIT))return -EBUSY;
    int rc=-EBUSY;
    if(lism_ota_route_guard()) {
        if(!lism_ble_direct() && lism_ble_data_conn(conn) && !strcmp(lism_update_permit(false),"ready")) {
            rc=lism_ota_local(req,n,out);
            if(!rc)boot_reserved=true;
        }
        lism_ota_route_release();
    }
    k_mutex_unlock(&config_lock);
    return rc;
}
#endif
static bool authorized(void) {
#if defined(CONFIG_SHIELD_LISM_R)
    if(!lism_ble_running() || !lism_ble_direct() || lism_ble_coord_pending())return false;
#endif
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    if(lism_studio_usb_granted())return true;
#endif
    return !relock_pending && lism_studio_request_current() && zmk_studio_core_get_lock_state()==ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED;
}
static int apply(struct lism_model *m,bool from_boot) {
    int rc=validate(m);if(rc)return rc;
    /* Prepare all history while holding only config_lock. The right-hand
     * input dispatcher also takes route_lock, so never allocate under it. */
    struct undo_batch *pending=NULL;
    bool clean=true;
    if(!from_boot && m!=&active) {
        rc=undo_prepare(undo,&active,m,&pending,&clean);
        if(rc)return rc;
    }
#if defined(CONFIG_SHIELD_LISM_R)
    if(!lism_ble_studio_guard()){undo_free(pending);return -EBUSY;}
#endif
    /* Single-core nRF52840: no yielding/blocking calls inside this bounded
     * critical section. Timer callbacks, event replay and input cannot enter
     * between the engine idle checks and the model switch. */
    unsigned key=irq_lock();
    if(!from_boot && !authorized())rc=-EACCES;
    else if(!quiescent())rc=-EBUSY;
    else if(status.active_revision==UINT32_MAX)rc=-EOVERFLOW;
    else {
        lism_game_forget_taps();
        lism_studio_keymap_apply(m);lism_studio_combo_apply(m);lism_studio_holdtap_apply(m);
        if(active.swap_xy!=m->swap_xy || active.modules[1]!=m->modules[1] || active.extra.cpi!=m->extra.cpi ||
           active.pointer_numerator!=m->pointer_numerator || active.pointer_denominator!=m->pointer_denominator ||
           active.pointer_y_numerator!=m->pointer_y_numerator || active.pointer_y_denominator!=m->pointer_y_denominator)lism_pointer_reset();
        if(m!=&active)memcpy(&active,m,sizeof(active));
        status.active_revision++;
    }
    irq_unlock(key);
    /* Keep route ownership through application of module preferences.
     * Only Studio reads history, under config_lock. Retire it afterwards. */
    if(!rc)lism_plus_changed(&active.extra,from_boot);
#if defined(CONFIG_SHIELD_LISM_R)
    lism_ble_studio_unguard();
#endif
    if(rc)undo_free(pending);
    else if(clean){undo_free(undo);undo=NULL;}
    else if(pending){pending->next=undo;undo=pending;}
    return rc;
}
static void store_worker(struct k_work *work) {
    ARG_UNUSED(work);struct lism_snapshot_info info;
    /* saving pins active until this worker completes, including if the host
     * times out or disconnects. No mutating command can pass that gate. */
    int rc=lism_studio_storage_save(&active,sizeof(active),&info);
    k_mutex_lock(&config_lock,K_FOREVER);
    if(!rc) {
        undo_free(undo);undo=NULL;
        status.persisted_revision=edit_revision;
        status.snapshot_generation=info.generation;
    }
    save_result=rc;save_failed=rc!=0;saving=false;
    k_mutex_unlock(&config_lock);k_sem_give(&save_done);
}
static K_WORK_DEFINE(store_work,store_worker);
static uint32_t boot_generation;
static void boot_apply(struct k_work *work) {
    ARG_UNUSED(work);k_mutex_lock(&config_lock,K_FOREVER);
    int rc=apply(&active,true);
    if(!rc) {
        status.snapshot_generation=boot_generation;
        status.persisted_revision=status.active_revision;ready=true;init_error=0;
    } else init_error=rc;
    k_mutex_unlock(&config_lock);
    if(rc==-EBUSY)k_work_reschedule_for_queue(&storage_queue,k_work_delayable_from_work(work),K_MSEC(25));
}
K_WORK_DELAYABLE_DEFINE(boot_apply_work,boot_apply);
int lism_studio_model_start(void) {
    k_work_queue_start(&storage_queue,storage_stack,K_THREAD_STACK_SIZEOF(storage_stack),10,NULL);
    status.boot_id=sys_rand32_get();if(!status.boot_id)status.boot_id=1;
    status.role=lism_studio_role();status.model_size=sizeof(active);
    lism_studio_holdtap_export(&active);
    memcpy(stock_holdtap,active.holdtap,sizeof(stock_holdtap));
    int rc=factory_image(&active);
    if(!rc)rc=validate(&active);
    if(rc){init_error=rc;LOG_ERR("Studio defaults invalid %d",rc);return rc;}
    /* While ready is false all live readers use stock behavior. Boot may be
     * retried without allocating or exposing a partial image. */
    struct lism_snapshot_info info;
    rc=lism_studio_storage_read(&active,sizeof(active),&info);
    if(!rc) {
        rc=lism_model_upgrade(&active,info.length);
        if(!rc){boot_generation=info.generation;rc=apply(&active,true);}
        if(!rc)status.snapshot_generation=info.generation;
    } else if(rc==-ENOENT) {
        rc=factory_image(&active);
        if(!rc)rc=apply(&active,true);
    }
    if(rc==-EBUSY) {
        init_error=-EAGAIN;k_work_reschedule_for_queue(&storage_queue,&boot_apply_work,K_MSEC(25));return 0;
    }
    if(rc){LOG_ERR("Studio snapshot not applied %d; preserved for recovery",rc);init_error=rc;return rc;}
    status.persisted_revision=status.active_revision;ready=true;
    LOG_INF("LisM Studio ready: role %u, 42+16 inputs, snapshot %u",status.role,status.snapshot_generation);return 0;
}
void lism_studio_get_status(struct lism_studio_status *out) {
    k_mutex_lock(&config_lock,K_FOREVER);
    *out=status;out->flags=(ready?1:0)|(ready && undo?2:0)|(saving?4:0)|(save_failed?8:0);
    k_mutex_unlock(&config_lock);
}
bool lism_studio_module_enabled(unsigned module) { return !ready || (module<4 && active.modules[module]); }
void lism_studio_pointer_options(uint16_t *num,uint16_t *den,uint16_t *scroll,bool *snap) {
    unsigned key=irq_lock();*num=ready?active.pointer_numerator:1;*den=ready?active.pointer_denominator:1;
    *scroll=ready?active.scroll_divisor:16;*snap=!ready || active.snap_enabled;irq_unlock(key);
}
static struct lism_pointer_state pointer_state;
void lism_pointer_reset(void){
    unsigned key=irq_lock();pointer_state=(struct lism_pointer_state){0};motion_clear();irq_unlock(key);
}
bool lism_studio_pointer_event(struct input_event *event) {
#if defined(CONFIG_SHIELD_LISM_R)
    /* Receiver mode sends the unscaled pair once to the owner. */
    if(!lism_ble_direct())return true;
#endif
    if(event->type!=INPUT_EV_REL || event->code!=INPUT_REL_Z ||
       event->dev!=DEVICE_DT_GET(DT_NODELABEL(trackball_split_input_right)))return true;
    if(!lism_studio_module_enabled(1))return false;
    lism_plus_activity();
    if(!ready || lism_wheel_mode())return true;
    unsigned key=irq_lock();
    if(active.swap_xy) {
        uint32_t frame=(uint32_t)event->value;
        event->value=(int32_t)((frame<<16)|(frame>>16));
    }
    event->value=lism_scale_frame(&pointer_state,event->value,active.pointer_numerator,
        active.pointer_denominator,active.pointer_y_numerator,active.pointer_y_denominator);
    if(motion.word || motion.tap.id)
        event->value=motion_frame(event->value,k_uptime_get(),epoch);
    irq_unlock(key);return true;
}
/* R24 calibration lives outside the existing snapshot, like lism_game/v1.
 * Transport loss changes the epoch synchronously. Never emit or save samples. */
static int load_motion(const char *name,size_t len,settings_read_cb read,void *arg){
    if(strcmp(name,"v1"))return -ENOENT;
    uint8_t buf[4];
    uint32_t value=0;
    if(len==sizeof(buf) && read(arg,buf,len)==sizeof(buf)){
        uint32_t saved_word=sys_get_le32(buf);
        if(motion_valid(saved_word))value=saved_word;
    }
    unsigned k=irq_lock();motion_apply(value);irq_unlock(k);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(lism_motion_settings,"lism_ball",NULL,load_motion,NULL,NULL);

/* Runs in the authorized command handler under config_lock. No writes or
 * division tables in the capture loop. Save and confirm both values together. */
static int motion_command(unsigned op,uint32_t value,uint32_t token,void *reply,size_t *length){
    if(op>=25){
        if(op==25 && (!active.modules[1] || lism_wheel_mode()))return -EBUSY;
#if defined(CONFIG_SHIELD_LISM_R)
        if(op==25 && !lism_ble_direct())return -ENOTSUP;
#endif
        unsigned k=irq_lock();
        int rc=lism_studio_request_current()?
            motion_poll(op,value,token,k_uptime_get_32(),epoch,reply,length):-ESTALE;
        irq_unlock(k);return rc;
    }
    if(op==24){
        if(!motion_valid(value))return -EINVAL;
        if(token!=motion.word)return -ESTALE;
        if(value!=motion.word){
            uint8_t record[4];sys_put_le32(value,record);
            int rc=settings_save_one("lism_ball/v1",record,sizeof(record));
            if(rc)return rc;
            unsigned k=irq_lock();
            motion_apply(value);
            pointer_state=(struct lism_pointer_state){0};
            irq_unlock(k);
        }
    }else if(op!=23 || value || token)return -EINVAL;
    uint8_t *p=reply;
    p[0]=1;p[1]=4;p[2]=MOTION_SLICE_MS;p[3]=MOTION_BURST;
    sys_put_le32(motion.word,p+4);*length=8;return 0;
}
int lism_studio_command(unsigned op,uint32_t boot,uint32_t revision,uint32_t offset,uint32_t token,
                        const void *data,size_t length,void *reply,size_t *reply_length) {
    int rc=0;bool wait_save=false;*reply_length=0;
    k_mutex_lock(&config_lock,K_FOREVER);
    /* Always invalidate the previous editor, including a rapid CDC reopen. */
    if(boot_reserved || lism_ota_installing()){rc=-EBUSY;goto done;}
    if(op==10) {
        if(!lism_studio_request_current()){rc=-ESTALE;goto done;}
        motion.tap.id=0;
        edit_end();request_relock();zmk_studio_core_lock();
#if defined(CONFIG_SHIELD_LISM_DONGLE)
        usb_begin(offset,boot,revision,length,reply,reply_length);
#endif
        goto done;
    }
    if(!ready){rc=init_error?init_error:-EAGAIN;goto done;}
    if(!authorized()){rc=-EACCES;goto done;}
    if(boot!=status.boot_id || revision!=status.active_revision){rc=-ESTALE;goto done;}
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    const bool local_usb_update=op==16 && offset==USB_CONFIG_V1;
    if(local_usb_update) {
        rc=usb_ota_access(data,length);
        if(rc)goto done;
    } else if((op==14 || op==16) && (relock_pending ||
              zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED)) {
        /* Changing peers, BLE and untagged OTA still need physical unlock. */
        rc=-EACCES;goto done;
    }
    if(lism_studio_usb_granted())
        usb_until=k_uptime_get()+CONFIG_ZMK_STUDIO_LOCK_IDLE_TIMEOUT_SEC*1000;
#endif
    edit_reap();
    /* Home's arena must not serve both a secure visualizer and an
     * 11,424-byte temporary model. Disconnecting releases the session. */
    extern bool lism_stream_session_busy(void);
    if((op==2 || (op==6 && undo) || op==7 || op==8 || op==16) && lism_stream_session_busy()){rc=-EALREADY;goto done;}
    if(op==16) {
        const uint8_t *req=data;
        if(length<OTA_PREFIX || length>OTA_MAX){rc=-EINVAL;goto done;}
        if(editing || saving || save_failed || undo ||
            ((req[1]==OTA_BEGIN || req[1]==OTA_APPLY) && !quiescent())){rc=-EBUSY;goto done;}
        if(req[0]==OTA_ROLE) {
#if defined(CONFIG_SHIELD_LISM_R)
            if(req[1]==OTA_APPLY && !lism_ota_route_guard()){rc=-EBUSY;goto done;}
#endif
#if defined(CONFIG_SHIELD_LISM_DONGLE)
            if(local_usb_update) {
                /* Recheck the current USB session at dispatch. Never fall
                 * back to a physical unlock if the cable has gone away. */
                rc=usb_ota_access(req,length);
                if(!rc)rc=lism_ota_local(req,length,reply);
                if(!rc && req[1]==OTA_PROBE)usb_ota_nonce=sys_get_le32((uint8_t *)reply+4);
                if(!rc && (req[1]==OTA_ABORT || req[1]==OTA_APPLY))usb_ota_nonce=0;
            } else
#endif
            {
                rc=authorized()?lism_ota_local(req,length,reply):-EACCES;
            }
#if defined(CONFIG_SHIELD_LISM_R)
            if(req[1]==OTA_APPLY)lism_ota_route_release();
#endif
            if(!rc && req[1]==OTA_APPLY)boot_reserved=true;
        } else {
            /* The serialized Studio RPC thread may wait for ATT. Leave the
             * config mutex available to disconnect and input handlers. */
            k_mutex_unlock(&config_lock);
            rc=lism_ota_rpc(req,length,reply);
            k_mutex_lock(&config_lock,K_FOREVER);
        }
        if(!rc)*reply_length=OTA_REPLY;
        goto done;
    }
    if(op==31 || op==32){
        extern int lism_stream_consent(bool);
        extern bool lism_stream_allowed(void);
        if(length || offset>1){rc=-EINVAL;goto done;}
        if(op==32){
            if(token!=lism_stream_allowed()){rc=-ESTALE;goto done;}
            if(editing || saving || !quiescent()){rc=-EBUSY;goto done;}
            if(offset && (relock_pending || zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED)){
                rc=-EACCES;goto done;
            }
            rc=lism_stream_consent(offset);
        }
        if(!rc){*(uint8_t*)reply=lism_stream_allowed();*reply_length=1;}
        goto done;
    }
    if(op>=28 && op<=30){
        if(op==29 && (editing || saving || !quiescent())){rc=-EBUSY;goto done;}
        if(op==30)k_mutex_unlock(&config_lock);
        rc=lism_options_command(op,token,data,length,reply,reply_length);
        if(op==30){
            k_mutex_lock(&config_lock,K_FOREVER);
            if(!authorized() || boot!=status.boot_id || revision!=status.active_revision){*reply_length=0;rc=-ESTALE;}
        }
        goto done;
    }
    if(op>=23 && op<=27){
        if(length){rc=-EINVAL;goto done;}
        if((op==24 || op==25) && (editing || saving || !quiescent())){rc=-EBUSY;goto done;}
        rc=motion_command(op,offset,token,reply,reply_length);
        goto done;
    }
    if(op==19 || op==20 || op==21 || op==22){
#if defined(CONFIG_SHIELD_LISM_DONGLE)
        if(length){rc=-EINVAL;goto done;}
        if((op==20 || op==22) && (editing || saving || !quiescent())){rc=-EBUSY;goto done;}
        rc=lism_view_command(op,offset,token,reply,reply_length);
#else
        rc=-ENOTSUP;
#endif
        goto done;
    }
    if(op==17 || op==18){
        if(length){rc=-EINVAL;goto done;}
        if(op==18 && (editing || saving || !quiescent())){rc=-EBUSY;goto done;}
        rc=lism_game_control(op,offset,token,reply,reply_length);goto done;
    }
    if(op==15){lism_diag(reply,reply_length);goto done;}
    if(op==13 || op==14){
        if(length || (op==14 && (editing || saving || !quiescent()))){rc=-EBUSY;goto done;}
        rc=lism_plus_control(op,offset,token,reply,reply_length);goto done;
    }
    if(op==11) {
        unsigned index=0,count=0;uint8_t *out=reply;
        STRUCT_SECTION_FOREACH(zmk_behavior_local_id_map,beh) {
            if(index++<offset)continue;
            if(count==7)break;
            const char *name=zmk_behavior_find_behavior_name_from_local_id(beh->local_id);
            if(!name || strlen(name)>=32){rc=-EOVERFLOW;goto done;}
            sys_put_le32(beh->local_id,out+count*36);memset(out+count*36+4,0,32);
            strcpy((char *)out+count*36+4,name);count++;
        }
        *reply_length=count*36;goto done;
    }
    if(op==1 || op==8 || op==12) {
        if(length || offset>=sizeof(active)){rc=-EINVAL;goto done;}
        struct lism_model *factory=NULL;
        if(op==8) {
            if(editing){rc=-EBUSY;goto done;} /* never allocate two scratch images */
            /* The Web/Android timings query starts at holdtap. No keymap
             * export or model allocation is needed for this or later slices. */
            if(offset>=offsetof(struct lism_model,holdtap)){
                *reply_length=MIN((size_t)256,sizeof(active)-offset);
                rc=lism_model_stock_read(status.role,stock_holdtap,offset,reply,*reply_length);
                goto done;
            }
            factory=malloc(sizeof(*factory));
            if(!factory){rc=-ENOMEM;goto done;}
            rc=factory_image(factory);
            if(rc){free(factory);goto done;}
        }
        *reply_length=MIN((size_t)256,sizeof(active)-offset);
        if(op==12)rc=undo_read(undo,&active,offset,reply,*reply_length);
        else memcpy(reply,(const uint8_t *)(factory?factory:&active)+offset,*reply_length);
        if(factory)free(factory);
        goto done;
    }
    if(saving){rc=-EBUSY;goto done;}
    if(op==9){if(!editing || token!=edit_token){rc=-ESTALE;goto done;}edit_end();goto done;}
    if(op==2) {
        if(editing){rc=-EBUSY;goto done;}
        uint32_t nonce=sys_rand32_get();if(!nonce)nonce=1;
        struct lism_model *draft=malloc(sizeof(*draft));
        if(!draft){rc=-ENOMEM;goto done;}
        memcpy(draft,&active,sizeof(*draft));
        unsigned key=irq_lock();if(!authorized()){irq_unlock(key);free(draft);rc=-EACCES;goto done;}
        editing=draft;
        edit_epoch=request_epoch;edit_revision=revision;lease_deadline=k_uptime_get()+15000;
        edit_token=nonce;
        irq_unlock(key);
        rc=k_work_reschedule_for_queue(&storage_queue,&edit_timer,K_MSEC(15001));
        if(rc<0){edit_end();goto done;}
        sys_put_le32(edit_token,reply);*reply_length=4;rc=0;goto done;
    }
    if(op==3 || op==4) {
        if(!editing || edit_epoch!=request_epoch || edit_epoch!=epoch || edit_revision!=revision || token!=edit_token){rc=-ESTALE;goto done;}
        if(op==3) {
            if(!length || length>256 || offset>sizeof(*editing) || length>sizeof(*editing)-offset){rc=-EINVAL;goto done;}
            unsigned key=irq_lock();if(!authorized()){irq_unlock(key);rc=-EACCES;goto done;}
            memcpy((uint8_t *)editing+offset,data,length);lease_deadline=k_uptime_get()+15000;irq_unlock(key);goto done;
        }
        rc=apply(editing,false);edit_end();goto done;
    }
    if(editing){rc=-EBUSY;goto done;}
    if(op==5) {
        unsigned key=irq_lock();if(!authorized()){irq_unlock(key);rc=-EACCES;goto done;}
        if(!undo && !save_failed){status.persisted_revision=status.active_revision;irq_unlock(key);goto done;}
        edit_revision=revision;
        saving=true;save_failed=false;k_sem_reset(&save_done);
        irq_unlock(key);
        /* Accepted SAVE is explicit durable intent: finish even if its host
         * disconnects. Its response remains bound to the original epoch. */
        rc=k_work_submit_to_queue(&storage_queue,&store_work);
        if(rc<0){saving=false;save_failed=true;goto done;}
        rc=0;wait_save=true;goto done;
    }
    if(op==6) {
        if(!undo){rc=apply(&active,false);goto done;}
        struct lism_model *previous=malloc(sizeof(*previous));
        if(!previous){rc=-ENOMEM;goto done;}
        rc=undo_read(undo,&active,0,previous,sizeof(*previous));
        if(!rc)rc=apply(previous,false);
        free(previous);
        goto done;
    }
    if(op==7) {
        struct lism_model *factory=malloc(sizeof(*factory));
        if(!factory){rc=-ENOMEM;goto done;}
        rc=factory_image(factory);
        if(!rc)rc=apply(factory,false);
        free(factory);goto done;
    }
    rc=-ENOTSUP;
done:
    k_mutex_unlock(&config_lock);
    if(wait_save){if(k_sem_take(&save_done,K_SECONDS(6)))return -ETIMEDOUT;return save_result;}
    return rc;
}

/* Called from the one serialized Studio request thread. Never permit a
 * stream handshake during a model transaction or firmware installation. */
bool lism_stream_available(void){
    if(k_mutex_lock(&config_lock,K_NO_WAIT))return false;
    bool ok=ready&&!boot_reserved&&!saving&&!editing&&!lism_ota_installing()&&lism_studio_request_current();
    k_mutex_unlock(&config_lock);return ok;
}
