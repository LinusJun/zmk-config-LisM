"""Generate checked overrides for the pinned ZMK tree; never edit upstream."""
from pathlib import Path
import argparse
from source_util import function


def replace(s, old, new):
    if s.count(old)!=1: raise ValueError(f'pinned standalone anchor moved ({s.count(old)}): {old[:100]}')
    return s.replace(old,new,1)


def generate(app,out,root):
    out.mkdir(parents=True,exist_ok=True)
    header=f'#include "{root}/src/ble_route/mode.h"\n'
    def source(name): return (app/'src'/name).read_text()
    def write(name,s): (out/name).write_text(s)
    s=header+source('ble.c')
    s=replace(s,'int zmk_ble_prof_select(uint8_t index) {',
        """int zmk_ble_prof_select(uint8_t index) {
    if(lism_ble_running() && lism_ble_direct() &&
       index!=zmk_ble_active_profile_index())return lism_ble_profile_select(index);""")
    s=replace(s,function(s,'update_advertising'),'''int update_advertising(void) {
    lism_ble_link_wake();return 0;
}''')
    s=replace(s,function(s,'zmk_ble_set_device_name'),'''int zmk_ble_set_device_name(char *name) {
    int rc=bt_set_name(name);if(!rc)lism_ble_link_wake();return rc;
}''')
    # Only HID host peripheral connections update host profile state. A dongle
    # connection and a central-role left connection never occupy a host profile.
    if s.count('if (info.role != BT_CONN_ROLE_PERIPHERAL) {')!=3: raise ValueError('pinned host callback guards moved')
    s=s.replace('if (info.role != BT_CONN_ROLE_PERIPHERAL) {',
                'if (!lism_ble_host_conn(conn)) {')
    s=replace(s,'    if (info.role == BT_CONN_ROLE_PERIPHERAL && !pairing_allowed_for_current_profile(conn)) {',
        '''    if(!lism_ble_pairing_allowed(conn))return BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
    if (lism_ble_host_conn(conn) && !pairing_allowed_for_current_profile(conn)) {''')
    start=s.index('int zmk_ble_put_peripheral_addr(const bt_addr_le_t *addr) {')
    end=s.index('\n}',start)+2
    s=s[:start]+'''int zmk_ble_put_peripheral_addr(const bt_addr_le_t *addr) {
    return lism_ble_left_addr(addr)?0:-EACCES;
}'''+s[end:]
    s+='\nvoid lism_ble_host_update(void) {lism_ble_link_wake();}\n#include "ble_route/right_status.inc"\n'
    write('ble.c',s)
    s=(app/'include/zmk/ble.h').read_text()
    s=replace(s,'#define ZMK_BLE_PROFILE_COUNT (CONFIG_BT_MAX_PAIRED - CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS)',
        '#define ZMK_BLE_PROFILE_COUNT 5')
    (out/'include/zmk').mkdir(parents=True,exist_ok=True)
    (out/'include/zmk/ble.h').write_text(s)
    s=source('split/peripheral.c')
    end=s.index('int zmk_split_peripheral_report_event(')
    s=s[:end].replace('const struct zmk_split_transport_peripheral *active_transport;','')
    write('command.c',s)
    s=header+source('hog.c')
    # Drop queued output while closing a route, and fence/purge before opening
    # another profile. No report can be dequeued for the new host by an old job.
    s=replace(s,'    struct bt_conn *conn = zmk_ble_active_profile_conn();',
        '    struct bt_conn *conn = lism_ble_running() && lism_ble_direct() ? zmk_ble_active_profile_conn() : NULL;') if s.count('    struct bt_conn *conn = zmk_ble_active_profile_conn();')==1 else s.replace(
        'struct bt_conn *conn = zmk_ble_active_profile_conn();',
        'struct bt_conn *conn = lism_ble_running() && lism_ble_direct() ? zmk_ble_active_profile_conn() : NULL;')
    s+='''\nvoid lism_ble_hog_purge(void) {
    k_msgq_purge(&zmk_hog_keyboard_msgq);
    k_msgq_purge(&zmk_hog_consumer_msgq);
#if IS_ENABLED(CONFIG_ZMK_POINTING)
    k_msgq_purge(&zmk_hog_mouse_msgq);
#endif
}\n'''
    write('hog.c',s)
    s=header+source('endpoints.c')
    for signature in ['int zmk_endpoint_send_report(uint16_t usage_page) {','int zmk_endpoint_send_mouse_report() {']:
        s=replace(s,signature,signature+'\n    if(!lism_ble_direct() || !lism_ble_running())return 0;')
    write('endpoints.c',s)
    s=source('activity.c')+'\nvoid lism_ble_note_activity(void) {note_activity();}\n'
    write('activity.c',s)
    s=source('pointing/input_listener.c')
    s+=r"""
#define LISM_RESET_LISTENER(n) \
    COND_CODE_1(DT_NODE_HAS_STATUS(DT_INST_PHANDLE(n,device),okay), \
        (memset(&data_##n.mouse,0,sizeof(data_##n.mouse)); \
         memset(data_##n.base_processor_data.remainders,0,data_##n.base_processor_data.remainders_len*sizeof(struct input_processor_remainder_data)); \
         for(unsigned i=0;i<config_##n.layer_overrides_len;i++) \
             memset(data_##n.layer_override_data[i].remainders,0,data_##n.layer_override_data[i].remainders_len*sizeof(struct input_processor_remainder_data));),())
void lism_ble_listener_reset(void) {
    DT_INST_FOREACH_STATUS_OKAY(LISM_RESET_LISTENER)
}
"""
    write('input_listener.c',s)

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('app',type=Path);p.add_argument('out',type=Path);p.add_argument('root',type=Path)
    a=p.parse_args();generate(a.app,a.out,a.root)
