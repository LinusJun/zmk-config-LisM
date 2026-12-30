/* Included in the right's BLE host source. All HCI advertising calls below
 * run only from link_work/mode_work on the system queue. RX callbacks request
 * recalculation; they never start/stop a second advertiser. */
#include "ble_route/status.h"
#include <zephyr/sys/atomic.h>
enum right_adv_type {RIGHT_ADV_OFF,RIGHT_ADV_HOST,RIGHT_ADV_STATUS};
static enum right_adv_type right_adv;
static atomic_t right_adv_consumed;
static int64_t right_status_updated;
static uint8_t right_status_sequence,right_status_profile=255,right_status_flags;
static bool right_status_burst;
static uint32_t right_status_poll_ms=300;
static void right_host_presence(struct bt_conn *conn,void *arg){
    bool *occupied=arg;struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.id==0 && info.role==BT_CONN_ROLE_PERIPHERAL &&
       (info.state==BT_CONN_STATE_CONNECTED || info.state==BT_CONN_STATE_DISCONNECTING))*occupied=true;
}
static void right_left_presence(struct bt_conn *conn,void *arg){
    bool *ready=arg;struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_CENTRAL &&
       info.state==BT_CONN_STATE_CONNECTED && bt_conn_get_security(conn)>=BT_SECURITY_L2 &&
       lism_ble_left_addr(bt_conn_get_dst(conn)))*ready=true;
}
uint32_t lism_ble_host_poll_ms(void){return right_status_poll_ms;}
void lism_ble_host_adv_consumed(void){atomic_set(&right_adv_consumed,1);lism_ble_link_wake();}
void lism_ble_host_adv_reset(void){right_adv=RIGHT_ADV_OFF;advertising_status=ZMK_ADV_NONE;atomic_clear(&right_adv_consumed);}
bool lism_ble_host_adv_idle(void){return right_adv==RIGHT_ADV_OFF;}
int lism_ble_host_advertise(void){
    right_status_poll_ms=300;
    if(atomic_set(&right_adv_consumed,0)){right_adv=RIGHT_ADV_OFF;advertising_status=ZMK_ADV_NONE;}
    if(!lism_ble_direct() || !lism_ble_running()){
        if(right_adv!=RIGHT_ADV_OFF){int rc=bt_le_adv_stop();if(rc)return rc;lism_ble_host_adv_reset();}
        return 0;
    }
    bool occupied=false,online=false;bt_conn_foreach(BT_CONN_TYPE_LE,right_host_presence,&occupied);
    struct bt_conn *conn=zmk_ble_active_profile_is_open()?NULL:
        bt_conn_lookup_addr_le(BT_ID_DEFAULT,zmk_ble_active_profile_addr());struct bt_conn_info info;
    if(conn){online=!bt_conn_get_info(conn,&info) && info.state==BT_CONN_STATE_CONNECTED &&
        lism_ble_host_conn(conn) && bt_conn_get_security(conn)>=BT_SECURITY_L2;bt_conn_unref(conn);}
    enum right_adv_type desired=occupied?RIGHT_ADV_STATUS:RIGHT_ADV_HOST;
    bool left_ready=false;bt_conn_foreach(BT_CONN_TYPE_LE,right_left_presence,&left_ready);
    bool burst=desired==RIGHT_ADV_STATUS && !left_ready;
    /* Like Prospector Scanner's split-discovery workaround, yield long
     * radio-quiet windows while the left half is missing. Never gate the
     * existing host invitation on the other half. Once initiating, leave
     * status off regardless of burst phase. No new ACL is created. */
    if(burst){
        uint32_t phase=k_uptime_get()%3000;
        right_status_poll_ms=MIN(300,phase<600?600-phase:3000-phase);
        if(phase>=600 || lism_ble_central_connecting()){
            if(right_adv==RIGHT_ADV_STATUS){int rc=bt_le_adv_stop();if(rc)return rc;lism_ble_host_adv_reset();}
            return 0;
        }
    }
    uint8_t profile=zmk_ble_active_profile_index(),flags=LISM_STATUS_DIRECT|(online?LISM_STATUS_CONNECTED:0);
    if(profile>=5)return -EINVAL;
    if(right_adv==desired && burst==right_status_burst && profile==right_status_profile && flags==right_status_flags &&
       k_uptime_get()-right_status_updated<900)return 0;
    if(right_adv!=RIGHT_ADV_OFF && (right_adv!=desired || burst!=right_status_burst)){
        int rc=bt_le_adv_stop();if(rc)return rc;lism_ble_host_adv_reset();
    }
    uint8_t status[]={LISM_STATUS_UUID,LISM_STATUS_VERSION|profile,flags,++right_status_sequence};
    const struct bt_data ad[]={
        BT_DATA_BYTES(BT_DATA_FLAGS,BT_LE_AD_GENERAL|BT_LE_AD_NO_BREDR),
        BT_DATA_BYTES(BT_DATA_UUID16_SOME,BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL),BT_UUID_16_ENCODE(BT_UUID_BAS_VAL)),
        BT_DATA(BT_DATA_SVC_DATA128,status,sizeof(status))};
    const char *name=bt_get_name();size_t name_len=MIN(strlen(name),25);
    const struct bt_data sd[]={BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE,BT_BYTES_LIST_LE16(CONFIG_BT_DEVICE_APPEARANCE)),
        BT_DATA(strlen(name)>25?BT_DATA_NAME_SHORTENED:BT_DATA_NAME_COMPLETE,name,name_len)};
    BUILD_ASSERT(3+6+2+19==30); /* Main AD <=31 bytes; passive scanners see all status. */
    int rc;
    if(right_adv==desired)rc=bt_le_adv_update_data(ad,ARRAY_SIZE(ad),desired==RIGHT_ADV_HOST?sd:NULL,desired==RIGHT_ADV_HOST?ARRAY_SIZE(sd):0);
    else {
        struct bt_le_adv_param param=*BT_LE_ADV_CONN_FAST_2;
        param.id=BT_ID_DEFAULT;param.options=BT_LE_ADV_OPT_USE_IDENTITY;
        if(desired==RIGHT_ADV_HOST)param.options|=BT_LE_ADV_OPT_CONN;
        else if(!burst){param.interval_min=400;param.interval_max=480;} /* 250..300 ms, burst uses 100..150 ms */
        rc=bt_le_adv_start(&param,ad,ARRAY_SIZE(ad),desired==RIGHT_ADV_HOST?sd:NULL,desired==RIGHT_ADV_HOST?ARRAY_SIZE(sd):0);
    }
    if(!rc){right_adv=desired;advertising_status=desired==RIGHT_ADV_HOST?ZMK_ADV_CONN:ZMK_ADV_NONE;
        right_status_updated=k_uptime_get();right_status_profile=profile;right_status_flags=flags;right_status_burst=burst;}
    else {int stopped=bt_le_adv_stop();if(!stopped)lism_ble_host_adv_reset();}
    return rc;
}
