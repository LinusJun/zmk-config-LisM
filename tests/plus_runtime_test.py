"""Compile production C functions with deterministic Zephyr transport/time stubs."""
from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
d=root/'source/src/studio'
config=(d/'config.c').read_text()
seq=(d/'sequences.c').read_text()
plus=(d/'plus.c').read_text()
paw=(d/'paw.inc').read_text()
pre=r'''
#include "model.h"
#include "axis.h"
#include "motion.h"
static uint32_t epoch=1;
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <assert.h>
#define ARG_UNUSED(x) ((void)(x))
#define CONFIG_SHIELD_LISM_R 1
#define K_MSEC(x) (x)
#define K_SECONDS(x) (1000*(x))
#define K_NO_WAIT 0
#define MIN(x,y) ((x)<(y)?(x):(y))
#define INPUT_EV_REL 2
#define INPUT_REL_Z 2
#define DEVICE_DT_GET(x) (&sensor)
#define DEVICE_DT_NAME(x) "lism_tap"
#define ZMK_BEHAVIOR_OPAQUE 0
#define ZMK_TRANSPORT_BLE 2
#define CONTAINER_OF(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define k_work_delayable_from_work(p) ((struct k_work_delayable *)(p))
#define K_WORK_DELAYABLE_DEFINE(name,cb) struct k_work_delayable name
static unsigned irq_lock(void){return 0;}
static void irq_unlock(unsigned k){(void)k;}
struct k_work{int unused;};
struct k_work_delayable{struct k_work work; int delay;};
struct zmk_behavior_binding {const char *behavior_dev;uint32_t param1;};
struct zmk_behavior_binding_event {int position;};
struct input_event{int type,code;const void *dev;int32_t value;};
static uint32_t now;
static uint32_t k_uptime_get_32(void){return now;}
static int64_t k_uptime_get(void){return now;}
static int k_work_reschedule(struct k_work_delayable *w,int d){w->delay=d;return 1;}
static void k_work_cancel_delayable(struct k_work_delayable *w){w->delay=-1;}
static void k_work_init_delayable(struct k_work_delayable *w,void (*cb)(struct k_work *)){(void)cb;w->delay=-1;}
static bool down,idle=true,connected,direct=true,ready=true;
static int sensor,events,code,last,layer,profile,transport=2;
static void raise_zmk_keycode_state_changed_from_encoded(int c,bool d,int64_t t){
    (void)t;assert(d!=down);if(!d)assert(code==c);down=d;code=c;events++;
}
static bool owns(void){return direct;}
static bool lism_ble_direct(void){return direct;}
static bool lism_config_input_idle(void){return idle;}
static bool zmk_ble_active_profile_is_connected(void){return connected;}
static bool zmk_ble_active_profile_is_open(void){return false;}
static int zmk_ble_active_profile_index(void){return profile;}
static bool zmk_ble_profile_is_open(unsigned i){return i!=0&&i!=3;}
static int zmk_ble_prof_select(uint8_t i){profile=i;last++;return 0;}
static int zmk_endpoint_get_preferred_transport(void){return transport;}
static __attribute__((unused)) bool zmk_keymap_layer_active(int n){return n==layer;}
static __attribute__((unused)) uint8_t lism_wheel_mode(void){return layer>=2&&layer<=4?layer:0;}
static void lism_plus_activity(void){}
static struct lism_model active;
static const struct lism_extra *lism_settings=&active.extra;
static bool lism_studio_module_enabled(int i){return active.modules[i];}
static struct {int action;} command;
static struct lism_pointer_state pointer_state;
struct device {uint8_t regs[3];int fail;};
#define PAW32XX_CPI_X 0
#define PAW32XX_CPI_Y 1
#define PAW32XX_WRITE_PROTECT 2
#define WRITE_PROTECT_DISABLE 0x5a
#define WRITE_PROTECT_ENABLE 0
#define RES_MIN 608
#define RES_MAX 4826
#define RES_STEP 38
static bool device_is_ready(const struct device *dev){return !!dev;}
static int paw32xx_read_reg(const struct device *dev,int addr,uint8_t *v){*v=dev->regs[addr];return 0;}
typedef int (*settings_read_cb)(void*,void*,size_t);
static int read_len,stored_count,write_error;
static uint32_t flash;
static bool lism_studio_request_current(void){return true;}
static uint32_t sys_get_le32(const uint8_t *p){uint32_t value;memcpy(&value,p,4);return value;}
static void sys_put_le32(uint32_t w,uint8_t *p){memcpy(p,&w,4);}
static int fetch(void *arg,void *p,size_t n){memcpy(p,&flash,n);return read_len;}
static int settings_save_one(const char *path,const void *p,size_t n){
    assert(!strcmp(path,"lism_ball/v1")&&n==4);
    if(write_error)return -EIO;
    memcpy(&flash,p,4);stored_count++;return 0;
}
static int paw32xx_write_reg(const struct device *dev,int addr,uint8_t v){
    struct device *m=(struct device *)dev;
    if(m->fail==addr){m->fail=-1;return -EIO;}
    if(addr!=2)assert(m->regs[2]==0x5a);
    m->regs[addr]=v;return 0;
}
'''
body=seq[seq.index('struct runner {'):seq.index('static int changed(')]+function(seq,'invoke')+'\n'
body+=function(config,'lism_pointer_reset')+'\n'+function(config,'lism_studio_pointer_event')+'\n'
body+=function(config,'load_motion')+'\n'+function(config,'motion_command')+'\n'
body+=plus[plus.index('static bool startup, fallback;'):plus.index('static void peer_down(')]+paw
tests=r'''
int main(void){
    lism_model_init(&active,1);
    {
        size_t n=0;uint8_t reply[256];uint32_t setting=0x3cfffb; /* -5°, 60% */
        assert(motion.word==0);
        assert(!motion_command(24,setting,0,reply,&n)&&n==8&&sys_get_le32(reply+4)==setting);
        assert(!motion_command(24,setting,setting,reply,&n)&&stored_count==1);
        write_error=1;
        assert(motion_command(24,0,setting,reply,&n)==-EIO&&motion.word==setting&&flash==setting);
        write_error=0;motion_apply(0);read_len=4;
        assert(!load_motion("v1",4,fetch,NULL)&&motion.word==setting);
        assert(load_motion("v2",4,fetch,NULL)==-ENOENT&&motion.word==setting);
        read_len=2;assert(!load_motion("v1",4,fetch,NULL)&&!motion.word);
        read_len=4;flash=0xf000ffff;assert(!load_motion("v1",4,fetch,NULL)&&!motion.word);
        assert(!load_motion("v1",3,fetch,NULL)&&!motion.word);
        layer=4;assert(motion_command(25,0,1,reply,&n)==-EBUSY);layer=0;
        direct=false;assert(motion_command(25,0,1,reply,&n)==-ENOTSUP);direct=true;
        assert(!motion_command(25,0,1,reply,&n));
        struct input_event e={2,2,&sensor,0xfffb0007};
        assert(lism_studio_pointer_event(&e)&&e.value==(int32_t)0xfffb0007);
        assert(!motion_command(26,0,1,reply,&n)&&n==13&&sys_get_le32(reply+8)==0x0007fffb);
        lism_pointer_reset();assert(motion_command(26,0,1,reply,&n)==-ESTALE);
        assert(stored_count==1);
        puts("PASS motion boot, unsigned corruption, torn reads, failed save keeps active value, wear guard, capture dispatch, layer and route guards");
    }

    active.pointer_y_numerator=183;active.pointer_y_denominator=100;
    struct input_event ev={2,2,&sensor,0};
    int sx=0,sy=0;
    for(int i=0;i<100;i++){
        ev.value=0x10001;assert(lism_studio_pointer_event(&ev));
        sx+=(int16_t)(ev.value>>16);sy+=(int16_t)ev.value;
    }
    assert(sx==100&&sy==183);
    active.swap_xy=1;lism_pointer_reset();
    ev.value=0x0064fffc;assert(lism_studio_pointer_event(&ev));
    assert((int16_t)(ev.value>>16)==-4 && (int16_t)ev.value==183);
    active.swap_xy=0;active.pointer_y_numerator=active.pointer_y_denominator=1;
    motion_apply(90);ev.value=0x00640000;assert(lism_studio_pointer_event(&ev)&&ev.value==100);
    motion_apply((80u<<16));ev.value=0x000a0064;assert(lism_studio_pointer_event(&ev)&&ev.value==0x00020064);
    lism_pointer_reset();assert(!motion.curve.y && motion.word==(80u<<16));
    for(layer=2;layer<=4;layer++){ev.value=0x10064;assert(lism_studio_pointer_event(&ev)&&ev.value==0x10064);}
    layer=0;direct=false;assert(lism_studio_pointer_event(&ev)&&ev.value==0x10064);
    direct=true;ev.dev=NULL;assert(lism_studio_pointer_event(&ev)&&ev.value==0x10064);
    ev.dev=&sensor;active.modules[1]=0;assert(!lism_studio_pointer_event(&ev));
    active.modules[1]=1;lism_pointer_reset();
    puts("PASS production pointer dispatch, signed packed axes, wheel overrides, peripheral bypass, sensor filter");
    struct zmk_behavior_binding b={"lism_macro",0};struct zmk_behavior_binding_event e={8};
    active.extra.slots[0]=(struct lism_sequence){"copy",30,3,0,{0x1070006,130,0x1070019}};
    assert(lism_sequences_idle());invoke(&b,e,true);assert(!lism_sequences_idle());
    run_step(&runs[0].work.work);assert(events==2&&!down&&code==0x1070006);
    now=30;run_step(&runs[0].work.work);assert(runs[0].work.delay==130);
    now=159;run_step(&runs[0].work.work);assert(events==2);
    now=160;run_step(&runs[0].work.work);assert(events==4&&!down&&code==0x1070019&&lism_sequences_idle());
    invoke(&b,e,true);lism_sequences_cancel();run_step(&runs[0].work.work);assert(events==4);
    active.extra.slots[0]=(struct lism_sequence){"hold",20,3,0,{0x870004,50,0x470004}};
    invoke(&b,e,true);run_step(&runs[0].work.work);assert(down&&code==0x70004);
    lism_sequences_cancel();assert(!down&&events==6&&lism_sequences_idle());events=4;
    b.behavior_dev="lism_tap";active.extra.slots[4]=(struct lism_sequence){"tap",200,2,0,{0x70004,0x70005}};
    invoke(&b,e,true);invoke(&b,e,false);now+=70;invoke(&b,e,true);invoke(&b,e,false);
    run_step(&runs[4].work.work);assert(events==6&&!down&&code==0x70005);
    invoke(&b,e,true);invoke(&b,e,false);now+=199;run_step(&runs[4].work.work);assert(events==6);
    now++;run_step(&runs[4].work.work);assert(events==8&&code==0x70004&&!down&&lism_sequences_idle());
    b.param1=4;assert(invoke(&b,e,true)==-EINVAL);
    puts("PASS production macro + wait + cancel, one/two taps, timeout, slot bound, paired releases");
    active.extra.startup_profile=6;original=0;idle=false;automatic(NULL);
    assert(!fallback&&!last&&auto_job.delay==500);idle=true;automatic(NULL);
    assert(fallback&&profile==3&&last==1&&auto_job.delay==8000);
    idle=false;automatic(NULL);assert(fallback&&profile==3&&auto_job.delay==500);
    idle=true;automatic(NULL);assert(!fallback&&last==2&&profile==0);
    automatic(NULL);assert(fallback);connected=true;automatic(NULL);assert(!fallback&&profile==3);
    connected=false;profile=0;transport=1;automatic(NULL);assert(!fallback&&profile==0);
    transport=2;automatic(NULL);lism_profile_manual(2);assert(auto_job.delay==-1&&!fallback);
    puts("PASS production single-host fallback, held Game input, return, USB exclusion, cancellation");
    struct device dev={{32,32,0},-1};uint16_t cpi=0;
    assert(!lism_paw_cpi(&dev,0,&cpi)&&cpi==1216);
    assert(!lism_paw_cpi(&dev,1520,&cpi)&&dev.regs[0]==40&&dev.regs[1]==40&&dev.regs[2]==0);
    dev.fail=1;assert(lism_paw_cpi(&dev,608,&cpi)==-EIO&&dev.regs[0]==40&&dev.regs[1]==40&&dev.regs[2]==0);
    assert(!lism_paw_cpi(&dev,0,&cpi)&&cpi==1216&&dev.regs[0]==32&&dev.regs[1]==32);
    assert(lism_paw_cpi(&dev,1200,&cpi)==-EINVAL);
    puts("PASS simulated sensor I/O, actual PAW code, readback, rollback and write protection");
}
'''
file=root/'verification/runtime_r8.c';file.write_text(pre+body+tests)
exe=file.with_suffix('')
subprocess.run(['gcc','-std=c11','-Wall','-fsanitize=address,undefined','-I'+str(d),str(file),str(d/'model.c'),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
