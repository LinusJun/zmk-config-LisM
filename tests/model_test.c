#include "../source/src/studio/model.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
static struct lism_model valid,mutated;
int main(void){
 lism_model_init(&valid,1);assert(sizeof(valid)==11424);
 assert(offsetof(struct lism_model,bindings)==2256);assert(offsetof(struct lism_model,combos)==7824);
 assert(offsetof(struct lism_model,holdtap)==9872);assert(offsetof(struct lism_model,modules)==9912);
 assert(lism_model_add_name(&valid,"key_press")==0);
 valid.holdtap[0]=(struct lism_model_holdtap){220,-1,125,1,0};
 valid.holdtap[1]=(struct lism_model_holdtap){200,300,-1,2,0};
 valid.combos[0]=(struct lism_model_combo){.count=2,.enabled=1,.positions={0,57},.layers=129,.timeout_ms=50,.prior_idle_ms=-1,.slow_release=2};
 assert(!lism_model_validate(&valid,1));
 assert(lism_model_validate(&valid,2)==-ENOTSUP);
 mutated=valid;mutated.combos[0].positions[1]=58;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.combos[0].positions[1]=0;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.combos[1]=mutated.combos[0];assert(lism_model_validate(&mutated,1)==-EEXIST);
 mutated.combos[1].enabled=0;assert(!lism_model_validate(&mutated,1));
 mutated=valid;mutated.combos[1]=mutated.combos[0];mutated.combos[1].layers=2;assert(!lism_model_validate(&mutated,1));
 mutated=valid;mutated.bindings[7][57].name=64;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.pointer_denominator=0;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.holdtap[0].quick=-2;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;memset(mutated.names[0],'a',32);assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.schema=4;assert(lism_model_validate(&mutated,1)==-EPROTONOSUPPORT);
 mutated=valid;mutated.reserved3[0]=1;assert(lism_model_validate(&mutated,1)==-EINVAL);
 assert(offsetof(struct lism_extra,slots)==96 && sizeof(struct lism_sequence)==68);
 mutated=valid;mutated.pointer_y_denominator=0;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.pointer_y_numerator=1001;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.schema=1;mutated.bytes=9940;mutated.pointer_numerator=3;mutated.pointer_denominator=2;
 assert(!lism_model_upgrade(&mutated,9940) && mutated.pointer_y_numerator==3 && mutated.pointer_y_denominator==2);
 mutated=valid;mutated.schema=1;mutated.bytes=9940;memset(&mutated.extra,0xa5,sizeof(mutated.extra));
 assert(!lism_model_upgrade(&mutated,9940) && !memcmp(&valid,&mutated,sizeof(valid)));
 assert(lism_model_upgrade(&mutated,9940)==-EPROTONOSUPPORT);
 mutated=valid;mutated.extra.profile_layers[4]=8;assert(lism_model_validate(&mutated,1)==0);mutated.extra.profile_layers[4]=9;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.cpi=1216;mutated.extra.sleep_minutes=0;mutated.extra.startup_profile=6;
 mutated.extra.slots[0]=(struct lism_sequence){"Copy",30,2,0,{0x1070006,250}};
 mutated.extra.slots[4]=(struct lism_sequence){"Tap",150,2,0,{0x70004,0x70005}};
 assert(!lism_model_validate(&mutated,1));
 mutated.extra.cpi=1200;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated.extra.cpi=0;mutated.extra.slots[4].steps[0]=20;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.slots[7].count=5;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.slots[0].count=13;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.led_percent=101;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.sleep_minutes=5;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.extra.brightness=0;assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated=valid;mutated.schema=2;mutated.bytes=LISM_R25_BYTES;
 memset(mutated.macro_tail,0x55,sizeof(mutated.macro_tail));
 assert(lism_model_upgrade(&mutated,LISM_R25_BYTES)==0 && mutated.macro_tail[0][0]==0);
 assert(!memcmp(&mutated,&valid,sizeof(valid)));
 mutated.extra.slots[0].count=64;
 for(int i=0;i<12;i++)mutated.extra.slots[0].steps[i]=75;
 for(int i=0;i<52;i++)mutated.macro_tail[0][i]=75;
 mutated.extra.slots[0].steps[0]=0x870004;
 assert(lism_model_validate(&mutated,1)==-EINVAL);
 mutated.macro_tail[0][51]=0x470004;
 assert(lism_model_validate(&mutated,1)==0);
 mutated.macro_tail[0][51]=0x470005;
 assert(lism_model_validate(&mutated,1)==-EINVAL);
 puts("PASS R25 migration and 64-step press / release macro validation");
 puts("PASS R7 migration, R8 ABI, macros, tap dance, CPI, power, LED, display");
 puts("PASS model ABI, signed sentinels, 8x58 bounds, duplicate/layer/disabled combo, role, strings, future schema");
}
