/* SPDX-License-Identifier: MIT
 * One-shot authenticated mode transaction. The ACK never gates normal input.
 */
#include "mode.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/kernel.h>
static struct bt_uuid_128 uuid=BT_UUID_INIT_128(LISM_ROUTE_UUID);
static K_MUTEX_DEFINE(lock);
#if defined(CONFIG_SHIELD_LISM_R)
static uint8_t desired[7],sending[7],received[7],length;
static bool pending,busy,written;
static int64_t window_until,retry_at;
static struct bt_conn *connection;
static uint16_t handle;
static struct bt_gatt_discover_params discovery;
static struct bt_gatt_write_params writer;
static struct bt_gatt_read_params reader;
static void coord_work_fn(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(coord_work,coord_work_fn);
void lism_ble_coord_wake(void){k_work_reschedule(&coord_work,K_NO_WAIT);}
void lism_ble_coord_peer_ready(void){
    k_mutex_lock(&lock,K_FOREVER);
    if(pending){window_until=k_uptime_get()+5000;retry_at=window_until+30000;}
    k_mutex_unlock(&lock);lism_ble_coord_wake();
}
bool lism_ble_coord_pending(void){return pending && k_uptime_get()<window_until;}
void lism_ble_coord_request(uint8_t mode){
    k_mutex_lock(&lock,K_FOREVER);desired[0]=3;desired[1]=mode;
    do{bt_rand(desired+2,4);}while(!sys_get_le32(desired+2));
    desired[6]=0;pending=true;written=false;window_until=k_uptime_get()+5000;retry_at=window_until+30000;
    k_mutex_unlock(&lock);k_work_reschedule(&coord_work,K_NO_WAIT);
}
static void close_client(void){
    struct bt_conn *old=connection;connection=NULL;
    busy=written=false;handle=0;
    if(old){bt_gatt_cancel(old,&discovery);bt_gatt_cancel(old,&writer);bt_gatt_cancel(old,&reader);bt_conn_unref(old);}
}
static void find_peer(struct bt_conn *conn,void *unused){
    ARG_UNUSED(unused);struct bt_conn_info info;
    if(!connection && !bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_CENTRAL &&
       info.state==BT_CONN_STATE_CONNECTED && bt_conn_get_security(conn)>=BT_SECURITY_L2 &&
       lism_ble_left_addr(bt_conn_get_dst(conn)))connection=bt_conn_ref(conn);
}
static uint8_t found(struct bt_conn *conn,const struct bt_gatt_attr *attr,struct bt_gatt_discover_params *params){
    ARG_UNUSED(params);k_mutex_lock(&lock,K_FOREVER);
    if(conn==connection){handle=attr?((const struct bt_gatt_chrc*)attr->user_data)->value_handle:0;busy=false;}
    k_mutex_unlock(&lock);return BT_GATT_ITER_STOP;
}
static void wrote(struct bt_conn *conn,uint8_t err,struct bt_gatt_write_params *params){
    ARG_UNUSED(params);k_mutex_lock(&lock,K_FOREVER);
    if(conn==connection){written=!err && !memcmp(sending,desired,6);busy=false;}
    k_mutex_unlock(&lock);
}
static uint8_t read_ack(struct bt_conn *conn,uint8_t err,struct bt_gatt_read_params *params,const void *data,uint16_t len){
    ARG_UNUSED(params);k_mutex_lock(&lock,K_FOREVER);
    if(conn!=connection){k_mutex_unlock(&lock);return BT_GATT_ITER_STOP;}
    if(!err && data && length+len<=sizeof(received)){memcpy(received+length,data,len);length+=len;k_mutex_unlock(&lock);return BT_GATT_ITER_CONTINUE;}
    if(!err && !data && length==7 && !memcmp(desired,received,6) && received[6]==1)pending=false;
    if(err){written=false;}
    busy=false;
    /* A not-yet-applied ACK must not create an unbounded immediate read loop. */
    k_work_reschedule(&coord_work,pending?K_MSEC(200):K_NO_WAIT);
    k_mutex_unlock(&lock);return BT_GATT_ITER_STOP;
}
static void connected(struct bt_conn *conn,uint8_t err){
    ARG_UNUSED(err);struct bt_conn_info info;
    if(!bt_conn_get_info(conn,&info) && info.role==BT_CONN_ROLE_CENTRAL)lism_ble_coord_wake();
}
static void security_changed(struct bt_conn *conn,bt_security_t level,enum bt_security_err err){
    ARG_UNUSED(level);ARG_UNUSED(err);connected(conn,0);
}
static void disconnected(struct bt_conn *conn,uint8_t reason){
    ARG_UNUSED(reason);k_mutex_lock(&lock,K_FOREVER);
    if(conn==connection){close_client();if(lism_ble_direct()){
        pending=true;window_until=k_uptime_get()+5000;retry_at=window_until+30000;
    }}
    k_mutex_unlock(&lock);connected(conn,0);
}
BT_CONN_CB_DEFINE(lism_ble_coord_cb)={.connected=connected,.disconnected=disconnected,.security_changed=security_changed};
static void coord_work_fn(struct k_work *work){
    ARG_UNUSED(work);k_mutex_lock(&lock,K_FOREVER);int64_t now=k_uptime_get(),delay=-1;
    /* Clean up BEFORE testing peer readiness. A missing address must never
     * leave a previous scanner or connection attempt running. */
    if(!lism_ble_running() || !lism_ble_companion_ready()){
        close_client();lism_ble_central_enable(false);
        if(!lism_ble_central_drained())delay=200;
        goto done; /* Mode completion / newly learned peer wakes us. */
    }
    if(pending && now>=retry_at){window_until=now+3000;retry_at=window_until+30000;}
    if(!lism_ble_control_enabled()){
        close_client();lism_ble_central_enable(false);
        if(!lism_ble_central_drained())delay=200;
        else if(pending)delay=MAX(1,retry_at-now);
        goto done;
    }
    lism_ble_central_enable(true);
    if(!connection)bt_conn_foreach(BT_CONN_TYPE_LE,find_peer,NULL);
    if(!pending)goto done; /* Direct mode keeps its link; no idle poll timer. */
    delay=200; /* Keep the proven transaction progression and ACK retry. */
    if(!lism_ble_direct())delay=MIN(delay,MAX(1,window_until-now));
    if(!connection || busy)goto done;
    int rc;
    if(!handle){discovery=(struct bt_gatt_discover_params){.uuid=&uuid.uuid,.func=found,.type=BT_GATT_DISCOVER_CHARACTERISTIC,
        .start_handle=BT_ATT_FIRST_ATTRIBUTE_HANDLE,.end_handle=BT_ATT_LAST_ATTRIBUTE_HANDLE};busy=true;rc=bt_gatt_discover(connection,&discovery);}
    else if(!written){memcpy(sending,desired,sizeof(sending));writer=(struct bt_gatt_write_params){.handle=handle,.func=wrote,.data=sending,.length=sizeof(sending)};busy=true;rc=bt_gatt_write(connection,&writer);}
    else{length=0;reader=(struct bt_gatt_read_params){.func=read_ack,.handle_count=1,.single={.handle=handle}};busy=true;rc=bt_gatt_read(connection,&reader);}
    if(rc)busy=false;
done:
    if(delay>=0)k_work_reschedule(&coord_work,K_MSEC(delay));
    k_mutex_unlock(&lock);
}
#elif defined(CONFIG_SHIELD_LISM_L)
static uint8_t requested[7];
bool lism_ble_coord_pending(void){return false;}
void lism_ble_coord_request(uint8_t mode){ARG_UNUSED(mode);}
static bool authorized(struct bt_conn *conn){
    struct bt_conn_info info;return !bt_conn_get_info(conn,&info) && info.id==1 &&
        info.role==BT_CONN_ROLE_PERIPHERAL && bt_conn_get_security(conn)>=BT_SECURITY_L2 && lism_ble_left_addr(bt_conn_get_dst(conn));
}
static ssize_t write_mode(struct bt_conn *conn,const struct bt_gatt_attr *attr,const void *buf,uint16_t len,uint16_t offset,uint8_t flags){
    ARG_UNUSED(attr);ARG_UNUSED(flags);const uint8_t *p=buf;
    if(!authorized(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if(offset || len!=7 || p[0]!=3 || p[1]>1 || !sys_get_le32(p+2) || p[6])return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    k_mutex_lock(&lock,K_FOREVER);
    if(!memcmp(requested+2,p+2,4) && requested[1]!=p[1]){k_mutex_unlock(&lock);return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);}
    int rc=lism_ble_request(p[1],-1);
    if(!rc){memcpy(requested,p,7);}
    k_mutex_unlock(&lock);
    return rc?BT_GATT_ERR(BT_ATT_ERR_UNLIKELY):len;
}
static ssize_t read_mode(struct bt_conn *conn,const struct bt_gatt_attr *attr,void *buf,uint16_t len,uint16_t offset){
    if(!authorized(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    k_mutex_lock(&lock,K_FOREVER);uint8_t reply[7];memcpy(reply,requested,7);
    reply[6]=requested[0]==3 && lism_ble_running() && lism_ble_mode()==requested[1];
    k_mutex_unlock(&lock);return bt_gatt_attr_read(conn,attr,buf,len,offset,reply,sizeof(reply));
}
BT_GATT_SERVICE_DEFINE(lism_ble_route_service,BT_GATT_PRIMARY_SERVICE(&uuid),
    BT_GATT_CHARACTERISTIC(&uuid.uuid,BT_GATT_CHRC_READ|BT_GATT_CHRC_WRITE,
        BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT,read_mode,write_mode,NULL));
#else
bool lism_ble_coord_pending(void){return false;}
void lism_ble_coord_request(uint8_t mode){ARG_UNUSED(mode);}
#endif
