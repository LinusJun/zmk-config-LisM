"""Native replay of the exact SPLIT fragmentation and commit reservation.
No hardware is opened. The Zephyr callbacks run on a synchronous loopback.
"""
from pathlib import Path
import sys,subprocess
root=Path(__file__).resolve().parents[1]; v=root/'verification'
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
d=root/'source/src'
relay=(d/'ota/relay.c').read_text()
config=(d/'studio/config.c').read_text()
mode=(d/'ble_route/mode.c').read_text()
code=r'''
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <assert.h>
#include <sys/types.h>
#define OTA_MAX 266
#define OTA_PREFIX 10
#define OTA_REPLY 16
#define OTA_ROLE 1
#define OTA_ID 6
#define OTA_APPLY 4
#define CONFIG_SHIELD_LISM_R 1
#define CONFIG_LISM_STUDIO 1
#define K_MSEC(x) x
#define K_NO_WAIT 0
#define K_FOREVER -1
#define LISM_RIGHT 1
#define LISM_LEFT 0
#define BT_ATT_ERR_AUTHORIZATION 1
#define BT_ATT_ERR_INVALID_ATTRIBUTE_LEN 2
#define BT_GATT_WRITE_FLAG_PREPARE 4
#define BT_GATT_ITER_STOP 1
#define BT_SECURITY_L2 2
#define BT_GATT_ERR(e) (-e)
#define MIN(x,y) ((x)<(y)?(x):(y))
typedef int atomic_t;
typedef int k_spinlock_key_t;
struct k_spinlock {int x;};
struct bt_conn {int x;};
struct k_work {int x;};
struct bt_gatt_attr {int x;};
struct bt_gatt_read_params {
  uint8_t (*func)(struct bt_conn *,uint8_t,struct bt_gatt_read_params *,const void *,uint16_t);
  unsigned handle_count;struct {int handle,offset;}single;
};
static int config_lock,route_lock,guards,delayed,saved,commits;
static bool direct,online=true,changing,ready=true,boot_reserved,scheduled,fail;
static uint8_t mode,target;
static int target_profile,mode_work;
static int k_mutex_lock(int *m,int t){assert(!*m);return (*m=1)-1;}
static void k_mutex_unlock(int *m){assert(*m);*m=0;}
static bool lism_ble_direct(void){return direct;}
static bool lism_ble_data_conn(struct bt_conn*c){return online;}
static bool lism_ota_installing(void){return scheduled;}
static bool lism_ota_route_guard(void){assert(!guards);guards=1;return true;}
static void lism_ota_route_release(void){guards=0;}
static bool lism_ble_receiver_selection_changed(void){return false;}
static void lism_ble_coord_request(uint8_t n){saved++;}
static void k_work_reschedule(int *w,int t){delayed++;}
static const char *lism_update_permit(bool reserve){return boot_reserved?"busy":"ready";}
static uint8_t wanted[OTA_MAX];static unsigned nreq,calls;
static int lism_ota_local(const uint8_t*a,size_t n,uint8_t*b){
  assert(n==nreq&&!memcmp(a,wanted,n));calls++;
  if(a[1]==OTA_APPLY){assert(guards&&config_lock);if(fail)return -EBUSY;scheduled=true;commits++;}
  for(int i=0;i<16;i++)b[i]=i;return 0;
}
static int k_spin_lock(struct k_spinlock*l){return 0;}
static void k_spin_unlock(struct k_spinlock*l,int k){}
static void sys_put_le16(uint16_t n,void*p){memcpy(p,&n,2);}
static uint16_t sys_get_le16(const void*p){uint16_t n;memcpy(&n,p,2);return n;}
static int refs;
static struct bt_conn peer;
static struct bt_conn *bt_conn_ref(struct bt_conn*c){refs++;return c;}
static void bt_conn_unref(struct bt_conn*c){refs--;}
#define K_WORK_DEFINE(n,f) void (*n)(struct k_work*)=f
static bool pending;
#define k_work_submit(p) (pending=true)
static int bt_gatt_attr_read(struct bt_conn*c,const struct bt_gatt_attr*a,void*b,uint16_t n,uint16_t off,const void*data,int len){
 assert(n>=len);memcpy(b,data,len);return len;
}
#define K_SEM_DEFINE(n,x,y) int n=x
static int atomic_cas(int*p,int x,int y){if(*p!=x)return 0;*p=y;return 1;}
static void atomic_clear(int*p){*p=0;}
static int atomic_get(int*p){return *p;}
static void k_sem_give(int*p){*p=1;}
static void k_sem_reset(int*p){*p=0;}
static int k_sem_take(int*p,int t){if(!*p)return -1;*p=0;return 0;}
static int mtu,drop,ticks,security=2;
static int bt_conn_get_security(struct bt_conn*c){return security;}
static int bt_gatt_get_mtu(struct bt_conn*c){return mtu;}
static int k_uptime_get(void){return ticks;}
static void k_msleep(int n){ticks+=n;}
static struct bt_conn *lism_ota_conn(unsigned i,uint16_t *h){assert(i==1);*h=29;return bt_conn_ref(&peer);}
static int bt_gatt_write_without_response(struct bt_conn*,uint16_t,const uint8_t*,uint16_t,bool);
static int bt_gatt_read(struct bt_conn *,struct bt_gatt_read_params*);
'''
code+=function(mode,'lism_ble_request')+'\n'+function(config,'lism_ota_peer_commit')+'\n'
code+=relay[relay.index('#define FRAG'):]
code+=r'''
static int bt_gatt_write_without_response(struct bt_conn*c,uint16_t h,const uint8_t*p,uint16_t n,bool sign){
 assert(h==29&&n<=mtu-3);if(drop&&!--drop)return 0;
 int rc=lism_ota_write(c,NULL,p,n,0,0);return rc==n?0:rc;
}
static int bt_gatt_read(struct bt_conn*c,struct bt_gatt_read_params*p){
 if(pending&&ticks%24==0){pending=false;receive(NULL);}
 uint8_t b[20];int n=lism_ota_read(c,NULL,b,sizeof(b),0);
 assert(n==20);p->func(c,0,p,b,n);return 0;
}
int main(void){
 uint8_t out[16];int mtus[]={23,65,247};
 for(int i=0;i<3;i++){
  mtu=mtus[i];
  for(nreq=10;nreq<=266;nreq+=4){
   for(int j=0;j<nreq;j++)wanted[j]=j+1;wanted[0]=3;wanted[1]=2;
   assert(lism_ota_rpc(wanted,nreq,out)==0);
   for(int j=0;j<16;j++)assert(out[j]==j);
   assert(!refs);
  }
 }
 nreq=266;drop=2;int old=calls;assert(lism_ota_rpc(wanted,nreq,out)==-ETIMEDOUT&&calls==old);
 assert(!lism_ota_rpc(wanted,nreq,out)&&calls==old+1);
 security=1;assert(lism_ota_rpc(wanted,nreq,out)==-EACCES);security=2;
 online=false;assert(lism_ota_rpc(wanted,nreq,out)<0);online=true;
 nreq=10;wanted[1]=OTA_APPLY;
 direct=true;assert(lism_ota_rpc(wanted,nreq,out)==-EBUSY&&!boot_reserved);direct=false;
 fail=true;assert(lism_ota_rpc(wanted,nreq,out)==-EBUSY&&!boot_reserved&&!scheduled);fail=false;
 assert(!lism_ota_rpc(wanted,nreq,out)&&boot_reserved&&scheduled&&commits==1);
 assert(lism_ble_request(1,0)==-EBUSY&&!delayed&&!saved&&!refs&&!route_lock&&!config_lock&&!guards);
 puts("PASS production relay: MTU 23/65/247, dropped fragment, retry, security and route, failed reservation rollback and right-hand commit vs mode change");
}
'''
(v/'ota-relay.c').write_text(code)
subprocess.run(['cc','-std=c11','-O1','-fsanitize=address,undefined','-fno-pie','-no-pie',str(v/'ota-relay.c'),'-o',str(v/'ota-relay')],check=True)
subprocess.run([str(v/'ota-relay')],check=True)
