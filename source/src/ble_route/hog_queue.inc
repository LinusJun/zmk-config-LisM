/* Immutable host snapshots, one pending controller notification. The next
 * mouse frame can merge adjacent motion, never across key/button boundaries. */
#include <zephyr/bluetooth/hci.h>
#include <limits.h>
#include <studio/game_hold.h>
static K_MUTEX_DEFINE(hid_queue_lock);
union host_body {struct zmk_hid_keyboard_report_body keyboard;struct zmk_hid_consumer_report_body consumer;struct zmk_hid_mouse_report_body mouse;};
struct host_item {struct bt_conn *conn;uint8_t type;int64_t started;union host_body body;};
#define HOST_QUEUE_SIZE 96
static struct host_item host_queue[HOST_QUEUE_SIZE];
static unsigned host_head,host_count;
static bool host_busy;
static struct bt_conn *host_inflight;
static uintptr_t host_token;
static int64_t host_submitted;
static void host_send(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(host_work,host_send);
/* The pinned ATT allocator uses NO_WAIT only on the system work queue.
 * Keep notification attempts and the mode-switch fence on that same queue. */
static void host_kick(void){k_work_reschedule(&host_work,K_NO_WAIT);}
static void host_cancel_inflight(void){
    if(!host_busy)return;
    struct bt_conn *conn=host_inflight;
    host_busy=false;host_inflight=NULL;
    bt_conn_unref(conn);
}
static void host_complete(struct bt_conn *conn,void *token){
    k_mutex_lock(&hid_queue_lock,K_FOREVER);
    if(host_busy && host_inflight==conn && host_token==(uintptr_t)token)host_cancel_inflight();
    k_mutex_unlock(&hid_queue_lock);host_kick();
}
static void host_disconnected(struct bt_conn *conn,uint8_t reason){
    ARG_UNUSED(reason);k_mutex_lock(&hid_queue_lock,K_FOREVER);
    /* ATT may discard a queued notification without invoking its completion. */
    if(host_inflight==conn)host_cancel_inflight();
    unsigned kept=0;
    for(unsigned i=0;i<host_count;i++){
        struct host_item *item=&host_queue[(host_head+i)%HOST_QUEUE_SIZE];
        if(item->conn==conn)bt_conn_unref(item->conn);
        else host_queue[(host_head+kept++)%HOST_QUEUE_SIZE]=*item;
    }
    host_count=kept;
    k_mutex_unlock(&hid_queue_lock);host_kick();
}
BT_CONN_CB_DEFINE(lism_hog_callbacks)={.disconnected=host_disconnected};
static bool add16(int16_t a,int16_t b){int32_t sum=(int32_t)a+b;return sum>=INT16_MIN && sum<=INT16_MAX;}
static bool mouse_merge(struct host_item *tail,const struct host_item *item){
    if(tail->conn!=item->conn || tail->type!=2 || item->type!=2 || k_uptime_get()-tail->started>24)return false;
    struct zmk_hid_mouse_report_body *a=&tail->body.mouse;const struct zmk_hid_mouse_report_body *b=&item->body.mouse;
    if(a->buttons!=b->buttons || !add16(a->d_x,b->d_x) || !add16(a->d_y,b->d_y) ||
       !add16(a->d_scroll_x,b->d_scroll_x) || !add16(a->d_scroll_y,b->d_scroll_y))return false;
    a->d_x+=b->d_x;a->d_y+=b->d_y;a->d_scroll_x+=b->d_scroll_x;a->d_scroll_y+=b->d_scroll_y;return true;
}
static int host_enqueue(uint8_t type,const void *data,size_t size,uint8_t profile){
    if(profile>=ZMK_BLE_PROFILE_COUNT)return -ERANGE;
    const bt_addr_le_t *address=zmk_ble_profile_address(profile);
    if(!bt_addr_le_cmp(address,BT_ADDR_LE_ANY))return -ENOTCONN;
    struct bt_conn *conn=bt_conn_lookup_addr_le(BT_ID_DEFAULT,address);if(!conn)return -ENOTCONN;
    struct host_item item={.conn=conn,.type=type,.started=k_uptime_get()};memcpy(&item.body,data,size);
    k_mutex_lock(&hid_queue_lock,K_FOREVER);
    /* Explicit neutral mode-switch frames always bypass the overlay. */
    if(type==0 && data==&zmk_hid_get_keyboard_report()->body){
        item.body.keyboard=zmk_hid_get_keyboard_report()->body;
        lism_game_overlay(item.body.keyboard.keys,sizeof(item.body.keyboard.keys));
    }
    if(host_count && mouse_merge(&host_queue[(host_head+host_count-1)%HOST_QUEUE_SIZE],&item)){
        k_mutex_unlock(&hid_queue_lock);bt_conn_unref(conn);host_kick();return 0;
    }
    if(host_count==HOST_QUEUE_SIZE){
        k_mutex_unlock(&hid_queue_lock);bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);bt_conn_unref(conn);return -ENOBUFS;
    }
    host_queue[(host_head+host_count++)%HOST_QUEUE_SIZE]=item;k_mutex_unlock(&hid_queue_lock);host_kick();return 0;
}
static void host_pop(void){bt_conn_unref(host_queue[host_head].conn);host_head=(host_head+1)%HOST_QUEUE_SIZE;host_count--;}
static void host_send(struct k_work *work){
    ARG_UNUSED(work);k_mutex_lock(&hid_queue_lock,K_FOREVER);
    if(host_busy){
        int64_t elapsed=k_uptime_get()-host_submitted;
        struct bt_conn *stalled=elapsed>=1500?bt_conn_ref(host_inflight):NULL;
        k_mutex_unlock(&hid_queue_lock);
        if(stalled){bt_conn_disconnect(stalled,BT_HCI_ERR_REMOTE_USER_TERM_CONN);bt_conn_unref(stalled);}
        k_work_schedule(&host_work,K_MSEC(stalled?100:1500-elapsed));return;
    }
    if(!host_count){k_mutex_unlock(&hid_queue_lock);return;}
    /* Separate worker and in-flight references. Notifications may allocate
     * with K_FOREVER; never hold the queue mutex while entering the stack. */
    struct host_item item=host_queue[host_head];
    struct bt_conn *conn=bt_conn_ref(item.conn);
    host_pop();
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.state!=BT_CONN_STATE_CONNECTED){
        k_mutex_unlock(&hid_queue_lock);bt_conn_unref(conn);host_kick();return;
    }
    if(item.type==2 && k_uptime_get()-item.started>80){item.body.mouse.d_x=0;item.body.mouse.d_y=0;}
    if(!++host_token)++host_token;
    uintptr_t token=host_token;host_busy=true;host_inflight=bt_conn_ref(conn);host_submitted=k_uptime_get();
    k_mutex_unlock(&hid_queue_lock);
    const unsigned indexes[]={5,9,13};
    const size_t lengths[]={sizeof(item.body.keyboard),sizeof(item.body.consumer),sizeof(item.body.mouse)};
    struct bt_gatt_notify_params params={.attr=&hog_svc.attrs[indexes[item.type]],.data=&item.body,.len=lengths[item.type],.func=host_complete,.user_data=(void*)token};
    int rc=bt_gatt_notify_cb(conn,&params);
    bool disconnect=false,secure=false;
    k_mutex_lock(&hid_queue_lock,K_FOREVER);
    if(rc && host_busy && host_token==token && host_inflight==conn){
        host_cancel_inflight();
        bool connected=!bt_conn_get_info(conn,&info) && info.state==BT_CONN_STATE_CONNECTED;
        if(connected && rc!=-ENOTCONN && rc!=-ECONNRESET){
            if(k_uptime_get()-item.started>1500 || host_count==HOST_QUEUE_SIZE)disconnect=true;
            else{
                /* Prepend a refused item, preserving transition order. */
                item.conn=bt_conn_ref(conn);host_head=(host_head+HOST_QUEUE_SIZE-1)%HOST_QUEUE_SIZE;
                host_queue[host_head]=item;host_count++;secure=rc==-EPERM;
            }
        }
    }
    bool in_flight=host_busy && host_token==token;
    k_mutex_unlock(&hid_queue_lock);
    if(secure)bt_conn_set_security(conn,BT_SECURITY_L2);
    if(disconnect)bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    bt_conn_unref(conn);
    if(rc)k_work_schedule(&host_work,K_MSEC(4));
    else if(in_flight)k_work_schedule(&host_work,K_MSEC(1500));
}
void lism_ble_hog_purge(void){
    k_mutex_lock(&hid_queue_lock,K_FOREVER);while(host_count)host_pop();
    struct bt_conn_info info;
    if(host_busy && (bt_conn_get_info(host_inflight,&info) || info.state!=BT_CONN_STATE_CONNECTED))host_cancel_inflight();
    k_mutex_unlock(&hid_queue_lock);
}
#define HOST_PRODUCER(kind,index) \
int zmk_hog_send_##kind##_report_to_profile(struct zmk_hid_##kind##_report_body *report,uint8_t profile){return host_enqueue(index,report,sizeof(*report),profile);} \
int zmk_hog_send_##kind##_report(struct zmk_hid_##kind##_report_body *report){return zmk_hog_send_##kind##_report_to_profile(report,zmk_ble_active_profile_index());}
HOST_PRODUCER(keyboard,0)
HOST_PRODUCER(consumer,1)
HOST_PRODUCER(mouse,2)

bool lism_ble_hog_idle(void){k_mutex_lock(&hid_queue_lock,K_FOREVER);bool idle=!host_busy && !host_count;k_mutex_unlock(&hid_queue_lock);return idle;}

bool lism_ble_hog_connection_idle(struct bt_conn *conn){
    k_mutex_lock(&hid_queue_lock,K_FOREVER);
    bool idle=!(host_busy && host_inflight==conn);
    for(unsigned i=0;idle && i<host_count;i++)
        idle=host_queue[(host_head+i)%HOST_QUEUE_SIZE].conn!=conn;
    k_mutex_unlock(&hid_queue_lock);return idle;
}
