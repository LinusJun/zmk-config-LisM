"""Run production coordinator + right radio owner with explicit kernel/HCI stubs.

This checks state transitions and deadlines, not RF timing or battery current.
"""
from pathlib import Path
import re, subprocess, sys

r = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(r / 'source/tools'))
from source_util import function

central = (r / 'workspace/plus-build-right/modules/zmk-config-LisM/ble-generated/central.c').read_text()
mode = (r / 'source/src/ble_route/mode.c').read_text()
coord = re.sub(r'^#include .*\n', '', (r / 'source/src/ble_route/coordinate.c').read_text(), flags=re.M)
radio = (r / 'source/src/ble_route/right_scan.inc').read_text()

pre = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#define CONFIG_SHIELD_LISM_R 1
#define LISM_RIGHT 1
#define LISM_ROUTE_UUID 0
#define K_NO_WAIT 0
#define K_FOREVER -1
#define K_MSEC(x) (x)
#define ARG_UNUSED(x) (void)(x)
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define LOG_DBG(...) ((void)0)
#define LOG_WRN(...) ((void)0)
#define LOG_ERR(...) ((void)0)
#define BT_CONN_ROLE_CENTRAL 0
#define BT_CONN_ROLE_PERIPHERAL 1
#define BT_CONN_TYPE_LE 1
#define BT_SECURITY_L2 2
#define BT_GATT_ITER_STOP 0
#define BT_GATT_ITER_CONTINUE 1
#define BT_GATT_DISCOVER_CHARACTERISTIC 1
#define BT_ATT_FIRST_ATTRIBUTE_HANDLE 1
#define BT_ATT_LAST_ATTRIBUTE_HANDLE 65535
#define BT_HCI_ERR_REMOTE_USER_TERM_CONN 19
#define BT_ADDR_LE_STR_LEN 30
#define BT_LE_SCAN_PASSIVE 1
#define BT_CONN_LE_CREATE_CONN 1
#define CONFIG_ZMK_SPLIT_BLE_PREF_INT 6
#define CONFIG_ZMK_SPLIT_BLE_PREF_LATENCY 30
#define CONFIG_ZMK_SPLIT_BLE_PREF_TIMEOUT 400
enum {BT_CONN_STATE_DISCONNECTED,BT_CONN_STATE_CONNECTING,BT_CONN_STATE_CONNECTED,BT_CONN_STATE_DISCONNECTING};
enum {PERIPHERAL_SLOT_STATE_OPEN,PERIPHERAL_SLOT_STATE_CONNECTING,PERIPHERAL_SLOT_STATE_CONNECTED};
typedef int bt_security_t;
enum bt_security_err {BT_SECURITY_ERR_SUCCESS=0};
typedef struct {unsigned id;} bt_addr_le_t;
struct bt_conn {int role,state,security,refs;bt_addr_le_t addr;};
struct bt_conn_info {int role,state;};
struct peripheral_slot {int state;struct bt_conn *conn;};
static struct peripheral_slot peripherals[1];
static struct bt_conn left,host;
static bool ready,changing,peer_known,is_enabled,is_scanning,hardware_scan,in_radio;
static uint8_t mode,life_cleanup;
static int peripheral_event_msgq;
static int64_t now;
static int starts,stops,creates,cancels,start_error,stop_error,cancel_error,create_error;
static int discoveries,writes,reads,gatt_cancels,process_calls;
static bool expire_in_create;
static int64_t k_uptime_get(void){return now;}
static bool lism_ble_running(void){return ready&&!changing;}
static bool lism_ble_direct(void){return mode!=0;}
static bool lism_ble_companion_ready(void){return peer_known;}
static bool lism_ble_left_addr(const bt_addr_le_t*a){return peer_known && a->id==1;}
bool lism_ble_coord_pending(void);
static int k_msgq_num_used_get(int*q){return *q;}
struct k_mutex {int unused;};
#define K_MUTEX_DEFINE(n) struct k_mutex n
static int k_mutex_lock(struct k_mutex*m,int timeout){return 0;}
static int k_mutex_unlock(struct k_mutex*m){return 0;}
struct k_spinlock {int unused;};typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock*l){return 0;}
static void k_spin_unlock(struct k_spinlock*l,int key){}
struct k_work {void(*handler)(struct k_work*);bool pending;};
struct k_work_delayable {struct k_work work;int64_t due;};
#define K_WORK_DEFINE(n,f) struct k_work n={f,false}
#define K_WORK_DELAYABLE_DEFINE(n,f) struct k_work_delayable n={{f,false},INT64_MAX}
static int k_work_submit(struct k_work*w){w->pending=true;return 0;}
static int k_work_reschedule(struct k_work_delayable*w,int64_t delay){assert(delay>=0);w->due=now+delay;return 0;}
static struct k_work notify_status_work;
struct bt_uuid {int x;};struct bt_uuid_128 {struct bt_uuid uuid;};
#define BT_UUID_INIT_128(...) {.uuid={0}}
struct bt_gatt_attr {void*user_data;};struct bt_gatt_chrc {uint16_t value_handle;};
struct bt_gatt_discover_params {struct bt_uuid*uuid;uint8_t(*func)(struct bt_conn*,const struct bt_gatt_attr*,struct bt_gatt_discover_params*);int type,start_handle,end_handle;};
struct bt_gatt_write_params {uint16_t handle;void(*func)(struct bt_conn*,uint8_t,struct bt_gatt_write_params*);const void*data;int length;};
struct bt_gatt_read_params {uint8_t(*func)(struct bt_conn*,uint8_t,struct bt_gatt_read_params*,const void*,uint16_t);int handle_count;struct {uint16_t handle;} single;};
struct bt_conn_cb {void(*connected)(struct bt_conn*,uint8_t);void(*disconnected)(struct bt_conn*,uint8_t);void(*security_changed)(struct bt_conn*,bt_security_t,enum bt_security_err);};
#define BT_CONN_CB_DEFINE(n) struct bt_conn_cb n
struct net_buf_simple {int unused;};
struct bt_le_conn_param {int unused;};static struct bt_le_conn_param fake_param;
#define BT_LE_CONN_PARAM(...) (&fake_param)
static int bt_conn_get_info(struct bt_conn*c,struct bt_conn_info*i){i->role=c->role;i->state=c->state;return 0;}
static int bt_conn_get_security(struct bt_conn*c){return c->security;}
static const bt_addr_le_t*bt_conn_get_dst(struct bt_conn*c){return &c->addr;}
static struct bt_conn*bt_conn_ref(struct bt_conn*c){c->refs++;return c;}
static void bt_conn_unref(struct bt_conn*c){assert(c->refs>0);c->refs--;}
static void bt_conn_foreach(int type,void(*fn)(struct bt_conn*,void*),void*arg){if(left.state!=BT_CONN_STATE_DISCONNECTED)fn(&left,arg);if(host.state!=BT_CONN_STATE_DISCONNECTED)fn(&host,arg);}
static void bt_addr_le_to_str(const bt_addr_le_t*a,char*b,size_t n){*b=0;}
static int bt_rand(void*p,size_t n){static uint32_t next=1;assert(n==4);memcpy(p,&next,4);next++;return 0;}
static uint32_t sys_get_le32(const void*p){uint32_t v;memcpy(&v,p,4);return v;}
static int bt_gatt_discover(struct bt_conn*c,struct bt_gatt_discover_params*p){discoveries++;return 0;}
static int bt_gatt_write(struct bt_conn*c,struct bt_gatt_write_params*p){writes++;return 0;}
static int bt_gatt_read(struct bt_conn*c,struct bt_gatt_read_params*p){reads++;return 0;}
static void bt_gatt_cancel(struct bt_conn*c,void*p){gatt_cancels++;}
static int start_scanning(void);
static int bt_le_scan_start(int p,void(*cb)(const bt_addr_le_t*,int8_t,uint8_t,struct net_buf_simple*)){
 assert(in_radio&&!hardware_scan);starts++;if(start_error){int e=start_error;start_error=0;return e;}hardware_scan=true;return 0;
}
static int bt_le_scan_stop(void){assert(in_radio);stops++;if(stop_error){int e=stop_error;stop_error=0;return e;}hardware_scan=false;return 0;}
static int bt_conn_le_create(const bt_addr_le_t*a,int o,struct bt_le_conn_param*p,struct bt_conn**out){
 assert(in_radio&&!hardware_scan);creates++;start_scanning(); /* adversarial callback during reserve/create */
 if(create_error){int e=create_error;create_error=0;return e;}
 left=(struct bt_conn){.role=BT_CONN_ROLE_CENTRAL,.state=BT_CONN_STATE_CONNECTING,.security=1,.refs=1,.addr=*a};*out=&left;
 if(expire_in_create){now+=6000;expire_in_create=false;}return 0;
}
static int bt_conn_disconnect(struct bt_conn*c,int reason){assert(in_radio);cancels++;if(cancel_error){int e=cancel_error;cancel_error=0;return e;}c->state=BT_CONN_STATE_DISCONNECTING;return 0;}
static int reserve_peripheral_slot(const bt_addr_le_t*a){assert(in_radio);if(peripherals[0].state)return -ENOMEM;peripherals[0].state=PERIPHERAL_SLOT_STATE_CONNECTING;return 0;}
static int release_peripheral_slot(int s){if(peripherals[s].conn)bt_conn_unref(peripherals[s].conn);peripherals[s]=(struct peripheral_slot){0};return 0;}
static int peripheral_slot_index_for_conn(struct bt_conn*c){return peripherals[0].conn==c?0:-1;}
static int release_peripheral_slot_for_conn(struct bt_conn*c){return release_peripheral_slot(0);}
static int confirm_peripheral_slot_conn(struct bt_conn*c){peripherals[0].state=PERIPHERAL_SLOT_STATE_CONNECTED;return 0;}
static void split_central_process_connection(struct bt_conn*c){process_calls++;}
void lism_ble_central_enable(bool enabled);
bool lism_ble_central_drained(void);
'''
post = r'''
static void split_central_device_found(const bt_addr_le_t*a,int8_t r,uint8_t t,struct net_buf_simple*b){}
static void drain(void){for(int i=0;i<100;i++){
 bool ran=false;
 if(coord_work.due<=now){coord_work.due=INT64_MAX;coord_work_fn(NULL);ran=true;}
 if(right_radio_recheck.due<=now){right_radio_recheck.due=INT64_MAX;right_radio_timer(NULL);ran=true;}
 if(right_radio.pending){right_radio.pending=false;in_radio=true;right_radio_work(NULL);in_radio=false;ran=true;}
 if(!ran)return;
 }assert(!"work failed to settle");}
