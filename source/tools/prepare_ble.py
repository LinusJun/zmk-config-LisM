"""Generate transport-scoped copies of pinned ZMK. No SDK mutation."""
from pathlib import Path
import argparse
from source_util import replace, function

def peripheral(app,out,root):
    header=f'#include "{root}/src/ble_route/mode.h"\n#include <zephyr/bluetooth/hci.h>\n'
    s=header+(app/'src/split/bluetooth/service.c').read_text()
    s=replace(s,'static uint8_t position_state[POS_STATE_LEN];',
        'static uint8_t position_state[POS_STATE_LEN];\nstatic K_MUTEX_DEFINE(position_lock);\nint send_position_state(void);')
    s=replace(s,'    LOG_DBG("value %d", value);\n}\n\n#if IS_ENABLED(CONFIG_ZMK_SPLIT_PERIPHERAL_HID_INDICATORS)',
        '    if(value==BT_GATT_CCC_NOTIFY)send_position_state();\n}\n\n#if IS_ENABLED(CONFIG_ZMK_SPLIT_PERIPHERAL_HID_INDICATORS)')
    s=replace(s,'K_MSGQ_DEFINE(position_state_msgq, sizeof(char[POS_STATE_LEN]),',
        'struct queued_positions {uint32_t generation;uint8_t state[POS_STATE_LEN];};\nK_MSGQ_DEFINE(position_state_msgq, sizeof(struct queued_positions),')
    old=function(s,'send_position_state_callback')
    s=replace(s,old,'''void send_position_state_callback(struct k_work *work) {
    struct queued_positions item;
    while(k_msgq_get(&position_state_msgq,&item,K_NO_WAIT)==0) {
        if(item.generation!=lism_ble_generation())continue;
        struct bt_conn *conn=lism_ble_data_connection();if(!conn)continue;
        if(!bt_gatt_is_subscribed(conn,&split_svc.attrs[1],BT_GATT_CCC_NOTIFY)){bt_conn_unref(conn);continue;}
        int rc=bt_gatt_notify(conn,&split_svc.attrs[1],item.state,sizeof(item.state));
        if(rc && rc!=-ENOTCONN){bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);}
        bt_conn_unref(conn);
    }
}''')
    s=replace(s,function(s,'send_position_state'),'''int send_position_state(void) {
    if(!lism_ble_running())return 0;
    struct bt_conn *conn=lism_ble_data_connection();if(!conn)return 0;
    struct queued_positions item={.generation=lism_ble_generation()};
    k_mutex_lock(&position_lock,K_FOREVER);memcpy(item.state,position_state,sizeof(item.state));
    int rc=k_msgq_put(&position_state_msgq,&item,K_NO_WAIT);k_mutex_unlock(&position_lock);
    if(rc)bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    else k_work_submit_to_queue(&service_work_q,&service_position_notify_work);
    bt_conn_unref(conn);return rc;
}''')
    for pressed in [True,False]:
        name='zmk_split_bt_position_'+('pressed' if pressed else 'released')
        s=replace(s,function(s,name),f'''static int {name}(uint8_t position) {{
    if(position>=POS_STATE_LEN*8)return -EINVAL;
    k_mutex_lock(&position_lock,K_FOREVER);WRITE_BIT(position_state[position/8],position%8,{'true' if pressed else 'false'});
    int rc=send_position_state();k_mutex_unlock(&position_lock);return rc;
}}''')
    # No notification is broadcast to all bonded receivers/companion/hosts.
    s=replace(s,'            return bt_gatt_notify(NULL, &split_svc.attrs[i], &payload, sizeof(payload));',
        '''            struct bt_conn *conn=lism_ble_data_connection();if(!conn)return 0;
            int rc=bt_gatt_notify(conn,&split_svc.attrs[i],&payload,sizeof(payload));
            bt_conn_unref(conn);return rc;''')
    s=replace(s,'        int err = bt_gatt_notify(NULL, &split_svc.attrs[8], &last_sensor_event,\n                                 sizeof(last_sensor_event));',
        '''        struct bt_conn *conn=lism_ble_data_connection();if(!conn)continue;
        int err=bt_gatt_notify(conn,&split_svc.attrs[8],&last_sensor_event,sizeof(last_sensor_event));
        bt_conn_unref(conn);''')
    for name in ['split_svc_pos_state','split_svc_update_indicators','split_svc_select_phys_layout','split_svc_run_behavior']:
        old=function(s,name)
        s=replace(s,old,old.replace('{','{\n    if(!lism_ble_split_conn(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);',1))
    # The legacy fragment offset was applied to a struct pointer, not bytes.
    s=replace(s,'    memcpy(payload + offset, buf, len);','    memcpy((uint8_t *)payload + offset, buf, len);')
    s+='''\nvoid lism_ble_service_purge(void) {
    k_msgq_purge(&position_state_msgq);
#if ZMK_KEYMAP_HAS_SENSORS
    k_msgq_purge(&sensor_state_msgq);
#endif
}\n'''
    (out/'service.c').write_text(s)
    s=(app/'src/event_manager.c').read_text()
    s=replace(s,'#include <zmk/event_manager.h>','#include <zmk/event_manager.h>\n'+header)
    s=replace(s,'int zmk_event_manager_raise(zmk_event_t *event) { return zmk_event_manager_handle_from(event, 0); }',
        '''void lism_ble_replay(const struct zmk_position_state_changed *data) {
    struct zmk_position_state_changed_event ev={.header={.event=&zmk_event_zmk_position_state_changed},.data=*data};
    zmk_event_manager_handle_from(&ev.header,0);
}
int zmk_event_manager_raise(zmk_event_t *event) {
    if(lism_ble_event(event))return 0;
    return zmk_event_manager_handle_from(event,0);
}''')
    (out/'event_manager.c').write_text(s)

