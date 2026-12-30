"""Patch only fresh CMake-generated sources and private copies of pinned drivers."""
from pathlib import Path
import sys
def replace(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b)
def drivers(ws,root):
    path=ws/'zmk-driver-paw3222/src/paw3222.c'
    path.write_text(path.read_text()+'\n'+(root/'src/studio/paw.inc').read_text())
    path=ws/'zmk-rgbled-widget/src/widget.c'
    s=path.read_text()
    i=s.index('static const struct device *led_dev')
    j=s.index(';',s.index('static const uint8_t rgb_idx',i))+1
    s=s[:i]+'extern void lism_rgb_leds(uint8_t mask);'+s[j:]
    i=s.index('{',s.index('static void set_rgb_leds('))+1
    j=s.index('    if (duration_ms > 0)',i)
    path.write_text(s[:i]+'\n    lism_rgb_leds(color);\n'+s[j:])
def generate(app,out):
    c=out/'central.c'
    if c.exists():
        s='#include <studio/plus.h>\n#include <ota/ota.h>\n'+c.read_text()
        s=replace(s,'uint16_t run_behavior_handle;', 'uint16_t run_behavior_handle, lism_prefs, lism_ota;')
        s=replace(s,'slot->run_behavior_handle = 0;', 'slot->run_behavior_handle = 0;\n    slot->lism_ota=slot->lism_prefs=0;lism_peer_changed(slot-peripherals);')
        at='slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);'
        s=replace(s,at,at+'''
        } else if (!bt_uuid_cmp(chrc_uuid,LISM_OTA_UUID)) {
            slot->discover_params.uuid=NULL;
            slot->discover_params.start_handle=attr->handle+2;
            slot->lism_ota=bt_gatt_attr_value_handle(attr);
        } else if (!bt_uuid_cmp(chrc_uuid,LISM_PREFS_UUID)) {
            slot->discover_params.uuid=NULL;
            slot->discover_params.start_handle=attr->handle+2;
            slot->lism_prefs=bt_gatt_attr_value_handle(attr);
            lism_peer_changed(slot-peripherals);''')
        c.write_text(s+'''
struct bt_conn *lism_ota_conn(unsigned i,uint16_t *handle){
    if(i>=ARRAY_SIZE(peripherals))return NULL;
    unsigned k=irq_lock();
    struct peripheral_slot *p=&peripherals[i];
    *handle=p->lism_ota;
    struct bt_conn *result=p->conn && *handle?bt_conn_ref(p->conn):NULL;
    irq_unlock(k);return result;
}
struct bt_conn *lism_peer_conn(unsigned i,uint16_t *handle){
    if(i>=ARRAY_SIZE(peripherals))return NULL;
    unsigned k=irq_lock();
    struct peripheral_slot *p=&peripherals[i];
    *handle=p->lism_prefs;
    struct bt_conn *result=p->conn && *handle?bt_conn_ref(p->conn):NULL;
    irq_unlock(k);return result;
}
''')
    ble=out/'ble.c'
    if ble.exists():
        s='#include <studio/plus.h>\n'+ble.read_text()
        function='int zmk_ble_prof_select(uint8_t index) {'
        if 'return lism_ble_profile_select(index)' in s:
            s=replace(s,function,function+'\n    if(index<5 && !lism_ble_running())lism_profile_manual(index);')
        else:
            s=replace(s,function,function+'\n    if(index<5)lism_profile_manual(index);')
        ble.write_text(s)
    c=out/'service.c'
    if c.exists():
        s=c.read_text()
        at='BT_GATT_SERVICE_DEFINE('
        s=replace(s,at,'''#include <studio/plus.h>
#include <ota/ota.h>
extern ssize_t lism_pref_read(struct bt_conn *,const struct bt_gatt_attr *,void *,uint16_t,uint16_t);
extern ssize_t lism_pref_write(struct bt_conn *,const struct bt_gatt_attr *,const void *,uint16_t,uint16_t,uint8_t);
'''+at)
        at='BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(ZMK_SPLIT_BT_SELECT_PHYS_LAYOUT_UUID),'
        s=replace(s,at,'''
#if defined(CONFIG_SHIELD_LISM_R) || defined(CONFIG_SHIELD_LISM_L)
    BT_GATT_CHARACTERISTIC(LISM_PREFS_UUID,BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_READ,
          BT_GATT_PERM_WRITE_ENCRYPT | BT_GATT_PERM_READ_ENCRYPT,lism_pref_read,lism_pref_write,NULL),
#endif
    BT_GATT_CHARACTERISTIC(LISM_OTA_UUID,BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_READ,
          BT_GATT_PERM_WRITE_ENCRYPT | BT_GATT_PERM_READ_ENCRYPT,lism_ota_read,lism_ota_write,NULL),
    '''+at)
        c.write_text(s)
    c=out/'activity.c'
    s=c.read_text() if c.exists() else (app/'src/activity.c').read_text()
    s=replace(s,'#define MAX_IDLE_MS CONFIG_ZMK_IDLE_TIMEOUT','extern int32_t lism_idle_ms(void);\n#define MAX_IDLE_MS lism_idle_ms()')
    s=replace(s,'#define MAX_SLEEP_MS CONFIG_ZMK_IDLE_SLEEP_TIMEOUT','extern int32_t lism_sleep_ms(void);\n#define MAX_SLEEP_MS lism_sleep_ms()')
    c.write_text(s)
if __name__=='__main__':
    generate(*map(Path,sys.argv[1:]))
