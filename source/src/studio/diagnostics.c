/* SPDX-License-Identifier: MIT */
#include "plus.h"
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#if defined(CONFIG_SHIELD_LISM_DONGLE)
#include <zmk/events/split_central_status_changed.h>
#endif
#include <zmk/endpoints.h>
#include <string.h>

/* Only consume the normal battery notifications. No radio polling and
 * no flash writes. The eight samples per input are volatile by design. */
struct readings {uint32_t seconds[8];uint8_t pct[8],head,count;};
static struct readings records[4];
static uint8_t live;
static void record(uint8_t source,uint8_t pct){
    if(source>=4 || pct>100)return;
    unsigned k=irq_lock();
    struct readings *r=&records[source];
    uint32_t t=k_uptime_get()/1000;
    unsigned i=r->head;
    if(r->count && t-r->seconds[(i+7)%8]<30)i=(i+7)%8;
    else {r->head=(i+1)%8;if(r->count<8)r->count++;}
    r->pct[i]=pct;r->seconds[i]=t;live|=BIT(source);irq_unlock(k);
}
static int on_sample(const zmk_event_t *e){
    const struct zmk_peripheral_battery_state_changed *b=as_zmk_peripheral_battery_state_changed(e);
    if(b)record(b->source,b->state_of_charge);
#if defined(CONFIG_SHIELD_LISM_R)
    const struct zmk_battery_state_changed *local=as_zmk_battery_state_changed(e);
    if(local)record(1,local->state_of_charge);
#endif
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    const struct zmk_split_central_status_changed *c=as_zmk_split_central_status_changed(e);
    if(c && c->slot<4 && !c->connected){unsigned k=irq_lock();live&=~BIT(c->slot);irq_unlock(k);}
#endif
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_diag_history,on_sample);
ZMK_SUBSCRIPTION(lism_diag_history,zmk_peripheral_battery_state_changed);
#if defined(CONFIG_SHIELD_LISM_DONGLE)
ZMK_SUBSCRIPTION(lism_diag_history,zmk_split_central_status_changed);
#endif
#if defined(CONFIG_SHIELD_LISM_R)
ZMK_SUBSCRIPTION(lism_diag_history,zmk_battery_state_changed);
#endif
void lism_diag(uint8_t *data,size_t *n){
    memset(data,0,184);*n=184;
    uint32_t reason=0;
    if(hwinfo_get_reset_cause(&reason))reason=0;
    sys_put_le32(k_uptime_get()/1000,data);sys_put_le32(reason,data+4);
    struct zmk_endpoint_instance endpoint=zmk_endpoint_get_selected();
    data[8]=endpoint.transport==ZMK_TRANSPORT_USB?1:endpoint.transport==ZMK_TRANSPORT_BLE?2:0;
    data[9]=LISM_WEB_RELEASE;
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    extern uint8_t lism_screen_duty(void);
    data[10]=lism_screen_duty();
#else
    data[10]=255;
#endif
    unsigned k=irq_lock();data[11]=live;
    for(int s=0;s<4;s++){
        const struct readings *r=&records[s];
        uint8_t *p=data+12+s*43;
        p[0]=r->count;
        for(int j=0;j<r->count;j++){
            int i=(r->head+7-j)%8;
            p[1+j*5]=r->pct[i];sys_put_le32(r->seconds[i],p+2+j*5);
        }
    }
    irq_unlock(k);
}
