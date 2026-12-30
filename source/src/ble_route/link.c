/* SPDX-License-Identifier: MIT
 * Two independent receiver bonds. No other half's heartbeat gates data.
 */
#include "mode.h"
#include "receivers.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zmk/events/split_peripheral_status_changed.h>
#include <zmk/ble.h>
#include <zmk/split/bluetooth/service.h>
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(lism_ble_link, CONFIG_ZMK_LOG_LEVEL);

static struct lism_receiver_bank bank = {.version=1};
static bt_addr_le_t peer;
static K_MUTEX_DEFINE(lock);
static bool loaded, identity_ready, advertising;
static uint8_t advertising_id=255;
static bt_addr_le_t advertising_target;
static int selected=-1;
static bool selection_changed;
static int64_t enrollment_until,admission_deadline;
#if defined(CONFIG_SHIELD_LISM_R)
static int64_t peer_query_at;
static uint32_t peer_query_delay_ms=300;
static void peer_retry_reset(void){
    k_mutex_lock(&lock,K_FOREVER);peer_query_at=0;peer_query_delay_ms=300;k_mutex_unlock(&lock);
}
#endif
static atomic_t generation=1;
static zmk_split_transport_peripheral_status_changed_cb_t status_cb;
extern struct zmk_split_transport_peripheral bt_peripheral;
static void link_work_fn(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(link_work,link_work_fn);
BUILD_ASSERT(sizeof(bt_addr_le_t)==LISM_RECEIVER_ADDR_LEN);

uint32_t lism_ble_generation(void) { return (uint32_t)atomic_get(&generation); }
#if defined(CONFIG_LISM_STUDIO)
#include <studio/transport.h>
#include <zmk/studio/core.h>
#endif
void lism_ble_new_generation(void) {
    atomic_inc(&generation);
#if defined(CONFIG_LISM_STUDIO)
    lism_rpc_session_reset();zmk_studio_core_lock();
#endif
}
void lism_ble_link_wake(void) { k_work_reschedule(&link_work,K_NO_WAIT); }
bool lism_ble_left_addr(const bt_addr_le_t *addr) {
    k_mutex_lock(&lock,K_FOREVER);
    bool result=bt_addr_le_cmp(&peer,BT_ADDR_LE_ANY) && !bt_addr_le_cmp(&peer,addr);
    k_mutex_unlock(&lock); return result;
}
bool lism_ble_companion_ready(void) {
    k_mutex_lock(&lock,K_FOREVER); bool result=bt_addr_le_cmp(&peer,BT_ADDR_LE_ANY);
    k_mutex_unlock(&lock); return result;
}
static bool receiver_known(const bt_addr_le_t *addr) {
    k_mutex_lock(&lock,K_FOREVER); bool result=lism_receiver_find(&bank,addr)>=0;
    k_mutex_unlock(&lock); return result;
}
bool lism_ble_control_conn(struct bt_conn *conn) {
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_PERIPHERAL || info.id!=0)return false;
#if defined(CONFIG_SHIELD_LISM_R)
    if(zmk_ble_profile_index(bt_conn_get_dst(conn))>=0)return false;
#endif
    return receiver_known(bt_conn_get_dst(conn));
}
bool lism_ble_host_conn(struct bt_conn *conn) {
#if defined(CONFIG_SHIELD_LISM_R)
    struct bt_conn_info info;
    if(!lism_ble_direct() || bt_conn_get_info(conn,&info) || info.id || info.role!=BT_CONN_ROLE_PERIPHERAL ||
       receiver_known(bt_conn_get_dst(conn)) || lism_ble_left_addr(bt_conn_get_dst(conn)))return false;
    int profile=zmk_ble_profile_index(bt_conn_get_dst(conn));
    return profile==zmk_ble_active_profile_index() || (profile<0 && zmk_ble_active_profile_is_open());
#else
    ARG_UNUSED(conn); return false;
#endif
}
bool lism_ble_pairing_allowed(struct bt_conn *conn) {
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info))return false;
    if(info.role==BT_CONN_ROLE_CENTRAL)return LISM_RIGHT && lism_ble_control_enabled() && lism_ble_left_addr(bt_conn_get_dst(conn));
    if(info.id==1)return LISM_LEFT && lism_ble_left_addr(bt_conn_get_dst(conn));
    if(info.id!=0)return false;
    if(LISM_RIGHT && lism_ble_direct())return lism_ble_host_conn(conn);
    k_mutex_lock(&lock,K_FOREVER);
    bool allowed=receiver_known(bt_conn_get_dst(conn)) || bank.count<2;
    k_mutex_unlock(&lock); return allowed;
}
bool lism_ble_split_conn(struct bt_conn *conn) {
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_PERIPHERAL || bt_conn_get_security(conn)<BT_SECURITY_L2)return false;
    if(info.id==1)return LISM_LEFT && lism_ble_left_addr(bt_conn_get_dst(conn));
    return info.id==0 && lism_ble_control_conn(conn);
}
bool lism_ble_data_conn(struct bt_conn *conn) {
    struct bt_conn_info info;
    if(!lism_ble_running() || bt_conn_get_info(conn,&info) || info.state!=BT_CONN_STATE_CONNECTED || !lism_ble_split_conn(conn))return false;
    return lism_ble_direct() ? LISM_LEFT && info.id==1 : info.id==0;
}
static void choose_data(struct bt_conn *conn,void *arg) {
    struct bt_conn **out=arg;
    if(!*out && lism_ble_data_conn(conn))*out=bt_conn_ref(conn);
}
struct bt_conn *lism_ble_data_connection(void) {
    struct bt_conn *conn=NULL; bt_conn_foreach(BT_CONN_TYPE_LE,choose_data,&conn); return conn;
}
static void count_id(struct bt_conn *conn,void *arg) {
    bool *ids=arg; struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_PERIPHERAL &&
       info.state!=BT_CONN_STATE_DISCONNECTED && info.id<2)ids[info.id]=true;
}
static void close_old(struct bt_conn *conn,void *unused) {
    ARG_UNUSED(unused); struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_PERIPHERAL)return;
    if(LISM_RIGHT || (lism_ble_direct()?info.id==1:info.id==0))
        bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
