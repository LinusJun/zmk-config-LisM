/* SPDX-License-Identifier: MIT
 * HCI helpers adapted from 4mplelab/zmk-feature-ble-radio edde9b2f.
 * Sampling is explicit and is never done on the key or sensor path. */
#include "radio.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
LOG_MODULE_DECLARE(zmk,CONFIG_ZMK_LOG_LEVEL);
static int8_t requested=8,applied_tx=8;
static uint8_t reason;
static uint32_t disconnected_at;
bool lism_power_valid(int8_t n){
    return n==8 || n==4 || n==0 || n==-4 || n==-8 || n==-12 || n==-16 || n==-20 || n==-40;
}
static int write_tx(uint8_t handle_type, uint16_t handle, int8_t dbm) {
    struct bt_hci_cp_vs_write_tx_power_level *cp;
    struct net_buf *buf, *rsp = NULL;

    buf = bt_hci_cmd_create(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL, sizeof(*cp));
    if (!buf) {
        return -ENOBUFS;
    }
    cp = net_buf_add(buf, sizeof(*cp));
    cp->handle_type = handle_type;
    cp->handle = sys_cpu_to_le16(handle);
    cp->tx_power_level = dbm;

    int err = bt_hci_cmd_send_sync(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL, buf, &rsp);
    if (!err && rsp) {
        const struct bt_hci_rp_vs_write_tx_power_level *rp = (void *)rsp->data;
        applied_tx = rp->selected_tx_power;
    }
    if (rsp) {
        net_buf_unref(rsp);
    }
    return err;
}

static void apply_tx_conn(struct bt_conn *conn, void *data) {
    uint16_t handle;
    struct bt_conn_info info;

    if (bt_conn_get_info(conn, &info) || info.state != BT_CONN_STATE_CONNECTED ||
        bt_hci_get_conn_handle(conn, &handle)) {
        return;
    }
    int err = write_tx(BT_HCI_VS_LL_HANDLE_TYPE_CONN, handle, *(int8_t *)data);
    if (err) {
        LOG_WRN("TX power on connection %u: %d", handle, err);
    }
}

/* Advertising and scanning keep their level; connections start at the build's default. */
static void apply_tx_work_handler(struct k_work *work) {
    int8_t dbm = requested;

    write_tx(BT_HCI_VS_LL_HANDLE_TYPE_ADV, 0, dbm);
#if IS_ENABLED(CONFIG_BT_OBSERVER)
    write_tx(BT_HCI_VS_LL_HANDLE_TYPE_SCAN, 0, dbm);
#endif
    bt_conn_foreach(BT_CONN_TYPE_LE, apply_tx_conn, &dbm);
    LOG_INF("TX power %d dBm (applied %d dBm)", dbm, applied_tx);
}

/* HCI commands are sent from the system work queue, not from the Bluetooth callbacks. */
static K_WORK_DELAYABLE_DEFINE(apply_tx_work, apply_tx_work_handler);

static void connected(struct bt_conn *conn, uint8_t err) {
    if (!err && requested!=8) {
        k_work_reschedule(&apply_tx_work, K_MSEC(50));
    }
}


static void lost(struct bt_conn *conn,uint8_t code){
    ARG_UNUSED(conn);reason=code;disconnected_at=k_uptime_get()/1000;
}
BT_CONN_CB_DEFINE(lism_radio_cb)={.connected=connected,.disconnected=lost};
void lism_radio_power(int8_t dbm){
    if(!lism_power_valid(dbm) || requested==dbm)return;
    requested=dbm;k_work_reschedule(&apply_tx_work,K_MSEC(50));
}
uint8_t lism_last_disconnect(uint32_t *t){*t=disconnected_at;return reason;}
int8_t lism_applied_tx(void){return applied_tx;}
#ifdef CONFIG_LISM_STUDIO
#define RSSI_UNKNOWN 127
static int8_t read_rssi(uint16_t handle) {
    struct bt_hci_cp_read_rssi *cp;
    struct net_buf *buf, *rsp = NULL;
    int8_t rssi = RSSI_UNKNOWN;

    buf = bt_hci_cmd_create(BT_HCI_OP_READ_RSSI, sizeof(*cp));
    if (!buf) {
        return rssi;
    }
    cp = net_buf_add(buf, sizeof(*cp));
    cp->handle = sys_cpu_to_le16(handle);
    if (bt_hci_cmd_send_sync(BT_HCI_OP_READ_RSSI, buf, &rsp) == 0 && rsp) {
        const struct bt_hci_rp_read_rssi *rp = (void *)rsp->data;
        if (rp->status == 0) {
            rssi = rp->rssi;
        }
    }
    if (rsp) {
        net_buf_unref(rsp);
    }
    return rssi;
}


int8_t lism_radio_rssi(struct bt_conn *c) {
    uint16_t h;
    if(!c || bt_hci_get_conn_handle(c,&h))return RSSI_UNKNOWN;
    return read_rssi(h);
}
#endif
