"""Compile the production HID queue against pinned ZMK report definitions.
Only the USB driver, scheduling, locks and Game overlay are stubbed. Compare
each emitted report with the R26 queue on identical, deterministic traces.
"""
import hashlib,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
header=Path('/deps/zmk/app/include/zmk/hid.h').read_text()
# Boot typedef through mouse report. Close CONFIG_ZMK_POINTING locally.
types=header[header.index('#if IS_ENABLED(CONFIG_ZMK_USB_BOOT)',header.index('HID_END_COLLECTION,\n#endif // IS_ENABLED(CONFIG_ZMK_POINTING)\n};')):header.index('#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)',header.index('struct zmk_hid_mouse_report {'))]+'\n#endif\n'
pre=r"""
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <assert.h>
#define IS_ENABLED(n) (n)
#define CONFIG_ZMK_POINTING 1
#define CONFIG_ZMK_HID_KEYBOARD_REPORT_SIZE 6
#define CONFIG_ZMK_HID_CONSUMER_REPORT_SIZE 6
#define CONFIG_ZMK_HID_CONSUMER_REPORT_USAGES_FULL 1
#define ZMK_HID_KEYBOARD_NKRO_MAX_USAGE 151
#define DIV_ROUND_UP(a,b) (((a)+(b)-1)/(b))
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
typedef uint8_t zmk_mod_flags_t;
typedef uint8_t zmk_mouse_button_flags_t;
enum usb_dc_status_code {USB_DC_RESET,USB_DC_DISCONNECTED,USB_DC_ERROR,USB_DC_UNKNOWN,USB_DC_CONFIGURED,USB_DC_SUSPEND,USB_DC_RESUME};
#define ARG_UNUSED(x) (void)(x)
#define K_NO_WAIT 0
#define K_MSEC(x) (x)
#define K_THREAD_STACK_DEFINE(n,z) static char n[z]
#define K_WORK_DELAYABLE_DEFINE(n,fn) static int n
#define HID_PROTOCOL_BOOT 0
struct k_work_q {int dummy;};
struct k_work {int dummy;};
struct k_spinlock {int held;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *l){assert(!l->held);return ++l->held;}
static void k_spin_unlock(struct k_spinlock *l,int v){assert(v==1 && l->held==v);--l->held;}
static int wakes,busy,driver_calls,disconnect,overlay,hid_protocol=1,hid_dev;
static void usb_wakeup_request(void){wakes++;}
static void k_work_reschedule_for_queue(struct k_work_q *q,int *w,int n){assert(n==0||n==1||n==4);}
static int hid_int_ep_write(int d,const uint8_t *data,int len,void *unused);
"""
stub=r"""
static struct zmk_hid_keyboard_report kb;
static struct zmk_hid_keyboard_report *zmk_hid_get_keyboard_report(void){return &kb;}
void lism_game_overlay(uint8_t *keys,size_t n){assert(n);keys[0]|=overlay;}
"""
test=r"""
static uint8_t copied[64];static int ncopy;
static int hid_int_ep_write(int d,const uint8_t *data,int len,void *unused){
    assert(!usb_queue_lock.held && len>0 && len<=64 && lism_usb_dma_current(data));
    if(busy)return -EAGAIN;
    if(disconnect){
        disconnect=0;lism_usb_transport_status(USB_DC_DISCONNECTED,NULL);
        assert(!lism_usb_dma_current(data));
        assert(!lism_usb_prepare_dma(data,len,copied,64));
        lism_usb_transport_status(USB_DC_CONFIGURED,NULL);
        kb.body.keys[0]=44;
        assert(!zmk_usb_hid_send_report((const uint8_t *)&kb,sizeof(kb),0));
        return 0;
    }
    assert(!lism_usb_prepare_dma(data,len,copied,len-1));
    assert(lism_usb_prepare_dma(data,len,copied,sizeof(copied))==copied);
    assert(!memcmp(copied,data,len));driver_calls++;ncopy=len;
    fputc(len,stdout);assert(fwrite(copied,1,len,stdout)==(unsigned)len);return 0;
}
static void append(const void *p,size_t len,int kind){assert(zmk_usb_hid_send_report(p,len,kind)==0);}
static void send(const void *p,int n){
    unsigned count=usb_count;assert(count);
    usb_snapshot_send(NULL);assert(usb_count+1==count && ncopy==n && !memcmp(copied,p,n));
}
int main(void){
    struct zmk_hid_consumer_report con={.report_id=2};
    struct zmk_hid_mouse_report mo={.report_id=3};
    kb.report_id=1;
    assert(USB_QUEUE_DEPTH==64 && sizeof(usb_submit)==64 && sizeof(con)==13 && sizeof(mo)==10);
    if(!PRIOR){
        assert(sizeof(struct usb_snapshot)==(CONFIG_ZMK_HID_REPORT_TYPE_NKRO?36:24));
        uint8_t bad[65]={0};
        assert(zmk_usb_hid_send_report(bad,65,1)==-EINVAL);
        assert(zmk_usb_hid_send_report(bad,sizeof(mo)-1,2)==-EINVAL);
        assert(zmk_usb_hid_send_report(bad,0,0)==-EINVAL);
    }
    assert(zmk_usb_hid_send_report((void *)&kb,sizeof(kb),0)==-ENODEV);
    usb_queue_ready=true;lism_usb_transport_status(USB_DC_CONFIGURED,NULL);
    overlay=4;append(&kb,sizeof(kb),0);kb.body.keys[0]=4;send(&kb,sizeof(kb));overlay=0;
    for(int i=0;i<64;i++){con.body.keys[0]=i;append(&con,sizeof(con),1);}
    assert(usb_count==64);busy=1;usb_snapshot_send(NULL);assert(usb_count==64);busy=0;
    lism_usb_transport_status(USB_DC_SUSPEND,NULL);usb_snapshot_send(NULL);assert(usb_count==64 && wakes==1);
    lism_usb_transport_status(USB_DC_RESUME,NULL);
    for(int i=0;i<64;i++){con.body.keys[0]=i;send(&con,sizeof(con));}
    for(int i=0;i<10000;i++){
        kb.body.keys[0]=(i&1)?0:20;kb.body.modifiers=(i&1)?0:2;
        con.body.keys[5]=(i&1)?0:0xabcd;
        mo.body.buttons=i&1;mo.body.d_x=i;mo.body.d_y=-i;mo.body.d_scroll_y=i-400;mo.body.d_scroll_x=45;
        append(&kb,sizeof(kb),0);append(&mo,sizeof(mo),2);append(&con,sizeof(con),1);
        send(&kb,sizeof(kb));send(&mo,sizeof(mo));send(&con,sizeof(con));
    }
    for(int i=0;i<65;i++){kb.body.keys[0]=i;append(&kb,sizeof(kb),0);}
    assert(usb_count==6);
    struct zmk_hid_keyboard_report k0={.report_id=1};
    struct zmk_hid_consumer_report c0={.report_id=2};
    struct zmk_hid_mouse_report m0={.report_id=3};
    send(&k0,sizeof(k0));send(&c0,sizeof(c0));send(&m0,sizeof(m0));
    send(&kb,sizeof(kb));send(&con,sizeof(con));m0.body.buttons=mo.body.buttons;send(&m0,sizeof(m0));
    append(&kb,sizeof(kb),0);disconnect=1;usb_snapshot_send(NULL);
    assert(usb_count==1 && kb.body.keys[0]==44);send(&kb,sizeof(kb));
    append(&kb,sizeof(kb),0);lism_usb_protocol_changed();assert(!usb_count);
#if CONFIG_ZMK_USB_BOOT
    hid_protocol=HID_PROTOCOL_BOOT;
    zmk_hid_boot_report_t boot={0},zero={0};
    for(int i=0;i<65;i++){boot.keys[0]=i;boot.modifiers=2;append(&boot,sizeof(boot),0);}
    assert(usb_count==2);send(&zero,sizeof(zero));send(&boot,sizeof(boot));
#endif
    assert(!usb_count && !usb_queue_lock.held && driver_calls>=30072);
}
"""
with tempfile.TemporaryDirectory() as d:
    for nkro,boot in [(0,0),(0,1),(1,1)]:
        traces=[]
        for prior,path in [(1,root/'tests/fixtures/usb_queue_r26.inc'),(0,root/'source/src/ble_route/usb_queue.inc')]:
            f=Path(d)/'q.c';exe=Path(d)/'q'
            f.write_text(pre+types+stub+path.read_text()+test)
            subprocess.run(['cc','-std=c11','-O2','-fno-pie','-no-pie','-fsanitize=address,undefined',
                '-DPRIOR='+str(prior),'-DCONFIG_ZMK_USB_BOOT='+str(boot),
                '-DCONFIG_ZMK_HID_REPORT_TYPE_NKRO='+str(nkro),'-DCONFIG_ZMK_HID_REPORT_TYPE_HKRO='+str(1-nkro),
                '-I'+str(root/'source/src'),str(f),'-o',str(exe)],check=True)
            traces.append(subprocess.check_output([str(exe)]))
        assert traces[0]==traces[1]
        print('PASS identical R26/R27 HID traces, NKRO=%d boot=%d, 10000 mixed cycles, full FIFO, retry, recovery, stale DMA'% (nkro,boot),hashlib.sha256(traces[0]).hexdigest()[:16])
