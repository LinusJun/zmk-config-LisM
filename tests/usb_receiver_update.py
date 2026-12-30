"""Compile the production USB, epoch, authorization and OTA dispatch paths.
The host mocks only downstream flash/relay operations, scheduling and hardware.
The signed image verifier and flash state machine are tested by ota_host.py.
Optional argument is the R27 firmware root to check the first migration.
"""
import sys, subprocess
from pathlib import Path
import usb_transport as t
root=t.root
extra=r'''
#include <errno.h>
static bool boot_reserved,editing,saving,save_failed,undo,streaming,not_idle,drop_line;
static int init_error,config_lock;
static struct {struct {int id;} tap;} motion;
#define K_FOREVER -1
#define OTA_ROLE TEST_ROLE
#define OTA_PREFIX 10
#define OTA_MAX (OTA_PREFIX + 256)
#define OTA_REPLY 16
enum ota_op { OTA_PROBE, OTA_BEGIN, OTA_DATA, OTA_CHECK, OTA_APPLY, OTA_ABORT, OTA_ID };
static uint32_t sys_get_le32(const void *p){uint32_t x;memcpy(&x,p,sizeof(x));return x;}
static void k_mutex_lock(int *l,int w){assert(!*l); *l=1;}
static void k_mutex_unlock(int *l){assert(*l); *l=0;}
static void request_relock(void){relock_pending=true;}
static void edit_end(void){editing=false;}
static void edit_reap(void){}
static bool quiescent(void){return !not_idle;}
bool lism_stream_session_busy(void){if(drop_line)dtr=false;return streaming;}
static bool lism_ota_installing(void){return false;}
static unsigned local,relay,apply;
static int lism_ota_local(const uint8_t *q,size_t n,uint8_t *out){
    assert(q[0]==OTA_ROLE && config_lock);local++;
    if(q[1]==OTA_PROBE)sys_put_le32(77,out+4);
    if(q[1]==OTA_APPLY)apply++;
    return 0;
}
static int lism_ota_rpc(const uint8_t *q,size_t n,uint8_t *out){
    assert(!config_lock && q[0]!=OTA_ROLE && core);relay++;return 0;
}
'''
test=r'''
static uint8_t q[OTA_MAX+1],out[32];
static size_t rlen;
static int cmd(unsigned op,unsigned offset,size_t n){
    int result=lism_studio_command(op,33,17,offset,0,q,n,out,&rlen);
    assert(!config_lock && !nesting);
    return result;
}
static void connect_usb(void){
    selected=true;dtr=true;rate=230400;monitor_line(NULL);request_epoch=epoch;
    assert(cmd(10,USB_CONFIG_V1,0)==0 && rlen==4 && !memcmp(out,"USB1",4));
    relock_worker(NULL);assert(!core && lism_studio_usb_granted());
}
static int request(int fn){
    q[1]=fn;return cmd(16,USB_CONFIG_V1,OTA_PREFIX);
}
int main(void){
    q[0]=OTA_ROLE;
    assert(request(OTA_ID)==-EACCES);
    connect_usb();
    assert(cmd(14,0,0)==-EACCES);
    assert(cmd(16,0,10)==-EACCES);
#if LEGACY
    assert(request(OTA_ID)==-EACCES && !local && !relay);
    core=1;assert(!request(OTA_ID) && local==1);
    printf("PASS R27 role %d still requires initial physical unlock and accepts tagged identity afterwards\n",OTA_ROLE);
#else
    assert(!request(OTA_ID) && !core && rlen==OTA_REPLY);
    assert(cmd(16,USB_CONFIG_V1,0)==-EINVAL);
    assert(cmd(16,USB_CONFIG_V1,OTA_MAX+1)==-EINVAL);
    unsigned reads=local;
    for(int i=1;i<=6;i++)if(i!=OTA_ROLE){
        q[0]=i;assert(request(OTA_PROBE)==-EACCES);
    }
    assert(!relay && local==reads);
    q[0]=OTA_ROLE;
    assert(request(OTA_BEGIN)==-ESTALE);
    assert(!request(OTA_PROBE));sys_put_le32(77,q+2);
    assert(!request(OTA_BEGIN));assert(!request(OTA_DATA));
    sys_put_le32(78,q+2);assert(request(OTA_DATA)==-ESTALE);
    sys_put_le32(77,q+2);
    assert(!request(OTA_ABORT));assert(request(OTA_DATA)==-ESTALE);
    assert(!request(OTA_PROBE));connect_usb();assert(request(OTA_APPLY)==-ESTALE);
    assert(!request(OTA_PROBE));dtr=false;assert(request(OTA_APPLY)==-EACCES);
    monitor_line(NULL);connect_usb();assert(request(OTA_APPLY)==-ESTALE);
    assert(!request(OTA_PROBE));now+=600000;assert(request(OTA_APPLY)==-EACCES);
    connect_usb();assert(!request(OTA_PROBE));request_epoch--;assert(request(OTA_DATA)==-EACCES);
    request_epoch=epoch;rate=115200;assert(request(OTA_DATA)==-EACCES);
    rate=230400;drop_line=true;assert(request(OTA_APPLY)==-EACCES && !apply);drop_line=false;
    selected=false;opened=false;lism_rpc_session_reset();request_epoch=epoch;relock_worker(NULL);
    assert(!authorized());assert(request(OTA_ID)==-EACCES);assert(cmd(16,0,10)==-EACCES);
    core=1;assert(request(OTA_ID)==-EACCES);assert(!cmd(16,0,10));
    q[0]=4;assert(!cmd(16,0,10) && relay==1);
    connect_usb();q[0]=OTA_ROLE;
    assert(!request(OTA_PROBE));assert(!request(OTA_BEGIN));
    assert(!request(OTA_DATA));assert(!request(OTA_CHECK));
    editing=true;assert(request(OTA_APPLY)==-EBUSY);editing=false;
    saving=true;assert(request(OTA_APPLY)==-EBUSY);saving=false;
    save_failed=true;assert(request(OTA_APPLY)==-EBUSY);save_failed=false;
    undo=true;assert(request(OTA_APPLY)==-EBUSY);undo=false;
    streaming=true;assert(request(OTA_APPLY)==-EALREADY);streaming=false;
    not_idle=true;assert(request(OTA_APPLY)==-EBUSY);not_idle=false;
    assert(!core && !apply && !request(OTA_APPLY) && boot_reserved && apply==1);
    assert(request(OTA_APPLY)==-EBUSY && apply==1 && !core);
    printf("PASS R28 role %d locked local USB, scoped grant, no relay, DTR, stale nonce, BLE lock, dirty, busy, one APPLY\n",OTA_ROLE);
#endif
}
'''
for legacy in ([0,1] if len(sys.argv)>1 else [0]):
    cfg=(Path(sys.argv[1])/'source/src/studio/config.c').read_text() if legacy else t.cfg
    if legacy:assert (Path(sys.argv[1])/'source/studio_release.txt').read_text().strip()=='27'
    command=cfg[cfg.index('int lism_studio_command('):cfg.index('    if(op==31 || op==32)')]
    # Preserve the real parser, grant checks and both dispatch paths.
    command+='    rc=-ENOTSUP; done: k_mutex_unlock(&config_lock);return rc; }\n'
    funcs=[t.function(cfg,'lism_studio_transport_changed'),
           t.function(cfg[cfg.index('bool lism_studio_request_current(void)'):],'lism_studio_request_current'),
           *t.funcs[2:7],*(t.function(cfg,n) for n in ('lism_studio_usb_granted','usb_begin','authorized','relock_worker'))]
    src=t.preamble+extra+cfg[cfg.index('#define USB_CONFIG_V1'):cfg.index('bool lism_studio_usb_granted(')]+'\n'.join(funcs)
    if not legacy:src+='\n'+t.function(cfg,'usb_ota_access')
    src+='\n'+command+test
    file=t.out/f'usb-ota-{legacy}.c'
    file.write_text(src)
    for role in (1,2):
        exe=file.with_suffix('')
        subprocess.run(['cc','-std=c11','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined',
          '-Werror=implicit-function-declaration',f'-DTEST_ROLE={role}',f'-DLEGACY={legacy}',str(file),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
