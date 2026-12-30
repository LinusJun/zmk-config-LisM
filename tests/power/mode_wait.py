from pathlib import Path
import sys,subprocess
root=Path(__file__).resolve().parents[2];sys.path.insert(0,str(root/'source/tools'))
from source_util import function
src=(root/'source/src/ble_route/mode.c').read_text();fn=function(src,'mode_work_fn')
pre=r'''
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define ARG_UNUSED(x) (void)(x)
#define K_FOREVER 0
#define K_MSEC(x) (x)
#define LOG_INF(...) ((void)0)
struct k_work {int n;};static struct k_work mode_work;
static bool ready=true,closing,changing,disconnect_started;
static uint8_t mode,target=1;static int target_profile=-1;static int64_t closed_at,now;
static unsigned physical[1]={1},rescheduled,closed,wakes,saved;static int route_lock;
static int64_t k_uptime_get(void){return now;}
static bool any(const unsigned *p){return *p;}
static void k_mutex_lock(int *m,int t){(void)m;(void)t;}
static void k_mutex_unlock(int *m){(void)m;}
static void k_work_reschedule(void *w,int t){(void)w;(void)t;rescheduled++;}
static void lism_ble_new_generation(void){}
static void lism_ble_service_purge(void){}
static void lism_ble_link_close_data(void){closed++;}
static bool lism_ble_link_data_closed(void){return true;}
static void settings_save_one(const char *k,const void *p,unsigned n){(void)k;(void)p;(void)n;saved++;}
static void lism_ble_link_wake(void){wakes++;}
'''
main=r'''
int main(void){now=10000;mode_work_fn(NULL);assert(target==1 && mode==0 && !closing && rescheduled==1 && !saved);
 now=120000;mode_work_fn(NULL);assert(target==1 && mode==0 && !closing && !closed);
 physical[0]=0;mode_work_fn(NULL);assert(mode==1 && !changing && !closing && closed==1 && saved==1 && wakes==1);
 puts("PASS actual left mode worker: 120-second hold preserves accepted target; release completes transition");}
'''
f=root/'verification/mode_wait.c';f.write_text(pre+fn+main);exe=root/'verification/mode_wait'
subprocess.run(['cc','-std=c11','-Wall','-Wextra',str(f),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
