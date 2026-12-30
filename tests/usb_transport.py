"""Test the real MCU gate and monitor with simulated CDC/DTR/endpoint signals."""
import re,sys,subprocess
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
for role in ['home','work']:
    compiled=root/f'workspace/plus-build-{role}/zephyr'
    dt=(compiled/'include/generated/zephyr/devicetree_generated.h').read_text()
    assert re.search(r'DT_N_INST_2_zephyr_cdc_acm_uart\s+DT_\w+_snippet_studio_rpc_usb_uart\b',dt)
    script=(compiled/'zmk.map').read_text().split('__usb_descriptor_start = .')[-1].split('__usb_descriptor_end = .')[0]
    descriptors=re.findall(r'\.usb\.descriptor_primary\.1\.(\d+)\s+\w+\s+\w+ (.*)',script)
    assert [(x,'cdc' if 'cdc_acm.c.obj' in y else 'hid' if '/hid/' in y else 'other') for x,y in descriptors]==[
         ('0','cdc'),('0','hid'),('1','cdc'),('2','cdc')],descriptors
    conf=(compiled/'.config').read_text()
    for field in ('USB_DEVICE_VID=0x1D50','USB_DEVICE_PID=0x615E','USB_DEVICE_PRODUCT="LisM"','ZMK_STUDIO_LOCKING=y','ZMK_STUDIO_LOCK_IDLE_TIMEOUT_SEC=600','CDC_ACM_BULK_EP_MPS=64'):
        assert 'CONFIG_'+field+'\n' in conf
    print('PASS linked descriptors',role,'Studio CDC #2 pair 5/6, keyboard HID separate')
source=root/'source/src/studio'
cfg=(source/'config.c').read_text()
uart=(source/'uart.c').read_text()
preamble=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define CONFIG_SHIELD_LISM_DONGLE 1
#define CONFIG_ZMK_STUDIO_LOCK_IDLE_TIMEOUT_SEC 600
#define UART_LINE_CTRL_DTR 1
#define UART_LINE_CTRL_BAUD_RATE 2
#define K_MSEC(x) (x)
#define K_NO_WAIT 0
#define ARG_UNUSED(x) (void)(x)
#define ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED 1
#define ZMK_STUDIO_CORE_LOCK_STATE_LOCKED 0
struct k_work { int n; };
static bool selected,opened,priority,ready=true,dtr,io_error,relock_pending;
static int rate,refreshes,monitor,relock_work,core;
static uint32_t epoch=1,request_epoch=1;
static struct { uint32_t boot_id, active_revision; } status={33,17};
static int64_t now;
static unsigned nesting,lost;
static unsigned irq_lock(void){return nesting++;}
static void irq_unlock(unsigned key){assert(nesting==key+1);nesting--;}
/* The CDC monitor and RPC reset can already hold an outer interrupt lock.
 * Model the short nested critical section, and check full unwind on exit. */
void lism_stream_lost(void){unsigned key=irq_lock();lost++;irq_unlock(key);}
static void sys_put_le32(uint32_t word,void *p){memcpy(p,&word,4);}
static int64_t k_uptime_get(void){return now;}
static int uart_dev;
static int uart_line_ctrl_get(int dev,int ctrl,uint32_t *out){*out=ctrl==1?dtr:rate;return io_error?-1:0;}
static bool zmk_usb_is_hid_ready(void){return ready;}
static bool device_is_ready(int dev){return true;}
static void k_work_reschedule(int *w,int t){*w=t;}
static void zmk_studio_core_lock(void){core=0;}
static int zmk_studio_core_get_lock_state(void){return core;}
static void lism_usb_refresh_transport(void){refreshes++;}
'''
funcs=[function(cfg,'lism_studio_transport_changed'),
       function(cfg[cfg.index('bool lism_studio_request_current(void)'):],'lism_studio_request_current'),
       'static void lism_rpc_session_reset(void){lism_studio_transport_changed();}']
funcs.extend(function(uart,n) for n in ('lism_usb_requested','lism_usb_live','refresh_line','monitor_line'))
funcs.extend(function(cfg,n) for n in ('lism_studio_usb_granted','usb_begin','authorized','relock_worker'))
tests=r'''
static size_t begin(uint32_t boot,uint32_t rev){
    uint8_t wire[4]={0};size_t n=0;
    usb_begin(USB_CONFIG_V1,boot,rev,0,wire,&n);
    if(n)assert(n==4 && !memcmp(wire,"USB1",4));
    return n;
}
int main(void){
    rate=230400;
    assert(!lism_usb_requested()&&!begin(33,17));
    dtr=true;monitor_line(NULL);
    assert(refreshes==1 && !opened && !begin(33,17)); // GATT
    selected=true;monitor_line(NULL);assert(opened && !authorized());
    assert(!begin(33,17)); // request from earlier transport
    request_epoch=epoch;
    assert(!begin(31,17)&&!begin(33,18)&&!authorized());
    assert(begin(33,17)==4 && authorized() && !core);
    relock_worker(NULL);assert(!core && authorized()); // no global unlock
    now=599999;assert(authorized());now=600000;assert(!authorized());
    assert(begin(33,17)==4);
    dtr=false;assert(!authorized());monitor_line(NULL);assert(!opened && refreshes==2);
    dtr=true;monitor_line(NULL);request_epoch=epoch;assert(!authorized());
    rate=115200;assert(!begin(33,17));monitor_line(NULL);assert(refreshes==4);
    rate=230400;assert(begin(33,17)==4);
    ready=false;assert(!authorized());monitor_line(NULL);
    ready=true;monitor_line(NULL);request_epoch=epoch;
    io_error=true;assert(!begin(33,17));io_error=false;
    assert(begin(33,17)==4);selected=false;assert(!authorized());
    lism_rpc_session_reset();request_epoch=epoch;assert(!authorized());
    relock_worker(NULL);assert(!authorized());core=1;assert(authorized() && !lism_studio_usb_granted());
    assert(!nesting && lost>0);puts("PASS physical CDC state simulation: DTR, rate, transport selection, stale frames, 600s expiry, BLE lock, unplug, reopen and I/O error");
}
'''
out=root/'verification'
test=out/'usb_transport.c'
test.write_text(preamble+cfg[cfg.index('#define USB_CONFIG_V1'):cfg.index('bool lism_studio_usb_granted(')]+'\n'.join(funcs)+tests)
subprocess.run(['cc','-Wall','-Werror','-O2','-std=c11',str(test),'-o',str(out/'usb_transport')],check=True)
subprocess.run([str(out/'usb_transport')],check=True)
