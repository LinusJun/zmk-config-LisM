/* One HID host ACL, with the other connection slots reserved for split peers.
 * A legacy connectable advertisement also owns a bt_conn. Do not start a new
 * advertisement until the previous host's last reference has been recycled.
 * This policy never erases bonds or changes saved profile addresses on switch.
 */
#include "ble_route/host.h"
#include <zephyr/sys/atomic.h>

struct lism_host_admission {
    bool valid;
    uint8_t profile;
    int64_t retire_deadline;
};
static struct lism_host_admission host_admissions[CONFIG_BT_MAX_CONN];
static atomic_t host_profile_changing;
static bool host_policy_ready;
static bool host_adv_filtered;
static uint8_t host_advertised_profile;
static K_MUTEX_DEFINE(host_route_lock);
static void lism_host_policy_run(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(host_policy_work, lism_host_policy_run);

int update_advertising(void) {
    if (host_policy_ready) k_work_reschedule(&host_policy_work, K_NO_WAIT);
    return 0;
}

static void lism_host_recycled(void) { update_advertising(); }

static bool lism_host_allowed(struct bt_conn *conn) {
    unsigned index = bt_conn_index(conn);
    if (index >= ARRAY_SIZE(host_admissions)) return false;
    struct lism_host_admission *admission = &host_admissions[index];
    if (!admission->valid || admission->profile != active_profile) return false;
    const bt_addr_le_t *peer = &profiles[admission->profile].peer;
    return !bt_addr_le_cmp(peer, BT_ADDR_LE_ANY) ||
           !bt_addr_le_cmp(peer, bt_conn_get_dst(conn));
}

/* Called only for successful incoming (HID host) connections. The profile is
 * captured now: a delayed pairing_complete must never write a different slot.
 */
static bool lism_host_connected(struct bt_conn *conn) {
    unsigned index = bt_conn_index(conn);
    if (index >= ARRAY_SIZE(host_admissions)) return false;
    int profile = zmk_ble_profile_index(bt_conn_get_dst(conn));
    if (profile < 0 && zmk_ble_profile_is_open(host_advertised_profile))
        profile = host_advertised_profile;
    host_admissions[index] = (struct lism_host_admission){
        .valid = profile == active_profile,
        .profile = profile >= 0 ? profile : 0,
    };
    LOG_INF("BLE host connected: conn=%u profile=%d active=%u admitted=%d",
            index, profile + 1, active_profile + 1, host_admissions[index].valid);
    if (!host_admissions[index].valid) {
        bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        update_advertising();
        return false;
    }
    return true;
}

static void lism_host_disconnected(struct bt_conn *conn) {
    unsigned index = bt_conn_index(conn);
    if (index < ARRAY_SIZE(host_admissions))
        host_admissions[index] = (struct lism_host_admission){0};
}

struct lism_host_inventory { bool present, retry; };
static void lism_host_visit(struct bt_conn *conn, void *context) {
    struct lism_host_inventory *inventory = context;
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) || info.role != BT_CONN_ROLE_PERIPHERAL ||
        !bt_addr_le_cmp(bt_conn_get_dst(conn), BT_ADDR_LE_NONE)) return;
    /* Includes disconnecting/disconnected objects still held by the stack or
     * output queue; their slot is not free until the recycled callback. */
    inventory->present = true;
    if (info.state != BT_CONN_STATE_CONNECTED) return;
    unsigned index = bt_conn_index(conn);
    if (index >= ARRAY_SIZE(host_admissions)) return;
    struct lism_host_admission *admission = &host_admissions[index];
    if (lism_host_allowed(conn)) { admission->retire_deadline = 0; return; }
    if (!admission->retire_deadline) admission->retire_deadline = k_uptime_get() + 1500;
    /* Never block the system work queue waiting for its own HOG sender. */
    if (lism_ble_hog_connection_idle(conn) || k_uptime_get() >= admission->retire_deadline) {
        int rc = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        LOG_INF("BLE host retiring: conn=%u profile=%u active=%u rc=%d",
                index, admission->profile + 1, active_profile + 1, rc);
    }
    inventory->retry = true;
}

