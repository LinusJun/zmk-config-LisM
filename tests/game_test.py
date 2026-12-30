"""Run the actual R14 tap, deadline, HID overlay and settings logic with a virtual clock."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[1]
c=(root/'source/src/studio/game_hold.c').read_text()
host=r'''
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#define LISM_MODEL_KEYS 58
#define BUILD_ASSERT(...)
#define ARG_UNUSED(x) ((void)x)
#define DEVICE_DT_NAME(x) "key_press"
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define ZMK_EV_EVENT_BUBBLE 0
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
#define K_WORK_DELAYABLE_DEFINE(name,cb) struct k_work name
#define K_MSEC(x) (x)
#define HID_USAGE_KEY 7
typedef int zmk_event_t;
struct k_work {uint32_t due;};
struct zmk_behavior_binding {const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event {int layer;uint32_t position;int64_t timestamp;uint8_t source;};
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
static uint32_t now;
static uint8_t physical[6],reported[6],nv[4];
static int irq,layer=1,reports,writes,failure;
static bool disconnecting,connected=true;
static unsigned irq_lock(void){return irq++;}
static void irq_unlock(unsigned k){assert(--irq==(int)k);}
static int zmk_keymap_highest_layer_active(void){return layer;}
static bool zmk_endpoint_is_connected(void){return connected;}
static bool lism_disconnect_in_progress(void){return disconnecting;}
static bool zmk_hid_keyboard_is_pressed(uint8_t code){return memchr(physical,code,6)!=NULL;}
static uint32_t k_uptime_get_32(void){return now;}
static void k_work_reschedule(struct k_work *w,uint32_t ms){w->due=now+ms;}
static void zmk_endpoint_send_report(int page);
static void sys_put_le16(uint16_t v,void *p){memcpy(p,&v,2);}
static void sys_put_le32(uint32_t v,void *p){memcpy(p,&v,4);}
static uint32_t sys_get_le32(const void *p){uint32_t v;memcpy(&v,p,4);return v;}
static int settings_save_one(const char *key,const void *p,size_t n){
 assert(!irq&&!strcmp(key,"lism_game/v1")&&n==4);if(failure)return failure;
 memcpy(nv,p,n);writes++;return 0;
}
static ssize_t reader(void *u,void *p,size_t n){memcpy(p,u,n);return n;}
'''
body=r'''
static unsigned releases[2];
static void zmk_endpoint_send_report(int page){
 bool before[2]={memchr(reported,usage[0],6)!=NULL,memchr(reported,usage[1],6)!=NULL};
 assert(!irq && page==7);
 memcpy(reported,physical,6);lism_game_overlay(reported,6);reports++;for(int i=0;i<2;i++)if(before[i]&&!memchr(reported,usage[i],6))releases[i]++;
}
static bool held(int i){return memchr(reported,usage[i],6)!=NULL;}
static unsigned pos[2]={35,14};
static uint8_t origin;
static bool key(int i,bool down,uint32_t when){
 now=when;
 struct zmk_behavior_binding_event e={1,pos[i],now,origin};
 struct zmk_behavior_binding b={"key_press",0x70000u|usage[i],0};
 if(lism_game_binding(&b,&e,down))return true;
 physical[i]=down?usage[i]:0;zmk_endpoint_send_report(7);return false;
}
static void tap(int i,uint32_t t){assert(!key(i,true,t));assert(held(i));assert(!key(i,false,t+30));}
static void pair(int i,uint32_t t){tap(i,t);assert(!held(i));tap(i,t+100);assert(held(i));}
static void tick(uint32_t t){now=t;timeout(&expiry);}
static void reset(void){
 origin=0;lism_game_reset(true);memset(physical,0,6);memset(reported,0,6);
 layer=1;connected=true;disconnecting=false;reports=0;prefs=(DEFAULT_KEY<<16)|DEFAULT_KEY;
}
int main(void){
 reset();assert(prefs==0x85dc85dcu);pair(0,0);tick(1599);assert(held(0));tick(1600);assert(!held(0));
 for(unsigned p=0;p<58;p++)for(int i=0;i<2;i++){
   reset();pos[i]=p;pair(i,0);tick(1599);assert(held(i));tick(1600);assert(!held(i));
 }
 pos[0]=35;pos[1]=32;
 reset();pair(1,0);tap(1,320);assert(held(1));tap(1,410);tick(1600);assert(held(1));tick(1910);assert(!held(1));
 reset();pos[1]=14;tap(1,0);pos[1]=32;tap(1,125);assert(held(1));tick(1625);assert(!held(1));
 reset();pos[1]=14;key(1,true,0);pos[1]=32;key(1,true,10);key(1,false,40);pos[1]=14;key(1,false,60);assert(!held(1)&&lism_game_idle());
 puts("PASS plain F/Z by value over all 58 Game inputs, both Z keys, mixed pair, overlapping aliases");
 for(int i=0;i<2;i++){
   reset();pair(i,0);origin=1;tap(i,300);assert(held(i));
   lism_game_source_gone(0);assert(!held(i));
   tap(i,400);assert(held(i));lism_game_source_gone(1);assert(!held(i));
   reset();pair(i,0);origin=1;tap(i,300);lism_game_source_gone(1);
   assert(held(i));tick(1599);assert(held(i));tick(1600);assert(!held(i));
   reset();pair(i,0);origin=1;tap(i,300);tap(i,400);lism_game_source_gone(0);
   assert(held(i));tick(1899);assert(held(i));tick(1900);assert(!held(i));
   reset();tap(i,0);origin=1;tap(i,100);assert(!held(i));
 }
 puts("PASS remapped F and Z on both sources, original disconnect, other disconnect, retrigger ownership and split taps");
 reset();tap(0,1);assert(!held(0)&&reports==2&&lism_game_idle());tap(0,252);assert(!held(0));
 reset();tap(1,0);tap(1,250);assert(held(1));assert(!lism_game_idle());tick(1749);assert(held(1));tick(1750);assert(!held(1)&&lism_game_idle());
 for(int i=0;i<2;i++){
   reset();pair(i,0);unsigned old=releases[i];tap(i,380);assert(held(i));assert(releases[i]==old);
   tick(1599);assert(held(i));tick(1600);assert(!held(i)&&releases[i]==old+1);
   reset();pair(i,0);old=releases[i];tap(i,350);tap(i,450);assert(held(i)&&releases[i]==old+1);
   tick(1600);assert(held(i)&&expiry.due==1950);tick(1949);assert(held(i));tick(1950);assert(!held(i));
   reset();pair(i,0);old=releases[i];tap(i,350);tap(i,601);assert(held(i)&&releases[i]==old);
   tick(1600);assert(!held(i));
   reset();pair(i,0);key(i,true,1510);tick(1600);assert(held(i));key(i,false,1660);assert(!held(i));
   reset();pair(i,0);tap(i,1540);tick(1600);tap(i,1620);assert(held(i));tick(3120);assert(!held(i));
   reset();pair(i,0);tap(i,350);layer_changed(NULL);assert(!held(i));tap(i,480);assert(!held(i));
   reset();pair(i,0);tap(i,350);lism_game_source_gone(0);assert(!held(i));tap(i,480);assert(!held(i));
   reset();pair(i,0);old=releases[i];tap(i,1800);assert(!held(i)&&releases[i]==old+2);
 }
 reset();tap(0,10);key(0,true,100);tick(2200);assert(held(0));key(0,false,2400);assert(!held(0));
 reset();pair(0,0);pair(1,160);assert(held(0)&&held(1));tick(1600);assert(!held(0)&&held(1));tick(1760);assert(!held(1));
 reset();pair(0,0);pair(1,150);tap(1,340);assert(held(0)&&held(1));tick(1600);assert(!held(0)&&held(1));tick(1750);assert(!held(1));
 reset();pair(0,0);tap(0,230);tap(0,460);tick(1600);assert(held(0)&&expiry.due==1960);tick(1960);assert(!held(0));
 reset();pair(1,UINT32_MAX-500);tick(1098);assert(held(1));tick(1099);assert(!held(1));
 puts("PASS ordinary taps / 250 and 251 ms / 1.5 seconds / single re-press preserves deadline / double re-trigger / long physical hold / independent keys / stale timer / rollover");
 reset();pair(0,0);layer_changed(NULL);assert(!held(0));tick(2300);assert(!held(0));
 reset();pair(0,0);lism_game_source_gone(1);assert(held(0));lism_game_source_gone(0);assert(!held(0));
 reset();tap(0,0);key(0,true,100);disconnecting=true;lism_game_source_gone(0);key(0,false,140);assert(!held(0));
 reset();pair(1,0);lism_game_reset(false);zmk_endpoint_send_report(7);assert(!held(1));tick(1600);assert(!held(1));
 reset();tap(0,0);lism_game_forget_taps();tap(0,100);assert(!held(0));
 reset();layer=4;tap(0,0);tap(0,100);assert(!held(0));layer=1;connected=false;tap(1,0);tap(1,100);assert(!held(1));
 reset();struct zmk_behavior_binding_event e={0,35,0,0};struct zmk_behavior_binding b={"key_press",0x70009,0};
 assert(!lism_game_binding(&b,&e,true));e.layer=1;e.position=58;assert(!lism_game_binding(&b,&e,true));assert(keys[0].phase==IDLE);
 e.position=32;b.param1=0x70020;assert(!lism_game_binding(&b,&e,true));assert(keys[0].phase==IDLE && keys[1].phase==IDLE);
 e.position=35;b.param1=0x1070009;assert(!lism_game_binding(&b,&e,true));b.param1=0x70009;b.behavior_dev="not_kp";
 assert(!lism_game_binding(&b,&e,true));assert(keys[0].phase==IDLE);
 reset();pair(0,0);physical[2]=9;zmk_endpoint_send_report(7);assert(held(0));tick(1600);assert(held(0)&&physical[2]==9);
 reset();pair(0,0);memset(physical,4,6);zmk_endpoint_send_report(7);assert(!held(0));physical[3]=0;zmk_endpoint_send_report(7);assert(!held(0));
 puts("PASS layer change / reconnect / output fence / remap / missing endpoint / overlapping HID owner / 6KRO capacity");
 reset();uint8_t reply[8];size_t len=0;uint32_t initial=prefs,changed=(uint32_t)(ENABLED|3700)<<16|500;
 assert(!lism_game_control(17,0,0,reply,&len)&&len==8&&reply[0]==1&&reply[1]==3&&reply[2]==250&&sys_get_le32(reply+4)==initial);
 assert(lism_game_control(18,changed,13,reply,&len)==-ESTALE);
 for(unsigned i=0;i<65536u;i++){
    unsigned t=i&32767;assert(valid_pair(i|(initial&0xffff0000))==(t>=500&&t<=5000&&!(t%100)));
 }
 failure=-EIO;assert(lism_game_control(18,changed,initial,reply,&len)==-EIO && prefs==initial);
 failure=0;assert(!lism_game_control(18,changed,initial,reply,&len)&&prefs==changed&&writes==1);
 assert(!lism_game_control(18,changed,changed,reply,&len)&&writes==1);
 prefs=initial;assert(!load_game("v1",4,reader,nv)&&prefs==changed);
 tap(0,0);tap(0,100);assert(!held(0));pair(1,200);tick(3999);assert(held(1));tick(4000);assert(!held(1));
 memset(nv,0,4);assert(!load_game("v1",4,reader,nv)&&prefs==DISABLED_PAIR);
 assert(!load_game("v1",3,reader,nv)&&prefs==DISABLED_PAIR);
 puts("PASS independent settings / all 65536 field values / conflict / persistence / wear guard / error / corrupt record");
 for(int i=0;i<10000;i++){
    reset();uint32_t start=(uint32_t)i*190713513u;pair(i%2,start);
    if(i%3==0)lism_game_reset(true);
    else if(i%3==1)lism_game_source_gone(0);
    else {key(i%2,true,start+300);key(i%2,false,start+350);}
    tick(start+2700);assert(!held(0)&&!held(1)&&lism_game_idle()&&!irq);
 }
 puts("PASS 10000 virtual input sequences including 32-bit clock wrap");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'game.c'
 p.write_text(host+c[c.index('BUILD_ASSERT('):]+body)
 exe=p.with_suffix('')
 subprocess.run(['cc','-std=c11','-O1','-Wall','-Wextra','-Werror','-fno-pie','-no-pie','-fsanitize=undefined,address',str(p),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