void lism_ble_link_close_data(void) {
    int rc=bt_le_adv_stop();
    if(!rc){advertising=false;advertising_id=255;
#if defined(CONFIG_SHIELD_LISM_R)
        lism_ble_host_adv_reset();
#endif
    }
    bt_conn_foreach(BT_CONN_TYPE_LE,close_old,NULL);
}
bool lism_ble_link_data_closed(void) {
    bool ids[2]={0};bt_conn_foreach(BT_CONN_TYPE_LE,count_id,ids);
#if defined(CONFIG_SHIELD_LISM_R)
    return !ids[0] && !advertising && lism_ble_host_adv_idle();
#else
    return !(lism_ble_direct()?ids[1]:ids[0]);
#endif
}
int lism_ble_receiver_select(unsigned index) {
    k_mutex_lock(&lock,K_FOREVER);int rc=index<bank.count?0:-ENOENT;
    if(!rc){selection_changed=true;selected=index;}
    k_mutex_unlock(&lock);
    return rc; /* Mode worker owns release, fences and physical disconnection. */
}
bool lism_ble_receiver_selection_changed(void){
    k_mutex_lock(&lock,K_FOREVER);bool changed=selection_changed;selection_changed=false;
    k_mutex_unlock(&lock);return changed;
}
void lism_ble_receiver_auto(void) { selection_changed=selected!=-1;selected=-1;lism_ble_link_wake(); }
void lism_ble_enroll(void) { enrollment_until=k_uptime_get()+60000;selected=-1;lism_ble_link_wake(); }
static struct zmk_split_transport_status status(void) {
    struct bt_conn *conn=lism_ble_data_connection();bool connected=conn!=NULL;if(conn)bt_conn_unref(conn);
    return (struct zmk_split_transport_status){.available=loaded,.enabled=true,.connections=connected?
        ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED:ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_DISCONNECTED};
}
static int set_callback(zmk_split_transport_peripheral_status_changed_cb_t cb){status_cb=cb;return 0;}
static int set_enabled(bool enabled){ARG_UNUSED(enabled);lism_ble_link_wake();return 0;}
static const struct zmk_split_transport_peripheral_api api={.report_event=zmk_split_transport_peripheral_bt_report_event,
    .set_enabled=set_enabled,.get_status=status,.set_status_callback=set_callback};