static void lism_host_count_bond(const struct bt_bond_info *info, void *context) {
    ARG_UNUSED(info);
    (*(unsigned *)context)++;
}

static void lism_host_policy_run(struct k_work *work) {
    ARG_UNUSED(work);
    if (!host_policy_ready) return;
    k_mutex_lock(&host_route_lock, K_FOREVER);
    if (atomic_get(&host_profile_changing)) {
        k_mutex_unlock(&host_route_lock);
        k_work_reschedule(&host_policy_work, K_MSEC(10));
        return;
    }
    struct lism_host_inventory inventory = {0};
    bt_conn_foreach(BT_CONN_TYPE_LE, lism_host_visit, &inventory);
    bool advertise = !inventory.present && !zmk_ble_active_profile_is_connected();
    unsigned bonds=0;
    bt_foreach_bond(BT_ID_DEFAULT,lism_host_count_bond,&bonds);
    bool filter=!zmk_ble_active_profile_is_open() && bonds<=CONFIG_BT_CTLR_RL_SIZE;
    int rc = 0;
    if (advertising_status != ZMK_ADV_NONE &&
        (!advertise || host_adv_filtered!=filter)) {
        rc = bt_le_adv_stop();
        if (!rc) advertising_status = ZMK_ADV_NONE;
    }
    if (!rc && advertise && advertising_status == ZMK_ADV_NONE) {
        host_advertised_profile = active_profile;
        struct bt_le_adv_param params=*ZMK_ADV_CONN_NAME;
        /* Filter only advertising connection requests. nRF can resolve at
         * most eight identities. If saved bonds exceed that conservative
         * bound, Zephyr may resolve RPAs in the host: retain its open radio
         * path and the application admission guard rather than lock out a
         * saved host or erase bonds. This image has one local identity. */
        BUILD_ASSERT(CONFIG_BT_ID_MAX == 1);
        rc=bt_le_filter_accept_list_clear();
        if(!rc && filter) {
            rc=bt_le_filter_accept_list_add(&profiles[active_profile].peer);
            params.options|=BT_LE_ADV_OPT_FILTER_CONN;
        }
        if(!rc)rc = bt_le_adv_start(&params, zmk_ble_ad, ARRAY_SIZE(zmk_ble_ad), NULL, 0);
        if (!rc) {advertising_status = ZMK_ADV_CONN;host_adv_filtered=filter;}
    }
    k_mutex_unlock(&host_route_lock);
    if (rc) LOG_WRN("BLE host advertisement deferred (%d)", rc);
    if (rc || inventory.retry) k_work_reschedule(&host_policy_work, K_MSEC(rc ? 100 : 10));
}

/* Failures dump the complete pool, including the advertising reservation.
 * No references are retained, and the dump is rate limited to one per 5 s. */
extern int peripheral_slot_index_for_conn(struct bt_conn *conn);
static void lism_host_pool_entry(struct bt_conn *conn, void *context) {
    ARG_UNUSED(context);
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info)) return;
    char addr[BT_ADDR_LE_STR_LEN];
    bt_addr_le_to_str(bt_conn_get_dst(conn), addr, sizeof(addr));
    LOG_INF("BLE pool: conn=%u state=%u role=%u id=%u split=%d profile=%d peer=%s",
            bt_conn_index(conn), info.state, info.role, info.id,
            peripheral_slot_index_for_conn(conn),
            zmk_ble_profile_index(bt_conn_get_dst(conn)) + 1, addr);
}
void lism_ble_pool_diagnose(void) {
    static int64_t next_dump;
    int64_t now = k_uptime_get();
    if (now < next_dump) return;
    next_dump = now + 5000;
    LOG_INF("BLE pool full: max=%d active=%u adv=%u", CONFIG_BT_MAX_CONN,
            active_profile + 1, advertising_status);
    bt_conn_foreach(BT_CONN_TYPE_LE, lism_host_pool_entry, NULL);
    update_advertising();
}
