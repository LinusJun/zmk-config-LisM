"""Exercise production relock functions with deterministic ISR/work interleavings."""
from pathlib import Path
import sys,subprocess
r=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(r/'source/tools'))
from source_util import function as extract
def function(s,n):
    # Do not confuse a multiline call in usb_begin with the actual definition.
    if n=='lism_studio_request_current':s=s[s.index('bool lism_studio_request_current(void)'):]
    return extract(s,n)
s=(r/'source/src/studio/config.c').read_text()
functions='\n'.join(function(s,n) for n in ['request_relock','lism_studio_transport_changed','lism_studio_transport_epoch','lism_studio_request_epoch','lism_studio_request_current','relock_worker','authorized'])
pre=r'''
static unsigned stream_resets;
void lism_stream_lost(void){stream_resets++;}
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#define ARG_UNUSED(x) (void)(x)
#define K_NO_WAIT 0
#define K_MSEC(x) (x)
#define ZMK_STUDIO_CORE_LOCK_STATE_LOCKED 0
#define ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED 1
struct k_work {int unused;};
static int relock_work,scheduled,core_state=1,interleave;
static uint32_t epoch=1,request_epoch=1;
static bool relock_pending;
static unsigned irq_depth;
static unsigned irq_lock(void){return irq_depth++;}
static void irq_unlock(unsigned key){assert(irq_depth==key+1);irq_depth=key;}
static int k_work_reschedule(int *work,int when){(void)work;(void)when;scheduled++;return 0;}
void lism_studio_transport_changed(void);
static int zmk_studio_core_get_lock_state(void){return core_state;}
static void zmk_studio_core_lock(void){core_state=0;if(interleave==1){interleave=0;lism_studio_transport_changed();}else if(interleave==2){interleave=0;core_state=1;}}
'''
main=r'''
int main(void){
 assert(authorized());
 lism_studio_transport_changed();request_epoch=epoch;assert(!authorized());assert(core_state==1);
 relock_worker(NULL);assert(!relock_pending&&core_state==0&&!authorized());
 core_state=1;assert(authorized());
 request_relock();assert(!authorized());relock_worker(NULL);core_state=1;assert(authorized());
 lism_studio_transport_changed();request_epoch=epoch;interleave=1;int before=scheduled;
 relock_worker(NULL);assert(relock_pending&&scheduled>before&&!authorized());
 relock_worker(NULL);request_epoch=epoch;core_state=1;assert(authorized());
 lism_studio_transport_changed();request_epoch=epoch;interleave=2;
 relock_worker(NULL);assert(relock_pending&&!authorized());relock_worker(NULL);assert(!relock_pending&&core_state==0);
 core_state=1;assert(authorized());request_epoch--;assert(!authorized());assert(!irq_depth);
 puts("PASS production authorization: DTR close/open, new request before relock, repeated boundary, unlock race, stale request");
}
'''
p=r/'verification/relock_test.c';p.write_text(pre+functions+main)
out=r/'verification/relock_test'
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p),'-o',str(out)],check=True)
subprocess.run([str(out)],check=True)
