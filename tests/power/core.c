#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../source/src/ble_route/receivers.h"
#include "../../source/src/ble_route/chord.h"
static unsigned events,requests,last;static int down[128];
static void emit(void *ctx,uint32_t p,bool pressed,int64_t time){(void)ctx;(void)time;assert(down[p]!=pressed);down[p]=pressed;events++;}
static void request(void *ctx,uint8_t value){(void)ctx;requests++;last=value;}
static void reset_chord(struct lism_mode_chord *c){
 for(unsigned i=0;i<128;i++)assert(!down[i]);
 events=requests=last=0;lism_mode_chord_init(c,emit,request,NULL);
}
int main(void){
 struct lism_receiver_bank bank={.version=1};uint8_t a[7]={1,1,2,3,4,5,6},b[7]={1,7,2,3,4,5,6},c[7]={1,8,2,3,4,5,6};
 assert(lism_receiver_add(&bank,a)==0);assert(lism_receiver_add(&bank,b)==1);struct lism_receiver_bank saved=bank;
 assert(lism_receiver_add(&bank,a)==0);assert(lism_receiver_add(&bank,c)<0);assert(!memcmp(&saved,&bank,sizeof(bank)));
 assert(lism_receiver_find(&bank,b)==1);assert(lism_receiver_bank_valid(&bank));bank.address[1][1]=1;assert(!lism_receiver_bank_valid(&bank));
 struct lism_mode_chord chord;lism_mode_chord_init(&chord,emit,request,NULL);
 lism_mode_chord_event(&chord,39,true,0);lism_mode_chord_event(&chord,40,true,10);
 lism_mode_chord_event(&chord,39,false,50);lism_mode_chord_event(&chord,40,false,60);
 assert(events==4 && requests==0 && !down[39] && !down[40]);
 events=0;lism_mode_chord_event(&chord,39,true,100);lism_mode_chord_event(&chord,40,true,110);lism_mode_chord_tick(&chord,1310);
 lism_mode_chord_event(&chord,39,false,1320);lism_mode_chord_event(&chord,40,false,1330);
 lism_mode_chord_event(&chord,6,true,1340);lism_mode_chord_event(&chord,6,false,1350);
 assert(requests==1 && last==1 && events==0);
 lism_mode_chord_event(&chord,39,true,2000);lism_mode_chord_event(&chord,11,true,2020);lism_mode_chord_event(&chord,11,false,2100);lism_mode_chord_event(&chord,39,false,2150);
 assert(events==4 && requests==1);
 reset_chord(&chord);
 /* Connected/Game 3+1 are immediate even when held beyond the recovery
  * timeout. A subsequent selector is an ordinary key, not a mode request. */
 lism_mode_chord_route_event(&chord,39,true,0,false);assert(events==1 && down[39]);
 lism_mode_chord_route_event(&chord,40,true,10,false);assert(events==2 && down[40]);
 lism_mode_chord_tick(&chord,2000);assert(events==2 && requests==0);
 lism_mode_chord_route_event(&chord,6,true,2100,false);assert(events==3 && down[6]);
 lism_mode_chord_route_event(&chord,6,false,2200,false);
 lism_mode_chord_route_event(&chord,39,false,2300,false);
 lism_mode_chord_route_event(&chord,40,false,2400,false);
 assert(events==6 && requests==0 && lism_mode_chord_deadline(&chord)<0);
 reset_chord(&chord);
 /* Losing the receiver does not adopt keys that were already bypassed. */
 lism_mode_chord_route_event(&chord,39,true,0,false);
 lism_mode_chord_route_event(&chord,40,true,10,true);assert(events==2);
 lism_mode_chord_tick(&chord,2000);assert(requests==0);
 lism_mode_chord_route_event(&chord,39,false,2100,true);
 lism_mode_chord_route_event(&chord,40,false,2200,true);
 assert(events==4 && !chord.bypass_anchors);
 reset_chord(&chord);
 /* A started recovery chord retains ownership if a receiver connects or
  * a layer changes before either anchor is released. */
 lism_mode_chord_route_event(&chord,39,true,0,true);
 lism_mode_chord_route_event(&chord,40,true,10,false);
 lism_mode_chord_route_event(&chord,39,false,50,false);
 lism_mode_chord_route_event(&chord,40,false,60,false);
 assert(events==4 && requests==0);
 reset_chord(&chord);
 lism_mode_chord_route_event(&chord,39,true,0,true);
 lism_mode_chord_route_event(&chord,40,true,10,false);
 lism_mode_chord_tick(&chord,1210);
 lism_mode_chord_route_event(&chord,39,false,1220,false);
 lism_mode_chord_route_event(&chord,40,false,1230,false);
 lism_mode_chord_route_event(&chord,6,true,1240,false);
 lism_mode_chord_route_event(&chord,6,false,1250,false);
 assert(events==0 && requests==1 && last==1);
 reset_chord(&chord);
 /* Base/offline long hold without a selector must not change the route. */
 lism_mode_chord_route_event(&chord,39,true,0,true);
 lism_mode_chord_route_event(&chord,40,true,10,true);
 lism_mode_chord_tick(&chord,1210);
 lism_mode_chord_route_event(&chord,39,false,1220,true);
 lism_mode_chord_route_event(&chord,40,false,1230,true);
 lism_mode_chord_tick(&chord,6210);
 assert(events==0 && requests==0 && lism_mode_chord_deadline(&chord)<0);
 reset_chord(&chord);
 lism_mode_chord_route_event(&chord,39,true,0,true);
 lism_mode_chord_route_event(&chord,40,true,10,true);
 lism_mode_chord_tick(&chord,1210);
 lism_mode_chord_route_event(&chord,39,false,1220,true);
 lism_mode_chord_route_event(&chord,40,false,1230,true);
 /* Do not run the timer: an input after expiry must refresh stale ownership. */
 lism_mode_chord_route_event(&chord,39,true,6300,false);assert(events==1 && down[39]);
 lism_mode_chord_route_event(&chord,40,true,6310,false);assert(events==2 && down[40]);
 lism_mode_chord_route_event(&chord,39,false,6400,false);
 lism_mode_chord_route_event(&chord,40,false,6410,false);assert(events==4 && requests==0);
 puts("PASS two-receiver bank retention; explicit recovery chord; connected/Game immediate input; ownership across layer/connection changes; no-selector timeout");
}