ZMK_SPLIT_TRANSPORT_PERIPHERAL_REGISTER(bt_peripheral,&api,0);
struct zmk_split_transport_peripheral *zmk_split_transport_peripheral_bt(void){return &bt_peripheral;}
bool zmk_split_bt_peripheral_is_connected(void){return status().connections==ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED;}
bool zmk_split_bt_peripheral_is_bonded(void){return bank.count!=0;}

/* Admission of a receiver is completed by an encrypted read of our paired
 * receiver's companion service, never by connection or an arbitrary bond. */
static struct bt_uuid_128 peer_uuid=BT_UUID_INIT_128(LISM_COMPANION_UUID);
static struct bt_gatt_discover_params discovery;
static struct bt_gatt_read_params reader;
static struct bt_gatt_write_params writer;
static struct bt_conn *client;
static uint8_t wire[8],read_wire[8],read_len;
static bool pending;
static bt_addr_le_t pending_receiver;
static void finish(void){if(client){bt_conn_unref(client);client=NULL;}}
static uint8_t read_cb(struct bt_conn *conn,uint8_t err,struct bt_gatt_read_params *params,const void *data,uint16_t len){
    ARG_UNUSED(params);k_mutex_lock(&lock,K_FOREVER);
    if(client!=conn){k_mutex_unlock(&lock);return BT_GATT_ITER_STOP;}
    if(!err && data && read_len+len<=sizeof(read_wire)){memcpy(read_wire+read_len,data,len);read_len+=len;k_mutex_unlock(&lock);return BT_GATT_ITER_CONTINUE;}
    if(!err && !data && read_len==8 && read_wire[0]==1){
        bt_addr_le_t next;memcpy(&next,read_wire+1,sizeof(next));
        bool valid=next.type<=BT_ADDR_LE_RANDOM && (!bt_addr_le_cmp(&next,BT_ADDR_LE_ANY) ||
            !bt_addr_le_cmp(&peer,BT_ADDR_LE_ANY) || !bt_addr_le_cmp(&peer,&next));
        if(valid){pending_receiver=*bt_conn_get_dst(conn);pending=true;}
    }
    finish();k_mutex_unlock(&lock);lism_ble_link_wake();return BT_GATT_ITER_STOP;
}
static void start_read(struct bt_conn *conn,uint16_t handle){
    read_len=0;reader=(struct bt_gatt_read_params){.func=read_cb,.handle_count=1,.single={.handle=handle}};
    if(bt_gatt_read(conn,&reader))finish();
}
static void wrote(struct bt_conn *conn,uint8_t err,struct bt_gatt_write_params *params){
    k_mutex_lock(&lock,K_FOREVER);if(client==conn){if(err)finish();else start_read(conn,params->handle);}k_mutex_unlock(&lock);
}
static uint8_t found(struct bt_conn *conn,const struct bt_gatt_attr *attr,struct bt_gatt_discover_params *params){
    ARG_UNUSED(params);k_mutex_lock(&lock,K_FOREVER);
    if(client==conn){
        if(!attr)finish();else{
            uint16_t handle=((const struct bt_gatt_chrc*)attr->user_data)->value_handle;
            if(!LISM_LEFT)start_read(conn,handle);else{
                bt_addr_le_t ids[2];size_t count=2;bt_id_get(ids,&count);
                if(count!=2)finish();else{wire[0]=1;memcpy(wire+1,&ids[1],sizeof(ids[1]));
                    writer=(struct bt_gatt_write_params){.func=wrote,.handle=handle,.data=wire,.length=8};
                    if(bt_gatt_write(conn,&writer))finish();}
            }
        }
    }
    k_mutex_unlock(&lock);return BT_GATT_ITER_STOP;
}
void lism_ble_peer_poll(struct bt_conn *conn){
    struct bt_conn_info info;
    if(!loaded || !identity_ready || bt_conn_get_info(conn,&info) || info.id ||
       info.role!=BT_CONN_ROLE_PERIPHERAL || bt_conn_get_security(conn)<BT_SECURITY_L2 ||
       (LISM_RIGHT && lism_ble_direct()))return;
    k_mutex_lock(&lock,K_FOREVER);
    if(!client && !pending && (!receiver_known(bt_conn_get_dst(conn)) || ((LISM_LEFT || LISM_RIGHT) && !lism_ble_companion_ready()))){
#if defined(CONFIG_SHIELD_LISM_R)
        /* A receiver may not know the other half yet. Retry slowly instead
         * of performing service discovery after every completed read. */
        int64_t now=k_uptime_get();
        if(now<peer_query_at){k_mutex_unlock(&lock);return;}
        peer_query_at=now+peer_query_delay_ms;
        peer_query_delay_ms=MIN(5000,peer_query_delay_ms*2);
#endif
        client=bt_conn_ref(conn);discovery=(struct bt_gatt_discover_params){.uuid=&peer_uuid.uuid,.func=found,
            .start_handle=BT_ATT_FIRST_ATTRIBUTE_HANDLE,.end_handle=BT_ATT_LAST_ATTRIBUTE_HANDLE,.type=BT_GATT_DISCOVER_CHARACTERISTIC};
        if(bt_gatt_discover(conn,&discovery))finish();
    }
    k_mutex_unlock(&lock);
}
static void poll_peer(struct bt_conn *conn,void *unused){
    ARG_UNUSED(unused);struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_PERIPHERAL && info.id==0 &&
       !(LISM_RIGHT && lism_ble_direct()) && !receiver_known(bt_conn_get_dst(conn)) &&
       admission_deadline && k_uptime_get()>admission_deadline){
        bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);return;
    }
    lism_ble_peer_poll(conn);
}
static void connected(struct bt_conn *conn,uint8_t err){
    struct bt_conn_info info;if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_PERIPHERAL)return;
