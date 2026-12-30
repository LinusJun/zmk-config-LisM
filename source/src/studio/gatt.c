/* SPDX-License-Identifier: MIT
 * Studio GATT: encrypted current host only; negotiated ATT-safe fragments; bounded
 * RX writes and no blocking Bluetooth callbacks. No pairing/reset operations. */
#include "config.h"
#include "transport.h"
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/gatt.h>
#include <zmk/ble.h>
#include <zmk/studio/rpc.h>
#include <zmk/studio/core.h>
#include <zmk/events/ble_active_profile_changed.h>
#if defined(CONFIG_SHIELD_LISM_R)
#include <ble_route/mode.h>
#endif
#define UUID(num) BT_UUID_128_ENCODE(num,0x0196,0x6107,0xc967,0xc5cfb1c2482a)
static bool handling_rx;
static atomic_t in_flight;
/* Studio uses the unenhanced ATT bearer. Never infer its MTU from the
 * link-layer packet size. Both peers support the 23-byte fallback. */
static uint8_t chunk[62];
static size_t studio_payload(uint16_t mtu) {
    return mtu < 23 ? 20 : MIN((size_t)mtu-3, sizeof(chunk));
}
static uint32_t flight_epoch;
static struct bt_conn *flight_peer;
static struct k_work_delayable send_work;
/* ATT allocation can wait. Never run it on the input/system workqueue. */
static struct k_work_q tx_queue;
K_THREAD_STACK_DEFINE(tx_stack,2048);
static bool current_host(struct bt_conn *conn) {
    if(!handling_rx || bt_conn_get_security(conn)<BT_SECURITY_L2)return false;
#if defined(CONFIG_SHIELD_LISM_R)
    if(!lism_ble_running() || !lism_ble_direct())return false;
#endif
    struct bt_conn *active=zmk_ble_active_profile_conn();bool same=active==conn;
    if(active)bt_conn_unref(active);
    return same;
}
static void ccc_changed(const struct bt_gatt_attr *attr,uint16_t value) {
    ARG_UNUSED(attr);ARG_UNUSED(value);if(handling_rx)lism_rpc_session_reset();
}
static ssize_t write_request(struct bt_conn *conn,const struct bt_gatt_attr *attr,const void *data,
                             uint16_t len,uint16_t offset,uint8_t flags) {
    ARG_UNUSED(attr);
    if(offset || (flags&BT_GATT_WRITE_FLAG_PREPARE))return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    uint32_t epoch=lism_studio_transport_epoch();
    if(!current_host(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    return lism_rpc_receive(data,len,epoch)?BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES):len;
}
BT_GATT_SERVICE_DEFINE(lism_rpc_interface,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(UUID(0))),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(UUID(1)),BT_GATT_CHRC_WRITE|BT_GATT_CHRC_INDICATE,
        BT_GATT_PERM_WRITE_ENCRYPT,NULL,write_request,NULL),
    BT_GATT_CCC(ccc_changed,BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT));
static void indicated(struct bt_conn *conn,struct bt_gatt_indicate_params *params,uint8_t err) {
    ARG_UNUSED(conn);ARG_UNUSED(params);
    if(err)lism_rpc_reset_if_epoch(flight_epoch);
}
static void destroyed(struct bt_gatt_indicate_params *params) {
    ARG_UNUSED(params);
    if(flight_peer){bt_conn_unref(flight_peer);flight_peer=NULL;}
    atomic_clear(&in_flight);k_work_reschedule_for_queue(&tx_queue,&send_work,K_NO_WAIT);
}
static struct bt_gatt_indicate_params indication={.attr=&lism_rpc_interface.attrs[2],.data=chunk,
    .func=indicated,.destroy=destroyed};
static void send_pending(struct k_work *work) {
    ARG_UNUSED(work);
    if(atomic_get(&in_flight))return;
    uint32_t epoch=lism_studio_transport_epoch();
    struct bt_conn *conn=zmk_ble_active_profile_conn();
    if(!conn)return;
    if(!current_host(conn) || !bt_gatt_is_subscribed(conn,&lism_rpc_interface.attrs[2],BT_GATT_CCC_INDICATE)) {
        bt_conn_unref(conn);return;
    }
    size_t limit=studio_payload(bt_gatt_get_uatt_mtu(conn));
    unsigned key=irq_lock();
    if(epoch!=lism_studio_transport_epoch()){irq_unlock(key);bt_conn_unref(conn);return;}
    size_t len=ring_buf_get(zmk_rpc_get_tx_buf(),chunk,limit);
    flight_epoch=epoch;irq_unlock(key);
    if(!len){bt_conn_unref(conn);return;}
    atomic_set(&in_flight,1);flight_peer=conn;indication.len=len;
    int rc=bt_gatt_indicate(conn,&indication);
    if(rc){bt_conn_unref(flight_peer);flight_peer=NULL;atomic_clear(&in_flight);
        lism_rpc_reset_if_epoch(epoch);}
}
static int start(void) { handling_rx=true;lism_rpc_session_reset();return 0; }
static int stop(void) { handling_rx=false;lism_rpc_session_reset();return 0; }
static void tx(struct ring_buf *buf,size_t added,bool done,void *data) {
    ARG_UNUSED(buf);ARG_UNUSED(added);ARG_UNUSED(done);ARG_UNUSED(data);
    k_work_reschedule_for_queue(&tx_queue,&send_work,K_NO_WAIT);
}
ZMK_RPC_TRANSPORT(gatt,ZMK_TRANSPORT_BLE,start,stop,NULL,tx);
static void disconnected(struct bt_conn *conn,uint8_t reason) {
    ARG_UNUSED(reason);
    /* Any disconnect invalidates an in-progress configuration lease. Split
     * reconnects may interrupt editing, but can never redirect a queued write. */
    ARG_UNUSED(conn);if(handling_rx){lism_rpc_session_reset();zmk_studio_core_lock();}
}
BT_CONN_CB_DEFINE(studio_gatt_connections)={.disconnected=disconnected};
static int host_changed(const zmk_event_t *event) {
    ARG_UNUSED(event);if(handling_rx){lism_rpc_session_reset();zmk_studio_core_lock();}return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(studio_gatt_host,host_changed);
ZMK_SUBSCRIPTION(studio_gatt_host,zmk_ble_active_profile_changed);
static int init(void) {
    k_work_init_delayable(&send_work,send_pending);
    k_work_queue_start(&tx_queue,tx_stack,K_THREAD_STACK_SIZEOF(tx_stack),12,NULL);return 0;
}
SYS_INIT(init,APPLICATION,CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