def central(app,out,root,right):
    header=f'#include "{root}/src/ble_route/mode.h"\n#include <zephyr/bluetooth/hci.h>\n'
    s=header+(app/'src/split/bluetooth/central.c').read_text()
    # A dual-role right exports both local BAS and a proxy BAS for its left.
    # The frozen GATT linker orders bas before bas_aux. Choose the local handle
    # once per connection, before touching in-flight read/subscription params.
    s=replace(s,'    struct bt_gatt_read_params batt_lvl_read_params;',
        '    struct bt_gatt_read_params batt_lvl_read_params;\n    uint16_t local_battery_handle;')
    s=replace(s,'    slot->subscribe_params.value_handle = 0;',
        '''    slot->subscribe_params.value_handle = 0;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    slot->local_battery_handle=0;
#endif''')
    old=function(s,'split_central_chrc_discovery_func')
    old=replace(old,'    LOG_DBG("[ATTRIBUTE] handle %u", attr->handle);',
        '''    uint8_t response_type=params->type;
    const struct bt_uuid *response_uuid=params->uuid;
    LOG_DBG("[ATTRIBUTE] handle %u", attr->handle);''')
    old=replace(old,'            LOG_DBG("Found battery level characteristics");',
        '''            if(slot->local_battery_handle)break;
            slot->local_battery_handle=bt_gatt_attr_value_handle(attr);
            LOG_INF("BLE local battery: slot=%d handle=%u",peripheral_slot_index_for_conn(conn),slot->local_battery_handle);
            LOG_DBG("Found battery level characteristics");''')
    old=replace(old,'                input_slot->reg = cpf->description;',
        '''                if(cpf->format!=0x1b || cpf->unit!=0x2700 || cpf->name_space!=1 || cpf->description>UINT8_MAX) {
                    LOG_ERR("Invalid split input CPF; disconnecting to retry");
                    bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);return BT_GATT_ITER_STOP;
                }
                input_slot->reg = cpf->description;
                LOG_INF("BLE input: slot=%d reg=%u value=%u ccc=%u",peripheral_slot_index_for_conn(conn),input_slot->reg,input_slot->sub.value_handle,input_slot->sub.ccc_handle);''')
    old=replace(old,'    bool subscribed = slot->run_behavior_handle && slot->subscribe_params.value_handle &&',
        '''    /* Never reinterpret remaining entries of the old ATT response with
     * the next stage's UUID. Zephyr still decodes that PDU using the old UUID. */
    if(params->type!=response_type || params->uuid!=response_uuid) {
        int rc=bt_gatt_discover(conn,params);
        if(rc){LOG_WRN("Split discovery restart failed (%d); reconnecting",rc);bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);}
        return BT_GATT_ITER_STOP;
    }
    bool subscribed = slot->run_behavior_handle && slot->subscribe_params.value_handle &&''')
    s=replace(s,function(s,'split_central_chrc_discovery_func'),old)
    s=replace(s,'struct peripheral_event_wrapper {','struct peripheral_event_wrapper {\n    uint32_t generation;')
    lifecycle=r'''
static struct k_spinlock life_lock;
static uint32_t life_generation[ZMK_SPLIT_BLE_PERIPHERAL_COUNT];
static uint8_t life_cleanup,life_faulted;
static uint8_t life_applied[ZMK_SPLIT_BLE_PERIPHERAL_COUNT][16];
extern void lism_ble_release_begin(uint8_t source);
extern void lism_ble_release_end(void);
static int life_enqueue(struct peripheral_event_wrapper *event) {
    unsigned source=event->source;
    if(source>=ARRAY_SIZE(peripherals))return -EINVAL;
    k_spinlock_key_t key=k_spin_lock(&life_lock);
    if((life_cleanup|life_faulted)&BIT(source)){k_spin_unlock(&life_lock,key);return -ESHUTDOWN;}
    event->generation=life_generation[source];
    int rc=k_msgq_put(&peripheral_event_msgq,event,K_NO_WAIT);
    if(rc){life_generation[source]++;life_cleanup|=BIT(source);life_faulted|=BIT(source);}
    k_spin_unlock(&life_lock,key);
    if(rc && peripherals[source].conn)bt_conn_disconnect(peripherals[source].conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    k_work_submit(&peripheral_event_work);return rc;
}
'''
    s=replace(s,'int peripheral_slot_index_for_conn(struct bt_conn *conn) {',lifecycle+'\nint peripheral_slot_index_for_conn(struct bt_conn *conn) {')
    a=s.index('    // Raise events releasing any active positions from this peripheral')
    b=s.index('    for (int i = 0; i < POSITION_STATE_DATA_LEN; i++) {\n        slot->position_state[i] = 0U;',a)
    s=s[:a]+'''    k_spinlock_key_t key=k_spin_lock(&life_lock);
    life_generation[index]++;life_cleanup|=BIT(index);life_faulted&=~BIT(index);k_spin_unlock(&life_lock,key);
    k_work_submit(&peripheral_event_work);
'''+s[b:]
    s=replace(s,'    if (i >= 0) {\n        if (peripherals[i].state == PERIPHERAL_SLOT_STATE_OPEN) {',
        '    if (i >= 0 && !(life_cleanup & BIT(i))) {\n        if (peripherals[i].state == PERIPHERAL_SLOT_STATE_OPEN) {')
    s=s.replace('k_msgq_put(&peripheral_event_msgq, &ev, K_NO_WAIT);','life_enqueue(&ev);')
    s=s.replace('k_msgq_put(&peripheral_event_msgq, &event_wrapper, K_NO_WAIT);','life_enqueue(&event_wrapper);')
    s=replace(s,'    LOG_DBG("[NOTIFICATION] data %p length %u", data, length);',
        '    if(length!=16 || bt_conn_get_security(conn)<BT_SECURITY_L2)return BT_GATT_ITER_CONTINUE;\n    LOG_DBG("[NOTIFICATION] data %p length %u", data, length);')
    s=replace(s,'static void split_central_disconnected(struct bt_conn *conn, uint8_t reason) {',
        'static void split_central_disconnected(struct bt_conn *conn, uint8_t reason) {\n    if(peripheral_slot_index_for_conn(conn)<0)return;')
    s=replace(s,'        LOG_DBG("Trigger key position state change of type %d", ev.event.type);',
        '''        if(ev.source>=ARRAY_SIZE(peripherals) || ev.generation!=life_generation[ev.source] || (life_cleanup&BIT(ev.source)))continue;
''' + ('        if(!lism_ble_direct() || !lism_ble_running())continue;\n' if right else '')+'''
        if(ev.event.type==ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_KEY_POSITION_EVENT) {
            unsigned p=ev.event.data.key_position_event.position;if(p>=128)continue;
            WRITE_BIT(life_applied[ev.source][p/8],p%8,ev.event.data.key_position_event.pressed);
        }
        LOG_DBG("Trigger key position state change of type %d", ev.event.type);''')
    s=replace(s,'void peripheral_event_work_callback(struct k_work *work) {',
        '''void peripheral_event_work_callback(struct k_work *work) {
    for(unsigned source=0;source<ARRAY_SIZE(peripherals);source++)if(life_cleanup&BIT(source)) {
        lism_ble_release_begin(source);
        for(unsigned p=0;p<128;p++)if(life_applied[source][p/8]&BIT(p%8))
            raise_zmk_position_state_changed((struct zmk_position_state_changed){.source=source,.position=p,.state=false,.timestamp=k_uptime_get()});
        memset(life_applied[source],0,16);lism_ble_release_end();
        k_spinlock_key_t key=k_spin_lock(&life_lock);life_cleanup&=~BIT(source);k_spin_unlock(&life_lock,key);
    }
    start_scanning();''')
    # Queue commands belong to one source generation, never its replacement.
    s=replace(s,'struct central_cmd_wrapper {','struct central_cmd_wrapper {\n    uint32_t generation;')
    s=replace(s,'        if (peripherals[payload_wrapper.source].state != PERIPHERAL_SLOT_STATE_CONNECTED) {',
        '        if(payload_wrapper.source>=ARRAY_SIZE(peripherals) || payload_wrapper.generation!=life_generation[payload_wrapper.source])continue;\n        if (peripherals[payload_wrapper.source].state != PERIPHERAL_SLOT_STATE_CONNECTED) {')
    s=replace(s,'    int err = k_msgq_put(&zmk_split_central_split_run_msgq, &payload_wrapper, K_MSEC(100));',
        '    payload_wrapper.generation=life_generation[payload_wrapper.source];\n    int err = k_msgq_put(&zmk_split_central_split_run_msgq, &payload_wrapper, K_NO_WAIT);')
    # is_scanning must only describe a successfully started controller scan.
    s=replace(s,'        LOG_ERR("Scanning failed to start (err %d)", err);','        is_scanning=false;\n        LOG_ERR("Scanning failed to start (err %d)", err);')
    old=function(s,'split_central_bt_set_enabled')
    s=replace(s,old,replace(old,'        if (peripherals[i].state != PERIPHERAL_SLOT_STATE_CONNECTED) {',
        '        if (!peripherals[i].conn) {'))
    if not right:
        s=replace(s,'    slot->state = PERIPHERAL_SLOT_STATE_OPEN;','    slot->state = PERIPHERAL_SLOT_STATE_OPEN;\n    lism_ble_role_release(index);')
    if right:
        s=replace(s,'if (bt_uuid_cmp(&uuid.uuid, BT_UUID_DECLARE_128(ZMK_SPLIT_BT_SERVICE_UUID)) != 0) {',
            'if (bt_uuid_cmp(&uuid.uuid, BT_UUID_DECLARE_128(LISM_COMPANION_UUID)) != 0) {')
        s=replace(s,'int reserve_peripheral_slot(const bt_addr_le_t *addr) {','int reserve_peripheral_slot(const bt_addr_le_t *addr) {\n    if(!is_enabled || !lism_ble_control_enabled())return -EACCES;')
        s=replace(s,function(s,'stop_scanning'),'#include "ble_route/right_scan.inc"')
        s=replace(s,function(s,'start_scanning'),'')
        s=replace(s,function(s,'split_central_eir_found'),'')
        s=replace(s,function(s,'split_central_bt_set_enabled'),'''static int split_central_bt_set_enabled(bool enabled) {
    is_enabled=enabled;
    k_work_submit(&right_radio);
    return 0;
}''')
        old=function(s,'split_central_connected')
        s=replace(s,old,replace(old,'    confirm_peripheral_slot_conn(conn);',
            '''    if(peripheral_slot_index_for_conn(conn)<0)return;
    /* A create already in flight can complete after its window closes.
     * Reconcile it through the radio owner; never start GATT discovery. */
    if(!is_enabled || !lism_ble_control_enabled()){start_scanning();return;}
    confirm_peripheral_slot_conn(conn);'''))
        s=replace(s,'    LOG_DBG("[INPUT EVENT] data %p length %u", data, length);',
            '    return BT_GATT_ITER_STOP; /* left is digital; reject remote pointer injection */\n    LOG_DBG("[INPUT EVENT] data %p length %u", data, length);')
        s+='''\nvoid lism_ble_central_enable(bool enabled){split_central_bt_set_enabled(enabled);}
bool lism_ble_central_drained(void){return !peripherals[0].conn && !life_cleanup && !k_msgq_num_used_get(&peripheral_event_msgq) && !is_scanning && !right_scan_dirty && !right_candidate_pending;}
bool lism_ble_central_connecting(void){return peripherals[0].state==PERIPHERAL_SLOT_STATE_CONNECTING;}\n'''
    else:
        s='extern void lism_ble_pool_diagnose(void);\n#include <zephyr/sys/atomic.h>\n'+s
        s=replace(s,'        LOG_ERR("Create conn failed (err %d) (create conn? 0x%04x)", err, BT_HCI_OP_LE_CREATE_CONN);',
            '        if(err==-ENOMEM)lism_ble_pool_diagnose();\n        LOG_ERR("Create conn failed (err %d) (create conn? 0x%04x)", err, BT_HCI_OP_LE_CREATE_CONN);')
        # A reservation must be unwound even if stopping the scan fails.
        old=function(s,'split_central_eir_found')
        s=replace(s,old,replace(old,'    int err = stop_scanning();\n    if (err < 0) {\n        return false;\n    }',
            '    int err = stop_scanning();\n    if (err < 0) {\n        release_peripheral_slot(slot_idx);\n        return false;\n    }'))
        # In our module the central init is linked before the HID BLE init at
        # the same priority. settings_register() does NOT initialize settings;
        # the later bt_enable() would otherwise reset its dynamic handler list.
        s=replace(s,'static int zmk_split_bt_central_init(void) {',
            '''static int zmk_split_bt_central_init(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int settings_rc=settings_subsys_init();
    if(settings_rc){LOG_ERR("BLE central settings init failed (%d)",settings_rc);return settings_rc;}
    LOG_INF("LisM BLE ConnectFix 20261117: settings ready before central registration");
#endif''')
        s=replace(s,'    settings_register(&ble_central_settings_handler);\n    return 0;',
            '''    int register_rc=settings_register(&ble_central_settings_handler);
    if(register_rc)LOG_ERR("BLE central settings registration failed (%d)",register_rc);
    return register_rc;''')
        s=replace(s,'    settings_loaded = true;',
            '    settings_loaded = true;\n    LOG_INF("BLE central settings committed: slots=%d callback=%d", CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS, transport_status_cb!=NULL);')
        s=replace(s,'    LOG_DBG("Scanning successfully started");',
            '    LOG_INF("BLE scanning started: slots=%d", CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS);')
        s=replace(s,'    switch (data->type) {\n    case BT_DATA_UUID128_SOME:',
            '''    switch (data->type) {
    case BT_DATA_SVC_DATA128: {
        const struct bt_uuid_128 role_uuid=BT_UUID_INIT_128(LISM_SPLIT_ROLE_UUID);
        if(data->data_len==18 && !memcmp(data->data,role_uuid.val,16) && data->data[16]==1 && data->data[17]<4) {
            lism_ble_role_hint(addr,data->data[17]);return split_central_eir_found(addr);
        }
        return true;
    }
    case BT_DATA_UUID128_SOME:''')
        # Single owner of receiver scan/connect HCI, with a boot-only joystick
        # admission window. Status broadcasts are parsed for UI only.
        s=replace(s,function(s,'stop_scanning'),'#include "ble_route/receiver_scan.inc"')
        s=replace(s,function(s,'start_scanning'),'')
        s=replace(s,function(s,'split_central_eir_found'),'')
        old=function(s,'split_central_device_found')
        s=replace(s,old,replace(old,'    /* We\'re only interested in connectable events */',
            '''    extern bool lism_ble_status_parse(struct bt_data *,void *);
    struct net_buf_simple status_ad=*ad;
    bt_data_parse(&status_ad,lism_ble_status_parse,(void *)addr);
    /* Status does not participate in split discovery or connection admission. */'''))
        old=function(s,'split_central_connected')
        s=replace(s,old,replace(old,'    confirm_peripheral_slot_conn(conn);',
            '''    int role=peripheral_slot_index_for_conn(conn);
    if(role<0)return;
    confirm_peripheral_slot_conn(conn);'''))
        old=function(s,'split_central_security_changed')
        s=replace(s,old,replace(old,'    struct peripheral_slot *slot = peripheral_slot_for_conn(conn);',
            '''    int role=peripheral_slot_index_for_conn(conn);
    if(role>=2 && !err && level>=BT_SECURITY_L2)atomic_or(&joystick_connected_this_boot,BIT(role));
    struct peripheral_slot *slot = peripheral_slot_for_conn(conn);'''))
        old=function(s,'peripheral_event_work_callback')
        old=replace(old,'    for(unsigned source=0;', '    bool cleaned=life_cleanup!=0;\n    for(unsigned source=0;')
        old=replace(old,'    start_scanning();','    if(cleaned)start_scanning();')
        s=replace(s,function(s,'peripheral_event_work_callback'),old)
    (out/'central.c').write_text(s)
    if not right:
        s=header+(app/'src/ble.c').read_text()
        s=replace(s,function(s,'update_advertising'),'#include "ble_route/host_policy.inc"')
        old=function(s,'zmk_ble_prof_select')
        old=replace(old,'    LOG_DBG("profile %d", index);',
            '    k_mutex_lock(&host_route_lock,K_FOREVER);\n    LOG_DBG("profile %d", index);')
        old=replace(old,'    if (active_profile == index) {\n        return 0;',
            '    if (active_profile == index) {\n        k_mutex_unlock(&host_route_lock);\n        return 0;')
        old=replace(old,'    active_profile = index;',
            '''    /* Stop the old invitation before advertising for another profile. */
    if(advertising_status!=ZMK_ADV_NONE) {
        int rc=bt_le_adv_stop();
        if(rc){k_mutex_unlock(&host_route_lock);return rc;}
        advertising_status=ZMK_ADV_NONE;
    }
    atomic_set(&host_profile_changing,1);
    active_profile = index;''')
        old=replace(old,'    update_advertising();\n\n    raise_profile_changed_event();',
            '''    /* Endpoint listeners enqueue release snapshots for the old host first. */
    raise_profile_changed_event();
    atomic_clear(&host_profile_changing);
    k_mutex_unlock(&host_route_lock);
    update_advertising();''')
        s=replace(s,function(s,'zmk_ble_prof_select'),old)
        old=function(s,'connected')
        s=replace(s,old,replace(old,'    LOG_DBG("Connected %s", addr);',
            '    if(!lism_host_connected(conn))return;\n    LOG_DBG("Connected %s", addr);'))
        old=function(s,'disconnected')
        s=replace(s,old,replace(old,'    // We need to do this in a work callback, otherwise the advertising update will still see the',
            '    lism_host_disconnected(conn);\n    // We need to do this in a work callback, otherwise the advertising update will still see the'))
        s=replace(s,'    .connected = connected,','    .connected = connected,\n    .recycled = lism_host_recycled,')
        old=function(s,'auth_pairing_accept')
        s=replace(s,old,replace(old,'info.role == BT_CONN_ROLE_PERIPHERAL && !pairing_allowed_for_current_profile(conn)',
            'info.role == BT_CONN_ROLE_PERIPHERAL && (!lism_host_allowed(conn) || !pairing_allowed_for_current_profile(conn))'))
        s=replace(s,function(s,'auth_pairing_complete'),r'''static void auth_pairing_complete(struct bt_conn *conn, bool bonded) {
    ARG_UNUSED(bonded);
    /* Split bonding may fill the controller resolving list while a host
     * advertisement is active. Reevaluate the radio filter for either role. */
    update_advertising();
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_PERIPHERAL)return;
    unsigned index=bt_conn_index(conn);
    if(index>=ARRAY_SIZE(host_admissions) || !host_admissions[index].valid)return;
    unsigned profile=host_admissions[index].profile;
    const bt_addr_le_t *dst=bt_conn_get_dst(conn);
    if(profile>=ZMK_BLE_PROFILE_COUNT ||
       (bt_addr_le_cmp(&profiles[profile].peer,BT_ADDR_LE_ANY) && bt_addr_le_cmp(&profiles[profile].peer,dst))) {
        LOG_WRN("Ignoring delayed pairing for occupied profile; bond retained");
        bt_conn_disconnect(conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);return;
    }
    set_profile_address(profile,dst);
    update_advertising();
}''')
        old=function(s,'zmk_ble_complete_startup')
        s=replace(s,old,replace(old,'    zmk_ble_ready(0);',
            '    host_policy_ready=true;\n    zmk_ble_ready(0);'))
        s=replace(s,function(s,'zmk_ble_put_peripheral_addr'),r'''
static bt_addr_le_t pending_addrs[CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS];
int lism_ble_saved_role(const bt_addr_le_t *addr) {
    for(unsigned i=0;i<ARRAY_SIZE(peripheral_addrs);i++)if(!bt_addr_le_cmp(addr,&peripheral_addrs[i]))return i;
    for(unsigned i=0;i<ARRAY_SIZE(pending_addrs);i++)if(!bt_addr_le_cmp(addr,&pending_addrs[i]))return i;
    return -ENOENT;
}
int lism_ble_saved_address(unsigned role,bt_addr_le_t *addr) {
    if(role>=ARRAY_SIZE(peripheral_addrs) || !bt_addr_le_cmp(&peripheral_addrs[role],BT_ADDR_LE_ANY))return -ENOENT;
    *addr=peripheral_addrs[role];return 0;
}
void lism_ble_role_release(unsigned role){if(role<ARRAY_SIZE(pending_addrs))pending_addrs[role]=*BT_ADDR_LE_ANY;}
int lism_ble_role_commit(const bt_addr_le_t *addr){
    int slot=lism_ble_saved_role(addr);if(slot<0)return slot;
    if(!bt_addr_le_cmp(&peripheral_addrs[slot],addr))return 0;
    if(bt_addr_le_cmp(&peripheral_addrs[slot],BT_ADDR_LE_ANY))return -EACCES;
    char key[40];snprintf(key,sizeof(key),"ble/peripheral_addresses/%d",slot);
    int rc=settings_save_one(key,addr,sizeof(*addr));if(rc)return rc;
    peripheral_addrs[slot]=*addr;pending_addrs[slot]=*BT_ADDR_LE_ANY;return 0;
}
int zmk_ble_put_peripheral_addr(const bt_addr_le_t *addr) {
    int slot=lism_ble_saved_role(addr);if(slot>=0)return slot;
    slot=lism_ble_role_candidate(addr);
    if(slot<0 || slot>=ARRAY_SIZE(peripheral_addrs) || bt_addr_le_cmp(&peripheral_addrs[slot],BT_ADDR_LE_ANY) ||
       bt_addr_le_cmp(&pending_addrs[slot],BT_ADDR_LE_ANY))return -EACCES;
    pending_addrs[slot]=*addr;return slot;
}''')
        (out/'ble.c').write_text(s)

def generate(app,out,root,role):
    out.mkdir(parents=True,exist_ok=True)
    if role=='right':
        from prepare_right import generate as right_overrides
        right_overrides(app,out,root)
    if role!='dongle':peripheral(app,out,root)
    if role in ('right','dongle'):central(app,out,root,role=='right')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('app',type=Path);p.add_argument('out',type=Path);p.add_argument('root',type=Path);p.add_argument('role')
    a=p.parse_args();generate(a.app,a.out,a.root,a.role)
