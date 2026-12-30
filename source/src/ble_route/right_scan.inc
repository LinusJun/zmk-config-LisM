/* Right-only scanner. One system work item owns scan and connection-start
 * HCI calls. RX callbacks only queue candidates or request reconciliation. */
static struct k_spinlock right_candidate_lock;
static bt_addr_le_t right_candidate;
static bool right_candidate_pending,right_scan_dirty;
static void split_central_device_found(const bt_addr_le_t *,int8_t,uint8_t,struct net_buf_simple *);
static void right_radio_work(struct k_work *work);
K_WORK_DEFINE(right_radio,right_radio_work);
static void right_radio_timer(struct k_work *work){ARG_UNUSED(work);k_work_submit(&right_radio);}
K_WORK_DELAYABLE_DEFINE(right_radio_recheck,right_radio_timer);
static int right_scan_stop(void){
    if(!is_scanning && !right_scan_dirty)return 0;
    int rc=bt_le_scan_stop();
    /* The host drops its explicit-scan callback even on an HCI error. Keep
     * uncertainty separately and reconcile it before any new scan/create. */
    is_scanning=false;right_scan_dirty=rc!=0;return rc;
}
static int start_scanning(void){k_work_submit(&right_radio);return 0;}
static int stop_scanning(void){k_work_submit(&right_radio);return 0;}
static bool split_central_eir_found(const bt_addr_le_t *addr){
    if(!is_enabled || !lism_ble_control_enabled() || !lism_ble_left_addr(addr) ||
       peripherals[0].state!=PERIPHERAL_SLOT_STATE_OPEN)return false;
    k_spinlock_key_t key=k_spin_lock(&right_candidate_lock);
    if(!right_candidate_pending){right_candidate=*addr;right_candidate_pending=true;}
    k_spin_unlock(&right_candidate_lock,key);k_work_submit(&right_radio);return false;
}
static void right_radio_work(struct k_work *work){
    ARG_UNUSED(work);bool candidate;bt_addr_le_t addr;
    k_spinlock_key_t key=k_spin_lock(&right_candidate_lock);
    candidate=right_candidate_pending;addr=right_candidate;right_candidate_pending=false;
    k_spin_unlock(&right_candidate_lock,key);
    if(!is_enabled || !lism_ble_control_enabled()){
        bool unsettled=right_scan_stop()!=0;
        for(unsigned i=0;i<ARRAY_SIZE(peripherals);i++)if(peripherals[i].conn){
            struct bt_conn_info info;unsettled=true;
            if(!bt_conn_get_info(peripherals[i].conn,&info) &&
               info.state!=BT_CONN_STATE_DISCONNECTING && info.state!=BT_CONN_STATE_DISCONNECTED)
                bt_conn_disconnect(peripherals[i].conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        }
        /* Cancellation can race successful connection completion. The slot
         * remains owned until the normal terminal callback releases it. */
        if(unsettled)goto retry;
        return;
    }
    if(right_scan_dirty && right_scan_stop())goto retry;
    for(unsigned i=0;i<ARRAY_SIZE(peripherals);i++)
        if(peripherals[i].state==PERIPHERAL_SLOT_STATE_CONNECTING){if(right_scan_stop())goto retry;return;}
    if(candidate && lism_ble_left_addr(&addr) && peripherals[0].state==PERIPHERAL_SLOT_STATE_OPEN && !life_cleanup){
        int slot=reserve_peripheral_slot(&addr);
        if(slot>=0){
            int rc=right_scan_stop();
            if(rc){release_peripheral_slot(slot);goto retry;}
            /* Recheck after the stop call: the coordination window may have
             * expired while the controller was processing it. */
            if(!is_enabled || !lism_ble_control_enabled()){
                release_peripheral_slot(slot);k_work_submit(&right_radio);return;
            }
            struct bt_le_conn_param *param=BT_LE_CONN_PARAM(CONFIG_ZMK_SPLIT_BLE_PREF_INT,
                CONFIG_ZMK_SPLIT_BLE_PREF_INT,CONFIG_ZMK_SPLIT_BLE_PREF_LATENCY,CONFIG_ZMK_SPLIT_BLE_PREF_TIMEOUT);
            rc=bt_conn_le_create(&addr,BT_CONN_LE_CREATE_CONN,param,&peripherals[slot].conn);
            if(!rc){
                if(!is_enabled || !lism_ble_control_enabled())k_work_submit(&right_radio);
                return;
            }
            release_peripheral_slot(slot);goto retry;
        }
    }
    if(peripherals[0].state!=PERIPHERAL_SLOT_STATE_OPEN || life_cleanup){if(right_scan_stop())goto retry;return;}
    if(is_scanning)return;
    int rc=bt_le_scan_start(BT_LE_SCAN_PASSIVE,split_central_device_found);
    if(rc){right_scan_dirty=true;goto retry;}
    is_scanning=true;
    if(!is_enabled || !lism_ble_control_enabled())k_work_submit(&right_radio);
    return;
retry:k_work_reschedule(&right_radio_recheck,K_MSEC(200));
}
