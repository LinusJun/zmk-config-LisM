"""Host simulation for the exact firmware line parser and Studio update gate."""
import subprocess,sys,json,hashlib,re,struct
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
from verify_uf2_partition import verify
code=r'''
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include "web_update_gate.h"
#define CONFIG_SHIELD_LISM_R 1
#define K_NO_WAIT 0
#define ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED 1
static bool saving,editing,save_failed,ready=true,relock_pending,boot_reserved;
static bool held,transition,unlocked,direct=true;
static bool lism_ota_installing(void){return false;}
static int config_lock,active,saved,edit_epoch,epoch;
static int64_t lease_deadline;
static uint32_t now;
static struct update_gate gate;
static struct k_work {int unused;} dummy;
static bool accepted;
static const char identity[]="LISMFW1|xiao_ble|right|12|1234567890abcdef|27000|e4000|ble1|END";
static char command[32],output[288];
static size_t sent,total;
static int scheduled,pending,port,enter_dfu;
static struct {uint32_t DEVICEID[2];} ficr={{1234,5678}};
#define NRF_FICR (&ficr)
#define UPDATE_ROLE "right"
#define LISM_WEB_RELEASE 12
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define ARG_UNUSED(x) (void)(x)
#define UART_LINE_CTRL_DTR 2
#define K_MSEC(x) (x)
static unsigned serial_dtr=1,softdevice=0x123;
static int uart_line_ctrl_get(int p,int cmd,uint32_t*d){(void)p;(void)cmd;*d=serial_dtr;return 0;}
static uint32_t sys_rand32_get(void){return 0xdecafbad;}
static uint32_t sys_read16(unsigned addr){assert(addr==0x300c);return softdevice;}
static void uart_irq_tx_enable(int p){(void)p;}
static void k_work_reschedule(int*item,int ms){assert(item==&enter_dfu&&ms==400);scheduled++;}
static unsigned irq_lock(void){return 0;}
static void irq_unlock(unsigned k){(void)k;}
static int k_mutex_lock(int* p,int t){(void)t;return *p;}
static void k_mutex_unlock(int*p){(void)p;}
static bool lism_ble_direct(void){return direct;}
static bool lism_ble_coord_pending(void){return transition;}
static bool quiescent(void){return !held;}
static bool zmk_studio_core_get_lock_state(void){return unlocked;}
static uint32_t k_uptime_get_32(void){return now;}
static int64_t k_uptime_get(void){return now;}
static void edit_end(void){editing=false;}
'''
code+=function((root/'source/src/studio/config.c').read_text(),'edit_reap')+'\n'
code+=function((root/'source/src/studio/config.c').read_text(),'lism_update_permit')+'\n'
code+=function((root/'source/src/web_update.c').read_text(),'reply_work')+'\n'
code+=r'''
static void ask(const char *s){
  struct update_line line={0};unsigned count=0;sent=total=0;
  for(size_t i=0;s[i];i++)if(update_feed(&line,s[i],command))count++;
  assert(count==1);pending=1;output[0]=0;reply_work(&dummy);
  assert(strlen(output)==total);
}
int main(void){
  struct update_line l={0};char out[32];struct update_gate g={0};
  for(int i=0;i<80;i++)assert(!update_feed(&l,'x',out));
  assert(!update_feed(&l,'\n',out));
  assert(!update_feed(&l,0,out));assert(!update_feed(&l,'\n',out));
  for(unsigned i=0;i<256;++i)assert(!update_feed(&l,(unsigned char)i,out));
  g.challenge=0x12345678;g.issued=UINT32_MAX-2000;
  assert(update_consume(&g,"zfu1 boot 12345678",20));
  assert(!update_consume(&g,"zfu1 boot 12345678",21));
  assert(!strcmp(lism_update_permit(false),"locked"));
  direct=false; assert(!strcmp(lism_update_permit(false),"ready"));direct=true;
  unlocked=true;assert(!strcmp(lism_update_permit(false),"ready"));
  saving=true;assert(!strcmp(lism_update_permit(true),"busy"));saving=false;
  config_lock=1;assert(!strcmp(lism_update_permit(true),"busy"));config_lock=0;
  active=1;assert(!strcmp(lism_update_permit(true),"dirty"));active=0;
  save_failed=true;assert(!strcmp(lism_update_permit(true),"dirty"));save_failed=false;
  editing=true;lease_deadline=100;assert(!strcmp(lism_update_permit(true),"busy"));now=101;
  transition=true;assert(!strcmp(lism_update_permit(true),"busy"));transition=false;
  held=true;assert(!strcmp(lism_update_permit(true),"busy"));held=false;
  relock_pending=true;assert(!strcmp(lism_update_permit(true),"locked"));relock_pending=false;
  serial_dtr=0;ask("zfu1 info\n");assert(!total&&!gate.challenge);serial_dtr=1;
  ask("zfu1 info\r\n");assert(strstr(output,";state=ready;nonce=decafbad\r\n")&&strstr(output,identity));
  ask("zfu1 wipe decafbad\n");assert(!scheduled&&!gate.challenge);
  ask("zfu1 info\n");ask("zfu1 boot 01234567\n");ask("zfu1 boot decafbad\n");assert(!scheduled);
  ask("zfu1 info\n");now+=10000;ask("zfu1 boot decafbad\n");assert(!scheduled);
  ask("zfu1 info\n");softdevice=0xb6;ask("zfu1 boot decafbad\n");assert(!scheduled);softdevice=0x123;
  ask("zfu1 info\n");held=true;ask("zfu1 boot decafbad\n");assert(!scheduled);held=false;
  ask("zfu1 info\n");ask("zfu1 boot decafbad\n");assert(scheduled==1&&boot_reserved&&!strcmp(output,"zfu1 ok\r\n"));
  ask("zfu1 boot decafbad\n");assert(scheduled==1);
  puts("PASS USB protocol, one-use and timeout, DTR, wrong SD, no wipe, dirty, unlock, idle and reservation");
}
'''
v=root/'verification'
(v/'r12-window.c').write_text(code)
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(root/'source/src'),str(v/'r12-window.c'),'-o',str(v/'r12-window')],check=True)
subprocess.run([str(v/'r12-window')],check=True)
reports={}
release=(root/'source/studio_release.txt').read_text().strip()
for role in ['home','work','right','left','joystick','circlepad','reset']:
    build=json.loads((root/'artifacts'/f'{role}-build.json').read_text())
    p=root/'artifacts'/build['file'];reports[role]=verify(p)
    raw=p.read_bytes();assert hashlib.sha256(raw).hexdigest()==build['sha256']
    data=b''.join(raw[i+32:i+288] for i in range(0,len(raw),512))
    if role=='reset':
        assert b'LISMFW1|' not in data
        continue
    marker=f"LISMFW1|xiao_ble|{role}|{release}|{build['source_sha256'][:16]}|27000|e4000|ble1|END"
    assert marker.encode()+b'\0' in data and data.count(b'LISMFW1|')==1
    cfg=(root/'artifacts'/f'{role}.config').read_text()
    assert 'CONFIG_USB_CDC_ACM=y' in cfg and 'CONFIG_UART_LINE_CTRL=y' in cfg
    assert 'CONFIG_ZMK_SETTINGS_RESET_ON_START=y' not in cfg
    if role not in ('home','work'):assert 'CONFIG_ZMK_USB=y' not in cfg
    reports[role]['identity']=marker
(v/'web-update-targets.json').write_text(json.dumps(reports,indent=2)+'\n')
print('PASS 6 embedded identities, all application bounds, BLE-only halves, reset excluded')
