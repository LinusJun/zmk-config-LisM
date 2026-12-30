"""Exercise actual right peer-query and maintenance-delay functions with GATT stubs."""
from pathlib import Path
import subprocess,sys
r=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(r/'source/tools'))
from source_util import function
s=(r/'source/src/ble_route/link.c').read_text()
pre=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define CONFIG_SHIELD_LISM_R 1
#define LISM_RIGHT 1
#define LISM_LEFT 0
#define K_FOREVER -1
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define BT_CONN_ROLE_PERIPHERAL 1
#define BT_CONN_ROLE_CENTRAL 0
#define BT_SECURITY_L2 2
#define BT_ATT_FIRST_ATTRIBUTE_HANDLE 1
#define BT_ATT_LAST_ATTRIBUTE_HANDLE 65535
#define BT_GATT_DISCOVER_CHARACTERISTIC 1
struct bt_conn {unsigned id,role,security,refs,addr;};
struct bt_conn_info {unsigned id,role;};
struct bt_gatt_discover_params {void*uuid;int(*func)(void);unsigned start_handle,end_handle,type;};
static struct bt_gatt_discover_params discovery;
static struct {int uuid;} peer_uuid;
static struct bt_conn*client;
static bool loaded=true,identity_ready=true,pending,direct,known_receiver=true,known_peer,running=true;
static int lock,queries;static int64_t now,peer_query_at;
static uint32_t peer_query_delay_ms=300;
static int found(void){return 0;}
static int k_mutex_lock(int*m,int timeout){return 0;}
static int k_mutex_unlock(int*m){return 0;}
static int64_t k_uptime_get(void){return now;}
static bool lism_ble_direct(void){return direct;}
static bool lism_ble_running(void){return running;}
static bool lism_ble_companion_ready(void){return known_peer;}
static uint32_t lism_ble_host_poll_ms(void){return 175;}
static int bt_conn_get_info(struct bt_conn*c,struct bt_conn_info*i){i->id=c->id;i->role=c->role;return 0;}
static int bt_conn_get_security(struct bt_conn*c){return c->security;}
static unsigned*bt_conn_get_dst(struct bt_conn*c){return &c->addr;}
static bool receiver_known(const unsigned*a){return known_receiver;}
static struct bt_conn*bt_conn_ref(struct bt_conn*c){c->refs++;return c;}
static void bt_conn_unref(struct bt_conn*c){assert(c->refs);c->refs--;}
static int bt_gatt_discover(struct bt_conn*c,struct bt_gatt_discover_params*p){queries++;return 0;}
'''
main=r'''
int main(void){struct bt_conn home={0,1,2,0,1},work={0,1,2,0,2};
 lism_ble_peer_poll(&home);assert(queries==1&&client==&home&&peer_query_at==300);finish();
 /* Immediate completion and many unrelated wakes cannot bypass backoff. */
 for(int i=0;i<300;i++){now=i;lism_ble_peer_poll(&home);}assert(queries==1);
 now=300;lism_ble_peer_poll(&home);assert(queries==2&&peer_query_at==900);finish();
 now=900;lism_ble_peer_poll(&home);assert(queries==3&&peer_query_at==2100);finish();
 for(int i=0;i<8;i++){now=peer_query_at;lism_ble_peer_poll(&home);finish();assert(peer_query_at-now<=5000);}
 assert(peer_query_delay_ms==5000&&right_link_delay(true)==5000);
 known_peer=true;int n=queries;lism_ble_peer_poll(&home);assert(queries==n&&right_link_delay(true)==-1);
 assert(right_link_delay(false)==300);running=false;assert(right_link_delay(true)==300);running=true;
 direct=true;assert(right_link_delay(true)==175);lism_ble_peer_poll(&home);assert(queries==n);direct=false;
 /* A new receiver/security event resets only query scheduling, not bonds. */
 known_peer=false;peer_retry_reset();lism_ble_peer_poll(&work);assert(queries==n+1&&client==&work&&peer_query_at==now+300);
 assert(right_link_delay(true)==1000);finish();known_peer=true;assert(right_link_delay(true)==-1);
 assert(!home.refs&&!work.refs);
 puts("PASS actual peer lookup backoff 300ms to 5s; completion cannot cause immediate re-query");
 puts("PASS stable receiver has no maintenance timer; disconnected/transition and standalone schedules preserved");
 puts("PASS new receiver retry reset, independent receiver addresses and connection references");
}
'''
f=r/'verification/right-peer-backoff.c'
f.write_text(pre+'\n'.join(function(s,n) for n in ('peer_retry_reset','finish','lism_ble_peer_poll','right_link_delay'))+main)
exe=f.with_suffix('')
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Wno-unused-parameter','-fsanitize=address,undefined',str(f),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
