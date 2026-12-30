"""Compile the pinned Zephyr transfer pool and CDC startup path. Fake IRQ, scheduler and USB hardware only.
Usage: python3 usb_capacity.py <zephyr-dir> <old-build-directory> ... <fixed-build-directory>
"""
import re,sys,tempfile,subprocess,os
from pathlib import Path
base=Path(sys.argv[1])/'subsys/usb/device'
transfer=(base/'usb_transfer.c').read_text()
cdc=(base/'class/cdc_acm.c').read_text()
def part(s,start,end):
 i=s.index(start)
 return s[i:s.index(end,i)]
body=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define LOG_DBG(...)
#define LOG_INF(...)
#define LOG_ERR(...)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*a))
#define CONTAINER_OF(p,t,f) ((t*)((char*)(p)-offsetof(t,f)))
#define K_NO_WAIT 0
#define USB_TRANS_READ (1u<<0)
#define USB_TRANS_WRITE (1u<<1)
#define USB_TRANS_NO_ZLP (1u<<2)
struct k_work { int queued; };
struct k_sem { int free; };
typedef void (*usb_transfer_callback)(uint8_t,int,void*);
static int k_sem_take(struct k_sem *s,int wait){if (!s->free) return -1;s->free=0;return 0;}
static void k_sem_give(struct k_sem *s){assert(!s->free);s->free=1;}
static int irq_lock(void){return 0;}
static void irq_unlock(int key){}
static int k_is_in_isr(void){return 0;}
static int USB_WORK_Q;
static void k_work_submit_to_queue(int *q,struct k_work *w){w->queued=1;}
static int usb_dc_ep_mps(uint8_t ep){return 64;}
static int usb_dc_ep_read_continue(uint8_t ep){return 0;}
static int usb_write(uint8_t ep,void *data,size_t n,uint32_t *count){*count=n;return 0;}
static uint32_t host_bytes,received;
static int usb_dc_ep_read_wait(uint8_t ep,void *buf,size_t n,uint32_t *count){
 assert(n>=host_bytes);memset(buf,0x61,host_bytes);*count=host_bytes;return 0;}
''' +part(transfer,'struct usb_transfer_data {','void usb_transfer_ep_callback')+part(transfer,'int usb_transfer(uint8_t ep,','void usb_cancel_transfer')+r'''
struct cdc_acm_dev_data_t {bool configured,tx_ready,rx_ready,rx_irq_ena,rx_paused;int cb,rx_ringbuf;
 uint8_t rx_buf[64];struct k_work cb_work;};
static size_t ring_buf_put(int ring,uint8_t *p,int n){received+=n;return n;}
static size_t ring_buf_space_get(int ring){return 1024;}
static void cdc_acm_write_cb(uint8_t ep,int size,void *priv){((struct cdc_acm_dev_data_t*)priv)->tx_ready=true;}
static int result[256];
static int record(uint8_t ep,uint8_t *b,size_t n,unsigned flags,usb_transfer_callback cb,void *p){
 return result[ep]=usb_transfer(ep,b,n,flags,cb,p);}
#define usb_transfer record
#define ACM_OUT_EP_IDX 0
#define ACM_IN_EP_IDX 1
#define USB_DC_CONFIGURED 1
''' + part(cdc,'static void cdc_acm_read_cb(uint8_t ep, int size, void *priv)\n{','\n/**')+r'''
static void init(struct cdc_acm_dev_data_t *dev_data,int id) {
 struct cfg_t {struct {uint8_t ep_addr;} endpoint[2];} obj={{{id},{id|128}}},*cfg=&obj;
 switch(USB_DC_CONFIGURED){
''' + part(cdc,'case USB_DC_CONFIGURED:', 'case USB_DC_DISCONNECTED:')+r'''
 }
}
int main(void){
 struct cdc_acm_dev_data_t ports[3]={0};
 for(size_t i=0;i<ARRAY_SIZE(ut_data);i++)k_sem_give(&ut_data[i].sem);
 for(int id=1;id<=3;id++)init(&ports[id-1],id);
 for(int i=1;i<=2;i++)assert(usb_transfer_is_busy(i)&&usb_transfer_is_busy(128+i));
 printf("Studio OUT=%d IN=%d ",result[3],result[131]);
 if(ARRAY_SIZE(ut_data)==4){
  assert(result[3]==-ENOMEM && result[131]==-ENOMEM);
  assert(!usb_transfer_is_busy(3)&&!usb_transfer_is_busy(131));
  puts("PASS prior fault reproduced (-ENOMEM x2)");return 0;
 }
 assert(result[3]==0 && result[131]==0);
 for(int id=1;id<=3;id++){
  assert(usb_transfer_is_busy(id)&&usb_transfer_is_busy(128+id));
  usb_transfer_work(&usb_ep_get_transfer(128+id)->work);
  assert(usb_transfer_is_busy(128+id)); // no host poll yet
 }
 usb_transfer_work(&usb_ep_get_transfer(131)->work); // only Studio gets polled
 assert(ports[2].tx_ready&&!ports[0].tx_ready&&!ports[1].tx_ready);
 for(int n=1;n<=64;n++){
  host_bytes=n;
  usb_transfer_work(&usb_ep_get_transfer(3)->work);
  assert(usb_transfer_is_busy(3)); // OUT rearmed
  uint8_t data[64]={0};
  assert(!usb_transfer(131,data,n,USB_TRANS_WRITE,cdc_acm_write_cb,&ports[2]));
  for(int k=0;k<3&&usb_transfer_is_busy(131);k++)usb_transfer_work(&usb_ep_get_transfer(131)->work);
  assert(!usb_transfer_is_busy(131));
 }
 assert(received==2080 && usb_transfer_is_busy(129)&&usb_transfer_is_busy(130));
 puts("PASS Studio-only poll, rearmed 64 OUT/IN exchanges including full packets");return 0;
}
'''
with tempfile.TemporaryDirectory() as t:
 c=Path(t)/'capacity.c';c.write_text(body)
 for b in map(Path,sys.argv[2:]):
  release=int((b/'source/studio_release.txt').read_text())
  for role in ('work','home'):
   z=b/'workspace'/f'plus-build-{role}'/'zephyr'
   dt=(z/'include/generated/zephyr/devicetree_generated.h').read_text()
   ports=dict(re.findall(r'^#define DT_N_INST_(\d+)_zephyr_cdc_acm_uart\s+(\w+)',dt,re.M))
   chosen=re.search(r'^#define DT_CHOSEN_zmk_studio_rpc_uart\s+(\w+)',dt,re.M)[1]
   assert len(ports)==3 and ports['2']==chosen
   link=(z/'zmk.map').read_text()
   order=re.findall(r'\._usb_cfg_data.static.cdc_acm_config_(\d+)_',link)
   assert order==['0','1','2'],order
   slots=int(re.search(r'CONFIG_USB_MAX_NUM_TRANSFERS=(\d+)',(z/'.config').read_text())[1])
   size=int(re.search(r'\.bss.ut_data\s+0x\w+\s+(0x\w+)',link)[1],16)
   assert slots==(6 if release>=25 else 4) and size==72*slots
   print(f'R{release} {role} 3 CDC Studio=#3 slots={slots} pool={size}B',end=' ',flush=True)
   binary=Path(t)/'run'
   subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Werror',f'-DCONFIG_USB_MAX_NUM_TRANSFERS={slots}',str(c),'-o',str(binary)],check=True)
   subprocess.run([str(binary)],check=True)

