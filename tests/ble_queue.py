"""Replay the real host queue. Fake controller timing, mutex and notification
callbacks only. This is a deterministic state machine test, not RF data."""
import subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
hdr=Path('/deps/zmk/app/include/zmk/hid.h').read_text()
start=hdr.index('#if IS_ENABLED(CONFIG_ZMK_USB_BOOT)',hdr.index('HID_END_COLLECTION,\n#endif // IS_ENABLED(CONFIG_ZMK_POINTING)\n};'))
end=hdr.index('#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)',hdr.index('struct zmk_hid_mouse_report {'))
preamble=Path(__file__).with_name('usb_snapshots.py').read_text().split('pre=r"""')[1].split('enum usb_dc_status_code')[0]
stub=r"""
#define ARG_UNUSED(x) (void)(x)
#define K_FOREVER (-1)
#define K_NO_WAIT 0
#define K_MSEC(x) (x)
#define K_WORK_DELAYABLE_DEFINE(n,fn) static int n
#define K_MUTEX_DEFINE(n) int n
#define BT_SECURITY_L2 2
#define BT_HCI_ERR_REMOTE_USER_TERM_CONN 19
#define BT_CONN_STATE_CONNECTED 1
#define ZMK_BLE_PROFILE_COUNT 5
#define BT_CONN_CB_DEFINE(n) static struct {void(*disconnected)(struct bt_conn *,uint8_t);} n
static struct k_work{int placeholder;} dummy;
static void k_mutex_lock(int *lock,int n){assert(!*lock && n==K_FOREVER);*lock=1;}
static void k_mutex_unlock(int *lock){assert(*lock);*lock=0;}
static int64_t now;
static int64_t k_uptime_get(void){return now;}
static void k_work_reschedule(int *w,int ms){assert(!ms);}
static void k_work_schedule(int *w,int ms){assert(ms>=0);}
static struct zmk_hid_keyboard_report kb;
static struct zmk_hid_keyboard_report *zmk_hid_get_keyboard_report(void){return &kb;}
void lism_game_overlay(uint8_t *keys,size_t n){assert(n);}
typedef unsigned bt_addr_le_t;
static bt_addr_le_t addr[]={0,1,2,3,4,5};
#define BT_ADDR_LE_ANY addr
struct bt_conn{int refs,disconnects;};
static struct bt_conn peers[5];
struct bt_conn_info{int state;};
static const bt_addr_le_t *zmk_ble_profile_address(unsigned p){return &addr[p+1];}
static uint8_t zmk_ble_active_profile_index(void){return 0;}
static int bt_addr_le_cmp(const bt_addr_le_t *a,const bt_addr_le_t *b){return *a!=*b;}
static struct bt_conn *bt_conn_ref(struct bt_conn *c){c->refs++;return c;}
static void bt_conn_unref(struct bt_conn *c){assert(c->refs>0);c->refs--;}
static struct bt_conn *bt_conn_lookup_addr_le(int id,const bt_addr_le_t *a){return bt_conn_ref(peers+*a-1);}
#define BT_ID_DEFAULT 0
static int bt_conn_get_info(struct bt_conn *c,struct bt_conn_info *i){i->state=1;return 0;}
static void bt_conn_disconnect(struct bt_conn *c,int reason){assert(reason==19);c->disconnects++;}
static void bt_conn_set_security(struct bt_conn *c,int n){assert(n==2);}
static struct {unsigned attrs[16];} hog_svc;
struct bt_gatt_notify_params{unsigned *attr;void *data;unsigned len;void(*func)(struct bt_conn *,void *);void *user_data;};
static int reject;
static void *last_token;
static uint8_t packet[32];
static unsigned idx;
static int bt_gatt_notify_cb(struct bt_conn *c,struct bt_gatt_notify_params *p){
    idx=p->attr-hog_svc.attrs;last_token=p->user_data;
    assert(c->refs>0 && p->len<=32);memcpy(packet,p->data,p->len);
    return reject;
}
"""
test=r"""
static void send(unsigned type){
    assert(!host_busy&&host_count);
    host_send(&dummy);assert(!hid_queue_lock && host_busy && idx==5+4*type);
}
static void ack(void){host_complete(host_inflight,last_token);assert(!host_busy);}
static void clean(void){
    assert(lism_ble_hog_idle()&&!hid_queue_lock);
    for(int i=0;i<5;i++)assert(peers[i].refs==0);
}
static int key(int code,int profile){
    struct zmk_hid_keyboard_report_body k={0};k.keys[0]=code;
    return zmk_hog_send_keyboard_report_to_profile(&k,profile);
}
static void motion(int v,int buttons){
    struct zmk_hid_mouse_report_body m={.d_x=v,.buttons=buttons};
    assert(!zmk_hog_send_mouse_report(&m));
}
static void mouse(int v,int buttons){
    send(2);struct zmk_hid_mouse_report_body m;memcpy(&m,packet,sizeof(m));
    assert(m.d_x==v && m.buttons==buttons);ack();
}
int main(void){
    assert(HOST_QUEUE_SIZE==96);
    for(int i=0;i<10000;i++){
        now+=2;assert(!key(4,0));motion(1,0);motion(2,0);motion(3,1);motion(4,1);
        assert(!key(0,0));motion(-4,0);assert(host_count==5);
        send(0);assert(packet[2]==4);ack();
        mouse(3,0);mouse(7,1);send(0);assert(!packet[2]);ack();mouse(-4,0);clean();
    }
    assert(!peers[0].disconnects);
    motion(8,1);now+=25;motion(9,1);assert(host_count==2);mouse(8,1);mouse(9,1);
    motion(32767,0);motion(1,0);mouse(32767,0);mouse(1,0);
    motion(7,1);now+=81;mouse(0,1);motion(0,0);mouse(0,0);
    assert(!key(20,0)&&!key(0,0));reject=-ENOMEM;host_send(&dummy);
    assert(!host_busy && host_count==2);reject=0;send(0);assert(packet[2]==20);
    void *stale=last_token;ack();send(0);assert(!packet[2]);host_complete(peers,stale);
    assert(host_busy);ack();clean();
    for(int i=0;i<96;i++)assert(!key(i%2?0:20,0));
    assert(host_count==96 && key(0,0)==-ENOBUFS && peers[0].disconnects==1);
    host_disconnected(peers,19);clean();
    assert(!key(11,0));send(0);stale=last_token;assert(!key(33,1));assert(!key(0,0));
    now+=1499;host_send(&dummy);assert(peers[0].disconnects==1);
    now++;host_send(&dummy);assert(peers[0].disconnects==2);
    host_disconnected(peers,19);assert(host_count==1);
    send(0);assert(packet[2]==33 && host_inflight==peers+1);
    host_complete(peers,stale);assert(host_busy);ack();clean();
    puts("PASS BLE queue 10000 mixed cycles, merge and button barriers, retry order, stale completion, overflow, 1500 ms stall, peer-specific cleanup");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    hdrstub=d/'zephyr/bluetooth/hci.h';hdrstub.parent.mkdir(parents=True);hdrstub.touch()
    c=d/'hog.c'
    c.write_text(preamble+hdr[start:end]+'\n#endif\n'+stub+'\n#include "ble_route/hog_queue.inc"\n'+test)
    subprocess.run(['cc','-std=c11','-O2','-fno-pie','-no-pie','-fsanitize=address,undefined','-DCONFIG_ZMK_USB_BOOT=0','-DCONFIG_ZMK_HID_REPORT_TYPE_NKRO=0','-DCONFIG_ZMK_HID_REPORT_TYPE_HKRO=1','-I'+tmp,'-I'+str(root/'source/src'),str(c),'-o',str(d/'hog')],check=True)
    subprocess.run([str(d/'hog')],check=True)
