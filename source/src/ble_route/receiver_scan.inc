/* Included in receiver central.c. One system work item owns explicit scan
 * start/stop and reserve -> stop -> create, so RX/input callbacks cannot
 * restart scanning between reservation and connection initiation. */
#define LISM_JOYSTICK_WINDOW_MS 15000
static atomic_t joystick_connected_this_boot;
static struct k_spinlock scan_candidate_lock;
static bt_addr_le_t scan_candidate;
static bool scan_candidate_pending,scan_dirty;
static void split_central_device_found(const bt_addr_le_t *,int8_t,uint8_t,struct net_buf_simple *);
static void receiver_radio_work(struct k_work *work);
K_WORK_DEFINE(receiver_radio,receiver_radio_work);
static void receiver_radio_timer(struct k_work *work){ARG_UNUSED(work);k_work_submit(&receiver_radio);}
K_WORK_DELAYABLE_DEFINE(receiver_radio_recheck,receiver_radio_timer);
static bool receiver_role_allowed(unsigned role){
    if(role>=ARRAY_SIZE(peripherals))return false;
    if(role<2)return true;
    return IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS) &&
        (k_uptime_get()<LISM_JOYSTICK_WINDOW_MS || (atomic_get(&joystick_connected_this_boot)&BIT(role)));
}
static int receiver_scan_stop(void){
    if(!is_scanning && !scan_dirty)return 0;
    int rc=bt_le_scan_stop();
    /* Zephyr removes its explicit-scan flag/callback even if HCI stop fails.
     * Keep dirty until another stop reconciles the controller; never start
     * or initiate a connection on an uncertain scan state. */
    is_scanning=false;scan_dirty=rc!=0;return rc;
}
static int start_scanning(void){k_work_submit(&receiver_radio);return 0;}
static int stop_scanning(void){k_work_submit(&receiver_radio);return 0;}
static int receiver_candidate_role(const bt_addr_le_t *addr){
    int role=lism_ble_saved_role(addr);return role>=0?role:lism_ble_role_candidate(addr);
}
static bool split_central_eir_found(const bt_addr_le_t *addr){
    int role=receiver_candidate_role(addr);
    if(!is_enabled || role<0 || !receiver_role_allowed(role) ||
       peripherals[role].state!=PERIPHERAL_SLOT_STATE_OPEN)return false;
    k_spinlock_key_t key=k_spin_lock(&scan_candidate_lock);
    if(!scan_candidate_pending){scan_candidate=*addr;scan_candidate_pending=true;}
    k_spin_unlock(&scan_candidate_lock,key);k_work_submit(&receiver_radio);return false;
}
static void receiver_radio_work(struct k_work *work){
    ARG_UNUSED(work);bool pending;bt_addr_le_t addr;
    k_spinlock_key_t key=k_spin_lock(&scan_candidate_lock);
    pending=scan_candidate_pending;addr=scan_candidate;scan_candidate_pending=false;
    k_spin_unlock(&scan_candidate_lock,key);
    if(!is_enabled){if(receiver_scan_stop())goto retry;return;}
    int64_t now=k_uptime_get();
    if(IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS) && now<LISM_JOYSTICK_WINDOW_MS)
        k_work_reschedule(&receiver_radio_recheck,K_MSEC(LISM_JOYSTICK_WINDOW_MS-now));
    /* A reserved slot counts as initiating even before bt_conn_le_create has
     * returned its conn pointer. Do not run explicit scan in parallel. */
    for(unsigned i=0;i<ARRAY_SIZE(peripherals);i++)
        if(peripherals[i].state==PERIPHERAL_SLOT_STATE_CONNECTING){if(receiver_scan_stop())goto retry;return;}
    if(scan_dirty && receiver_scan_stop())goto retry;
    if(pending){
        int role=receiver_candidate_role(&addr);
        if(role>=0 && receiver_role_allowed(role) && peripherals[role].state==PERIPHERAL_SLOT_STATE_OPEN && !(life_cleanup&BIT(role))){
            int slot=reserve_peripheral_slot(&addr);
            if(slot>=0){
                int rc=receiver_scan_stop();
                if(rc){release_peripheral_slot(slot);goto retry;}
                struct bt_le_conn_param *param=BT_LE_CONN_PARAM(CONFIG_ZMK_SPLIT_BLE_PREF_INT,
                    CONFIG_ZMK_SPLIT_BLE_PREF_INT,CONFIG_ZMK_SPLIT_BLE_PREF_LATENCY,CONFIG_ZMK_SPLIT_BLE_PREF_TIMEOUT);
                rc=bt_conn_le_create(&addr,BT_CONN_LE_CREATE_CONN,param,&peripherals[slot].conn);
                if(!rc)return; /* Existing callback resumes policy after success/failure. */
                if(rc==-ENOMEM)lism_ble_pool_diagnose();
                LOG_WRN("Split connect failed (%d), retrying",rc);release_peripheral_slot(slot);goto retry;
            }
        }
    }
    bool missing=false;
    for(unsigned i=0;i<ARRAY_SIZE(peripherals);i++)
        if(receiver_role_allowed(i) && peripherals[i].state==PERIPHERAL_SLOT_STATE_OPEN){missing=true;break;}
    if(!missing){if(receiver_scan_stop())goto retry;return;}
    if(is_scanning)return;
    int rc=bt_le_scan_start(BT_LE_SCAN_PASSIVE,split_central_device_found);
    if(rc){scan_dirty=true;LOG_WRN("Split scan start failed (%d), retrying",rc);goto retry;}
    is_scanning=true;return;
retry:k_work_reschedule(&receiver_radio_recheck,K_MSEC(200));
}