static void until(int64_t target){assert(target>=now);drain();for(int i=0;i<10000;i++){
 int64_t next=MIN(coord_work.due,right_radio_recheck.due);if(next>target){now=target;drain();return;}
 now=next;drain();}assert(!"deadline loop");}
static void fresh(bool known,bool direct){
 now=0;ready=true;changing=false;peer_known=known;mode=direct;is_enabled=is_scanning=hardware_scan=false;
 peripherals[0]=(struct peripheral_slot){0};left=(struct bt_conn){.addr={1}};host=(struct bt_conn){.role=1,.addr={2}};
 pending=busy=written=false;connection=NULL;handle=length=0;window_until=retry_at=0;
 right_candidate_pending=right_scan_dirty=false;life_cleanup=peripheral_event_msgq=0;
 right_radio.pending=false;right_radio_recheck.due=coord_work.due=INT64_MAX;
 starts=stops=creates=cancels=discoveries=writes=reads=gatt_cancels=process_calls=0;
 start_error=stop_error=cancel_error=create_error=0;expire_in_create=false;
}
static void boot(void){lism_ble_coord_request(mode);lism_ble_central_enable(lism_ble_control_enabled());drain();}
static void advertise_left(void){bt_addr_le_t a={1};split_central_eir_found(&a);drain();}
static void established(void){left.state=BT_CONN_STATE_CONNECTED;left.security=2;split_central_connected(&left,0);connected(&left,0);security_changed(&left,2,0);drain();}
static void disconnected_done(void){left.state=BT_CONN_STATE_DISCONNECTED;disconnected(&left,0);release_peripheral_slot_for_conn(&left);start_scanning();drain();}
static void disconnected_central_first(void){left.state=BT_CONN_STATE_DISCONNECTED;release_peripheral_slot_for_conn(&left);start_scanning();disconnected(&left,0);drain();}
static void to_read(void){
 assert(connection==&left&&busy);struct bt_gatt_chrc chr={.value_handle=44};struct bt_gatt_attr attr={.user_data=&chr};
 found(&left,&attr,&discovery);until(now+200);assert(written==false&&busy&&writes);
 wrote(&left,0,&writer);until(now+200);assert(written&&busy&&reads);
}
static void ack(const uint8_t data[7]){assert(read_ack(&left,0,&reader,data,7)==BT_GATT_ITER_CONTINUE);read_ack(&left,0,&reader,NULL,0);drain();}
int main(void){
 fresh(false,false);boot();assert(!starts&&!hardware_scan);until(40000);assert(!starts&&coord_work.due==INT64_MAX);
 /* Also reconcile a scan left running by an earlier readiness state. */
 is_scanning=hardware_scan=true;lism_ble_coord_wake();drain();until(now+200);assert(!hardware_scan&&!right_scan_dirty);
 peer_known=true;lism_ble_coord_peer_ready();drain();assert(hardware_scan&&starts==1);
 puts("PASS unknown-peer boot never scans; cleanup still stops an existing scan; late peer opens a fresh window");

 fresh(true,false);boot();assert(hardware_scan);until(5000);assert(!hardware_scan);until(5200);assert(coord_work.due==35000);
 until(35000);assert(hardware_scan);until(38000);assert(!hardware_scan);until(38200);assert(coord_work.due==68000);
 puts("PASS five-second first window; bounded three-second retries continue for a late left half");

 fresh(true,false);boot();advertise_left();established();to_read();uint8_t good[7];memcpy(good,desired,7);good[6]=1;ack(good);
 assert(!pending&&left.state==BT_CONN_STATE_DISCONNECTING&&!lism_ble_central_drained());
 disconnected_done();until(now+1000);assert(lism_ble_central_drained()&&coord_work.due==INT64_MAX&&right_radio_recheck.due==INT64_MAX&&left.refs==0);
 int radio_calls=starts+stops+creates+cancels;until(now+120000);assert(radio_calls==starts+stops+creates+cancels);
 puts("PASS successful receiver ACK shuts down companion link and all idle coordination timers");

 fresh(true,false);boot();advertise_left();established();to_read();uint8_t old[7];memcpy(old,desired,7);old[6]=1;
 lism_ble_coord_request(0);drain();ack(old);assert(pending&&coord_work.due==now+200);
 until(now+200);assert(!written&&busy);wrote(&left,0,&writer);until(now+200);
 uint8_t waiting[7];memcpy(waiting,desired,7);ack(waiting);assert(pending&&coord_work.due==now+200);
 until(now+200);memcpy(good,desired,7);good[6]=1;ack(good);assert(!pending);disconnected_done();until(now+1000);
 puts("PASS old-transaction ACK cannot confirm a new request; not-ready ACK reads are paced at 200ms");

 fresh(true,false);start_error=-EIO;boot();assert(right_scan_dirty&&!hardware_scan);until(200);assert(hardware_scan&&!right_scan_dirty);
 stop_error=-EIO;advertise_left();assert(right_scan_dirty&&hardware_scan&&!creates&&peripherals[0].state==PERIPHERAL_SLOT_STATE_OPEN);
 until(400);assert(!right_scan_dirty&&hardware_scan);create_error=-ENOMEM;advertise_left();until(600);assert(hardware_scan&&!peripherals[0].conn);
 advertise_left();assert(left.state==BT_CONN_STATE_CONNECTING);cancel_error=-EIO;changing=true;lism_ble_coord_wake();drain();assert(!lism_ble_central_drained());
 until(800);assert(left.state==BT_CONN_STATE_DISCONNECTING);disconnected_done();until(1200);assert(lism_ble_central_drained());
 puts("PASS HCI start/stop/create/cancel failures recover; no slot release before terminal connection callback");

 fresh(true,false);boot();advertise_left();until(5000);assert(left.state==BT_CONN_STATE_DISCONNECTING);
 int before=process_calls;left.state=BT_CONN_STATE_CONNECTED;split_central_connected(&left,0);drain();assert(process_calls==before&&left.state==BT_CONN_STATE_DISCONNECTING);disconnected_done();until(5400);assert(lism_ble_central_drained());
 fresh(true,false);boot();expire_in_create=true;advertise_left();assert(left.state==BT_CONN_STATE_DISCONNECTING&&!hardware_scan);disconnected_done();until(now+200);
 puts("PASS closed window rejects delayed connection success and expiry during connection creation");

 fresh(true,true);boot();advertise_left();established();to_read();memcpy(good,desired,7);good[6]=1;ack(good);until(now+1000);
 assert(!pending&&connection==&left&&left.state==BT_CONN_STATE_CONNECTED&&!hardware_scan&&coord_work.due==INT64_MAX);
 disconnected_done();assert(pending&&hardware_scan);advertise_left();established();to_read();memcpy(good,desired,7);good[6]=1;ack(good);assert(!pending);
 changing=true;lism_ble_coord_wake();lism_ble_central_enable(false);drain();disconnected_done();until(now+200);assert(lism_ble_central_drained());
 mode=0;changing=false;lism_ble_coord_request(0);drain();assert(hardware_scan);
 puts("PASS standalone keeps the left connection without idle polling, reconnects, and can return to receiver mode");

 /* Exercise both observer orders with a separate live receiver/host connection.
  * Slot cleanup and kernel interleaving remain explicit test doubles. */
 for(int central_first=0;central_first<2;central_first++){
  fresh(true,false);host.state=BT_CONN_STATE_CONNECTED;host.security=2;host.refs=1;
  boot();advertise_left();established();to_read();memcpy(good,desired,7);good[6]=1;ack(good);
  assert(left.state==BT_CONN_STATE_DISCONNECTING&&host.state==BT_CONN_STATE_CONNECTED&&host.refs==1);
  if(central_first)disconnected_central_first();else disconnected_done();
  until(now+1000);assert(lism_ble_central_drained()&&left.refs==0&&host.refs==1&&host.state==BT_CONN_STATE_CONNECTED);
  fresh(true,true);host.state=BT_CONN_STATE_CONNECTED;host.security=2;host.refs=1;
  boot();advertise_left();established();to_read();memcpy(good,desired,7);good[6]=1;ack(good);
  if(central_first)disconnected_central_first();else disconnected_done();
  assert(pending&&hardware_scan&&host.state==BT_CONN_STATE_CONNECTED&&host.refs==1);
 }
 puts("PASS both disconnect observer orders recover without closing the peripheral-role receiver/host connection");
}
'''
glue = '\n'.join(function(central, n) for n in ('split_central_bt_set_enabled','lism_ble_central_enable','lism_ble_central_drained','split_central_connected'))
path = r / 'verification/right-power-state.c'
path.write_text(pre + function(mode, 'lism_ble_control_enabled') + coord + radio + glue + post)
exe = path.with_suffix('')
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Wno-unused-parameter','-Wno-unused-function','-fsanitize=address,undefined',str(path),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
print('Production C executed; kernel, GATT and radio are test doubles. No physical power/latency claim.')
