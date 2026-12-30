/* SPDX-License-Identifier: MIT */
#define DT_DRV_COMPAT lism_behavior_sequence
#include "plus.h"
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <string.h>

/* Each macro may hold one key across delays. Validate balanced pairs at
 * import and drain held keys on cancellation, even during a callback. */
struct runner {
    struct k_work_delayable work;
    uint32_t pos, deadline, held;
    uint8_t next;
    bool busy, down, firing;
};
static struct runner runs[8];
static bool initialized;
static void run_step(struct k_work *work){
    struct runner *r=CONTAINER_OF(k_work_delayable_from_work(work),struct runner,work);
    unsigned i=r-runs;
    unsigned lock=irq_lock();
    if(!r->busy || r->down || !lism_settings){irq_unlock(lock);return;}
    int32_t left=(int32_t)(r->deadline-k_uptime_get_32());
    if(left>0){k_work_reschedule(&r->work,K_MSEC(left));irq_unlock(lock);return;}
    const struct lism_sequence *q=&lism_settings->slots[i];
    if(r->next>=q->count){r->busy=false;irq_unlock(lock);return;}
    const struct lism_model *m=CONTAINER_OF(lism_settings,struct lism_model,extra);
    uint32_t step=lism_step(m,i,r->next++),kind=step&0xc00000u,code=step&~0xc00000u;
    if(kind==0x400000u)r->held=0;
    uint32_t delay=code<=2000?code:q->interval;
    bool more=i<4 && r->next<q->count;
    r->firing=true;
    irq_unlock(lock);
    if(code>2000){
        int64_t t=k_uptime_get();
        if(kind!=0x400000u)raise_zmk_keycode_state_changed_from_encoded(code,true,t);
        if(kind!=0x800000u)raise_zmk_keycode_state_changed_from_encoded(code,false,t+1);
    }
    lock=irq_lock();
    if(kind==0x800000u){
        if(r->busy)r->held=code;
        else {
            irq_unlock(lock);
            raise_zmk_keycode_state_changed_from_encoded(code,false,k_uptime_get());
            lock=irq_lock();
        }
    }
    r->firing=false;
    if(more && r->busy){
        r->deadline=k_uptime_get_32()+delay;k_work_reschedule(&r->work,K_MSEC(delay));
    }else r->busy=false;
    irq_unlock(lock);
}
bool lism_sequences_idle(void){
    for(unsigned i=0;i<8;i++)if(runs[i].busy || runs[i].firing)return false;
    return true;
}
void lism_sequences_cancel(void){
    unsigned lock=irq_lock();
    uint32_t release[4]={0};
    for(unsigned i=0;i<8;i++){
        runs[i].busy=false;runs[i].down=false;
        if(i<4){release[i]=runs[i].held;runs[i].held=0;}
    }
    irq_unlock(lock);
    for(unsigned i=0;i<4;i++)if(release[i])
        raise_zmk_keycode_state_changed_from_encoded(release[i],false,k_uptime_get());
}
static int changed(const zmk_event_t *ev){ARG_UNUSED(ev);lism_sequences_cancel();return ZMK_EV_EVENT_BUBBLE;}
ZMK_LISTENER(lism_seq_route,changed);
ZMK_SUBSCRIPTION(lism_seq_route,zmk_endpoint_changed);
static int invoke(struct zmk_behavior_binding *b,struct zmk_behavior_binding_event e,bool press){
    if(!lism_settings || b->param1>=4)return -EINVAL;
    bool dance=!strcmp(b->behavior_dev,DEVICE_DT_NAME(DT_NODELABEL(lm_tap)));
    unsigned i=b->param1+(dance?4:0);
    const struct lism_sequence *q=&lism_settings->slots[i];
    struct runner *r=&runs[i];
    unsigned lock=irq_lock();
    if(!initialized){
        for(int j=0;j<8;j++)k_work_init_delayable(&runs[j].work,run_step);
        initialized=true;
    }
    if(q->count && !r->firing){
        if(!dance && press && !r->busy){
            r->next=0;r->busy=true;r->deadline=k_uptime_get_32();
            k_work_reschedule(&r->work,K_NO_WAIT);
        }else if(dance && press && !r->down && (!r->busy || r->pos==e.position)){
            r->next=r->busy?MIN(r->next+1,q->count-1):0;
            r->pos=e.position;r->down=r->busy=true;
        }else if(dance && !press && r->down && r->pos==e.position){
            r->down=false;unsigned delay=r->next+1==q->count?0:q->interval;
            r->deadline=k_uptime_get_32()+delay;k_work_reschedule(&r->work,K_MSEC(delay));
        }
    }
    irq_unlock(lock);return ZMK_BEHAVIOR_OPAQUE;
}
static int press(struct zmk_behavior_binding *b,struct zmk_behavior_binding_event e){return invoke(b,e,true);}
static int release(struct zmk_behavior_binding *b,struct zmk_behavior_binding_event e){return invoke(b,e,false);}
#define SLOT(n) {.display_name="Slot " #n,.type=BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,.value=(n)-1}
static const struct behavior_parameter_value_metadata values[]={SLOT(1),SLOT(2),SLOT(3),SLOT(4)};
static const struct behavior_parameter_metadata_set sets[]={{.param1_values=values,.param1_values_len=ARRAY_SIZE(values)}};
static const struct behavior_parameter_metadata metadata={.sets=sets,.sets_len=ARRAY_SIZE(sets)};
static const struct behavior_driver_api api={.binding_pressed=press,.binding_released=release,.parameter_metadata=&metadata};
#define DEFINE_SLOT(i) BEHAVIOR_DT_INST_DEFINE(i,NULL,NULL,NULL,NULL,POST_KERNEL,CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,&api);
DT_INST_FOREACH_STATUS_OKAY(DEFINE_SLOT)
