"""Run actual right advertiser and receiver status decoder; HCI/kernel are modeled."""
from pathlib import Path
import re,sys,subprocess
r=Path(__file__).resolve().parents[2];sys.path.insert(0,str(r/'source/tools'));from source_util import function
strip=lambda s:re.sub(r'^#(?:include|pragma).*$', '',s,flags=re.M)
pre=r'''
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define BUILD_ASSERT(e) _Static_assert(e,#e)
#define BT_UUID_128_ENCODE(...) 4,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
#define BT_UUID_INIT_128(...) {.val={__VA_ARGS__}}
#define BT_UUID_16_ENCODE(v) ((v)&255),(((v)>>8)&255)
#define BT_BYTES_LIST_LE16(v) BT_UUID_16_ENCODE(v)
#define BT_UUID_HIDS_VAL 0x1812
#define BT_UUID_BAS_VAL 0x180f
#define CONFIG_BT_DEVICE_APPEARANCE 961
#define BT_DATA_FLAGS 1
#define BT_DATA_UUID16_SOME 2
#define BT_DATA_GAP_APPEARANCE 0x19
#define BT_DATA_SVC_DATA128 0x21
#define BT_DATA_NAME_SHORTENED 8
#define BT_DATA_NAME_COMPLETE 9
#define BT_LE_AD_GENERAL 2
#define BT_LE_AD_NO_BREDR 4
#define BT_ID_DEFAULT 0
#define BT_CONN_TYPE_LE 1
#define BT_CONN_ROLE_PERIPHERAL 1
#define BT_CONN_ROLE_CENTRAL 0
#define BT_CONN_STATE_CONNECTING 1
#define BT_CONN_STATE_DISCONNECTING 3
#define BT_CONN_STATE_DISCONNECTED 0
#define BT_CONN_STATE_CONNECTED 2
#define BT_SECURITY_L2 2
#define BT_LE_ADV_OPT_CONN 1
#define BT_LE_ADV_OPT_USE_IDENTITY 2
struct bt_uuid_128 {uint8_t val[16];};
struct bt_data {uint8_t type,data_len;const uint8_t*data;};
#define BT_DATA(t,d,n) {.type=(t),.data_len=(n),.data=(const uint8_t*)(d)}
#define BT_DATA_BYTES(t,...) BT_DATA(t,((uint8_t[]){__VA_ARGS__}),sizeof((uint8_t[]){__VA_ARGS__}))
struct bt_le_adv_param {unsigned id,options,interval_min,interval_max;};
#define BT_LE_ADV_CONN_FAST_2 (&(struct bt_le_adv_param){0,1,160,240})
typedef struct {uint8_t b[7];}bt_addr_le_t;
static bt_addr_le_t saved_right={{1,9}},host_addr={{1,8}};
static int bt_addr_le_cmp(const bt_addr_le_t*a,const bt_addr_le_t*b){return memcmp(a,b,sizeof(*a));}
struct bt_conn {int exists,security;};static struct bt_conn host,left={1,2},reserved;
static bool simulate_reserved,central_connecting;
struct bt_conn_info {int id,role,state;};
static int bt_conn_get_info(struct bt_conn*c,struct bt_conn_info*i){*i=(struct bt_conn_info){0,c==&left?0:1,c==&reserved?BT_CONN_STATE_CONNECTING:c->exists?2:0};return 0;}
static int bt_conn_get_security(struct bt_conn*c){return c->security;}
static void bt_conn_foreach(int t,void(*fn)(struct bt_conn*,void*),void*arg){if(host.exists)fn(&host,arg);if(left.exists)fn(&left,arg);if(simulate_reserved)fn(&reserved,arg);}
static struct bt_conn*bt_conn_lookup_addr_le(int id,const bt_addr_le_t*a){return host.exists?&host:NULL;}
static void bt_conn_unref(struct bt_conn*c){}
static const bt_addr_le_t*bt_conn_get_dst(struct bt_conn*c){return c==&left?&saved_right:&host_addr;}
static bool lism_ble_left_addr(const bt_addr_le_t*a){return a==&saved_right;}
static bool lism_ble_central_connecting(void){return central_connecting;}
static bool direct,running,open_profile=true;static uint8_t profile;
static bool lism_ble_direct(void){return direct;}
static bool lism_ble_running(void){return running;}
static bool lism_ble_host_conn(struct bt_conn*c){return direct;}
static bool zmk_ble_active_profile_is_open(void){return open_profile;}
static const bt_addr_le_t*zmk_ble_active_profile_addr(void){return &host_addr;}
static uint8_t zmk_ble_active_profile_index(void){return profile;}
static unsigned wakes;static void lism_ble_link_wake(void){wakes++;}
static int64_t now;static int64_t k_uptime_get(void){return now;}
typedef uint32_t atomic_t;
static unsigned atomic_set(atomic_t*p,unsigned v){unsigned old=*p;*p=v;return old;}
#define atomic_clear(p) (*(p)=0)
struct k_spinlock {int unused;};typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock*p){return 0;}
static void k_spin_unlock(struct k_spinlock*p,int k){}
enum {ZMK_ADV_NONE,ZMK_ADV_DIR,ZMK_ADV_CONN};static int advertising_status;
static const char*device_name="LisM Standalone";
static const char*bt_get_name(void){return device_name;}
static bool in_owner,hw_adv;static unsigned adv_starts,adv_stops,adv_updates;static int stop_error,start_error,update_error;
static unsigned ad_len,sd_len,last_options;static uint8_t last_wire[19];
static int budget(const struct bt_data*d,size_t n){unsigned bytes=0;for(size_t i=0;i<n;i++)bytes+=d[i].data_len+2;assert(bytes<=31);return bytes;}
static void remember(const struct bt_data*ad,size_t n,const struct bt_data*sd,size_t m){
 ad_len=budget(ad,n);sd_len=budget(sd,m);assert(ad_len==30);
 for(size_t i=0;i<n;i++)if(ad[i].type==BT_DATA_SVC_DATA128){assert(ad[i].data_len==19);memcpy(last_wire,ad[i].data,19);}
}
static int bt_le_adv_start(const struct bt_le_adv_param*p,const struct bt_data*ad,size_t n,const struct bt_data*sd,size_t m){
 assert(in_owner&&!hw_adv&&p->id==0&&(p->options&BT_LE_ADV_OPT_USE_IDENTITY));adv_starts++;last_options=p->options;
 if(start_error){int e=start_error;start_error=0;return e;}remember(ad,n,sd,m);hw_adv=true;return 0;
}
static int bt_le_adv_update_data(const struct bt_data*ad,size_t n,const struct bt_data*sd,size_t m){assert(in_owner&&hw_adv);adv_updates++;if(update_error){int e=update_error;update_error=0;return e;}remember(ad,n,sd,m);return 0;}
static int bt_le_adv_stop(void){assert(in_owner);adv_stops++;if(stop_error){int e=stop_error;stop_error=0;return e;}hw_adv=false;return 0;}
static int lism_ble_saved_address(unsigned role,bt_addr_le_t*out){assert(role==1);*out=saved_right;return 0;}
'''
main=r'''
static int tick(void){in_owner=true;int rc=lism_ble_host_advertise();in_owner=false;return rc;}
static bool receive(const bt_addr_le_t*a){struct bt_data d=BT_DATA(BT_DATA_SVC_DATA128,last_wire,19);return lism_ble_status_parse(&d,(void*)a);}
int main(void){
 running=true;assert(!tick()&&!adv_starts);direct=true;assert(!tick()&&adv_starts==1&&hw_adv);
 assert((last_options&BT_LE_ADV_OPT_CONN)&&sd_len>0&&last_wire[16]==0x10&&last_wire[17]==1);
 simulate_reserved=true;unsigned n=adv_starts,u=adv_updates;for(int i=0;i<10;i++)assert(!tick());assert(adv_starts==n&&adv_updates==u);
 bt_addr_le_t stranger={{1,3}};receive(&stranger);assert(lism_ble_status_view().state==LISM_STATUS_NONE);
 receive(&saved_right);assert(lism_ble_status_view().state==LISM_STATUS_WAITING);
 /* Controller consumes the host advertisement. RX only marks dirty/wakes. */
 simulate_reserved=false;host.exists=1;hw_adv=false;lism_ble_host_adv_consumed();assert(adv_starts==n);assert(!tick()&&adv_starts==n+1);
 assert(!(last_options&BT_LE_ADV_OPT_CONN)&&!sd_len&&last_wire[17]==1);
 open_profile=false;host.security=BT_SECURITY_L2;assert(!tick()&&last_wire[17]==3);
 receive(&saved_right);assert(lism_ble_status_view().state==LISM_STATUS_ONLINE);
 for(profile=0;profile<5;profile++){assert(!tick());receive(&saved_right);struct lism_status_view v=lism_ble_status_view();assert(v.state==LISM_STATUS_ONLINE&&v.profile==profile);}
 profile=4;uint8_t seq=last_wire[18];now+=901;assert(!tick()&&last_wire[18]!=seq);
 receive(&saved_right);now+=LISM_STATUS_TTL_MS-1;assert(lism_ble_status_view().state==LISM_STATUS_ONLINE);now++;assert(lism_ble_status_view().state==LISM_STATUS_STALE&&lism_ble_status_view().profile==255);
 lism_ble_status_clear();assert(lism_ble_status_view().state==LISM_STATUS_NONE);
 for(int bad=0;bad<4;bad++){last_wire[16]=bad==0?0x20:bad==1?0x15:0x10;last_wire[17]=bad==2?0:bad==3?5:3;receive(&saved_right);assert(lism_ble_status_view().state==LISM_STATUS_NONE);}
 puts("PASS actual packet: advertisement-reserved CONNECTING is not a host; primary30B, HID+BAS retained, identity only; all5 slots, invalid packets/stranger rejected, TTL gray");
 /* Missing left: status-only burst/silence; initiating suppresses even the burst. */
 left.exists=0;now=30000;assert(!tick()&&hw_adv&&lism_ble_host_poll_ms()==300);
 now=30599;assert(!tick()&&lism_ble_host_poll_ms()==1);now=30600;assert(!tick()&&!hw_adv);
 now=33000;central_connecting=true;assert(!tick()&&!hw_adv);central_connecting=false;assert(!tick()&&hw_adv);
 left.exists=1;now=33700;assert(!tick()&&hw_adv); /* connected left removes silent gate */
 /* Closing blocks further advertising, including a transient HCI stop error. */
 running=false;stop_error=-EIO;assert(tick()==-EIO&&!lism_ble_host_adv_idle()&&hw_adv);assert(!tick()&&lism_ble_host_adv_idle()&&!hw_adv);
 direct=false;running=true;n=adv_starts;assert(!tick()&&adv_starts==n);
 /* Simulate receiver advertisement, then mode worker stop/reset before host. */
 in_owner=true;hw_adv=true;assert(!bt_le_adv_stop());lism_ble_host_adv_reset();in_owner=false;
 direct=true;host.exists=0;open_profile=true;left.exists=0;central_connecting=true;now=34000;device_name="123456789012345678901234567890123456";
 assert(!tick()&&(last_options&BT_LE_ADV_OPT_CONN)&&sd_len==31);
 now+=901;update_error=-EIO;assert(tick()==-EIO&&!hw_adv);start_error=-ENOMEM;assert(tick()==-ENOMEM&&!hw_adv);assert(!tick()&&hw_adv);
 running=false;assert(!tick()&&!hw_adv);puts("PASS one legacy advertiser: receiver/host/status/off transitions, closing stop failure, recovery, long name scan response budget");
}
'''
src=pre+strip((r/'source/src/ble_route/status.h').read_text())+strip((r/'source/src/ble_route/right_status.inc').read_text())+strip((r/'source/src/ble_route/status_rx.c').read_text())+main
f=r/'verification/standalone-status.c';f.write_text(src);exe=f.with_suffix('')
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Wno-unused-parameter','-fsanitize=address,undefined',str(f),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
# Verify native callback entrypoints cannot own a competing advertiser.
s=(r/'workspace/plus-build-right/modules/zmk-config-LisM/ble-generated/ble.c').read_text()
for name in ['update_advertising','zmk_ble_set_device_name','connected','disconnected','lism_ble_host_update']:
 assert not re.search(r'bt_le_adv_(start|stop|update_data)\(',function(s,name)),name
link=(r/'source/src/ble_route/link.c').read_text();mode=(r/'source/src/ble_route/mode.c').read_text()
assert 'lism_ble_host_advertise();goto retry;' in function(link,'link_work_fn')
assert '!advertising && lism_ble_host_adv_idle()' in function(link,'lism_ble_link_data_closed')
assert 'if(!lism_ble_link_data_closed())' in function(mode,'mode_work_fn')
print('PASS generated native callbacks only request the system-queue owner; mode fence waits for advertiser stop. RF delivery is unverified.')