#if defined(CONFIG_SHIELD_LISM_R)
    peer_retry_reset();
#endif
    advertising=false;advertising_id=255;
#if defined(CONFIG_SHIELD_LISM_R)
    if(lism_ble_direct())lism_ble_host_adv_consumed();
#endif
    if(!err){if(info.id==0 && !receiver_known(bt_conn_get_dst(conn)))admission_deadline=k_uptime_get()+20000;
    if(!lism_ble_pairing_allowed(conn))bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);else bt_conn_set_security(conn,BT_SECURITY_L2);}
    lism_ble_link_wake();
}
static void security_changed(struct bt_conn *conn,bt_security_t level,enum bt_security_err err){
    if(err){if(!lism_ble_host_conn(conn))bt_conn_disconnect(conn,BT_HCI_ERR_AUTH_FAIL);return;}
    if(level>=BT_SECURITY_L2){
#if defined(CONFIG_SHIELD_LISM_R)
        struct bt_conn_info info;
        if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_PERIPHERAL)peer_retry_reset();
#endif
        lism_ble_link_wake();
    }
}
static void disconnected(struct bt_conn *conn,uint8_t reason){
    ARG_UNUSED(reason);k_mutex_lock(&lock,K_FOREVER);
    if(client==conn){bt_gatt_cancel(conn,&discovery);bt_gatt_cancel(conn,&reader);bt_gatt_cancel(conn,&writer);finish();}
    k_mutex_unlock(&lock);
    /* No automatic mode change and no quieting of the other data route. */
    struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_PERIPHERAL &&
       ((lism_ble_direct() && LISM_LEFT && info.id==1) ||
        (!lism_ble_direct() && info.id==0 && receiver_known(bt_conn_get_dst(conn))))){
        lism_ble_new_generation();lism_ble_service_purge();
    }
    lism_ble_link_wake();
}
static void recycled(void){lism_ble_link_wake();}
BT_CONN_CB_DEFINE(lism_ble_link_callbacks)={.connected=connected,.disconnected=disconnected,.security_changed=security_changed,.recycled=recycled};
static const struct bt_data ad[]={BT_DATA_BYTES(BT_DATA_FLAGS,BT_LE_AD_GENERAL|BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_SVC_DATA128,LISM_SPLIT_ROLE_UUID,1,LISM_ROLE)};
static const struct bt_data companion_ad[]={BT_DATA_BYTES(BT_DATA_FLAGS,BT_LE_AD_GENERAL|BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_UUID128_ALL,LISM_COMPANION_UUID)};
struct bond_lookup{const bt_addr_le_t *addr;bool found;};
static void matching_bond(const struct bt_bond_info *bond,void *arg){struct bond_lookup *b=arg;if(!bt_addr_le_cmp(&bond->addr,b->addr))b->found=true;}
#if defined(CONFIG_SHIELD_LISM_R)
static int64_t right_link_delay(bool online){
    if(lism_ble_direct())return lism_ble_host_poll_ms();
    if(!lism_ble_running() || !online)return 300;
    k_mutex_lock(&lock,K_FOREVER);
    int64_t delay=(client || pending)?1000:
        lism_ble_companion_ready()?-1:MIN(5000,MAX(1,peer_query_at-k_uptime_get()));
    k_mutex_unlock(&lock);return delay;
}
#endif
static void link_work_fn(struct k_work *work){
    ARG_UNUSED(work);if(!loaded)return;
    bool online=false;
#if defined(CONFIG_SHIELD_LISM_R)
    bool peer_learned=false;
#endif
    if(!identity_ready){
        if(LISM_LEFT){bt_addr_le_t ids[2];size_t count=2;bt_id_get(ids,&count);if(count<2 && bt_id_create(NULL,NULL)!=1)goto retry;}
        identity_ready=true;
    }
    k_mutex_lock(&lock,K_FOREVER);
    if(pending){
        struct lism_receiver_bank next=bank;int rc=lism_receiver_add(&next,&pending_receiver);
        if(rc>=0 && (!memcmp(&next,&bank,sizeof(bank)) || !settings_save_one("lism_link/receivers_v1",&next,sizeof(next)))){
            bank=next;bt_addr_le_t next_peer;memcpy(&next_peer,read_wire+1,sizeof(next_peer));
            if((LISM_LEFT || LISM_RIGHT) && bt_addr_le_cmp(&next_peer,BT_ADDR_LE_ANY) &&
               bt_addr_le_cmp(&peer,&next_peer) && !settings_save_one("lism_link/peer",&next_peer,sizeof(next_peer))){
                peer=next_peer;
#if defined(CONFIG_SHIELD_LISM_R)
                peer_learned=true;
#endif
            }
            extern int send_position_state(void);send_position_state();
        }
        pending=false;
    }
    k_mutex_unlock(&lock);
#if defined(CONFIG_SHIELD_LISM_R)
    /* Do this outside link.lock: coordination consults the peer address. */
    if(peer_learned)lism_ble_coord_peer_ready();
#endif
    bt_conn_foreach(BT_CONN_TYPE_LE,poll_peer,NULL);
    static int last_status=-1;
    struct zmk_split_transport_status current=status();
    if(status_cb)status_cb(&bt_peripheral,current);
    online=current.connections==ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED;
    if(last_status!=online){last_status=online;raise_zmk_split_peripheral_status_changed((struct zmk_split_peripheral_status_changed){.connected=online});}
#if defined(CONFIG_SHIELD_LISM_R)
    /* Host/status and receiver advertising share one controller instance.
     * mode_work closes the old route on this same queue before changing mode. */
    if(lism_ble_direct() || !lism_ble_running()){lism_ble_host_advertise();goto retry;}
#endif
    if(!lism_ble_running())goto retry;
    bool ids[2]={0};bt_conn_foreach(BT_CONN_TYPE_LE,count_id,ids);
    uint8_t id=0;
    if(LISM_LEFT && lism_ble_companion_ready() && !ids[1] &&
       (lism_ble_direct() || ids[0] || (k_uptime_get()/1200)%4==3))id=1;
    if(ids[id] || (LISM_LEFT && lism_ble_direct() && id==0)){
        if(advertising){bt_le_adv_stop();}
    advertising=false;advertising_id=255;goto retry;
    }
    bt_addr_le_t target=*BT_ADDR_LE_ANY;
    k_mutex_lock(&lock,K_FOREVER);
    if(id==1)target=peer;
    else if(bank.count){
        unsigned phase=(unsigned)(k_uptime_get()/1200)%(bank.count+((bank.count<2 || k_uptime_get()<enrollment_until)?1:0));
        int index=selected>=0?selected:(int)phase;
        if(index<bank.count)memcpy(&target,bank.address[index],sizeof(target));
    }
    k_mutex_unlock(&lock);
    if(advertising && advertising_id==id && !bt_addr_le_cmp(&advertising_target,&target))goto retry;
    if(advertising){bt_le_adv_stop();}
    advertising=false;
    struct bt_le_adv_param param=*BT_LE_ADV_CONN_FAST_2;param.id=id;param.options|=BT_LE_ADV_OPT_USE_IDENTITY;
    struct bond_lookup bond={.addr=&target};bt_foreach_bond(id,matching_bond,&bond);
    int rc;
    if(bt_addr_le_cmp(&target,BT_ADDR_LE_ANY) && bond.found){
        param=*BT_LE_ADV_CONN_DIR_LOW_DUTY(&target);param.id=id;param.options|=BT_LE_ADV_OPT_USE_IDENTITY;
        rc=bt_le_adv_start(&param,NULL,0,NULL,0);
    }else rc=bt_le_adv_start(&param,id?companion_ad:ad,id?ARRAY_SIZE(companion_ad):ARRAY_SIZE(ad),NULL,0);
    if(!rc){advertising=true;advertising_id=id;advertising_target=target;}
retry:
#if defined(CONFIG_SHIELD_LISM_R)
    /* Stable receiver operation is event-driven. Input delivery never
     * waits for this maintenance task; disconnect/security wake it. */
    int64_t delay=right_link_delay(online);
    if(delay>=0)k_work_reschedule(&link_work,K_MSEC(delay));
#else
    k_work_reschedule(&link_work,K_MSEC(300));
#endif
}
static int load(const char *name,size_t len,settings_read_cb read,void *arg){
    if(!strcmp(name,"receivers_v1")){struct lism_receiver_bank next;
        if(len!=sizeof(next) || read(arg,&next,len)!=len || !lism_receiver_bank_valid(&next))return -EINVAL;
        bank=next;return 0;}
    if(!strcmp(name,"peer")){if(len!=sizeof(peer))return -EINVAL;return read(arg,&peer,len)==len?0:-EIO;}
    return -ENOENT;
}
static int commit(void){loaded=true;lism_ble_link_wake();return 0;}
static struct settings_handler handler={.name="lism_link",.h_set=load,.h_commit=commit};
#if !defined(CONFIG_SHIELD_LISM_R)
static enum bt_security_err pairing(struct bt_conn *conn,const struct bt_conn_pairing_feat *const feat){ARG_UNUSED(feat);return lism_ble_pairing_allowed(conn)?BT_SECURITY_ERR_SUCCESS:BT_SECURITY_ERR_PAIR_NOT_ALLOWED;}
static struct bt_conn_auth_cb auth={.pairing_accept=pairing};
#endif
static int init(void){
    int rc=bt_enable(NULL);if(rc && rc!=-EALREADY)return rc;
#if !defined(CONFIG_SHIELD_LISM_R)
    bt_conn_auth_cb_register(&auth);
#endif
    return settings_register(&handler);
}
SYS_INIT(init,APPLICATION,CONFIG_ZMK_BLE_INIT_PRIORITY);
