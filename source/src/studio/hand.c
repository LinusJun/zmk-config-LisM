/* SPDX-License-Identifier: MIT */
#include "plus.h"
#include "radio.h"
#include <ble_route/mode.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/drivers/pwm.h>
#include <string.h>
static struct lism_hand_prefs pending;
static struct lism_hand_ack applied;
static int32_t idle_ms=CONFIG_ZMK_IDLE_TIMEOUT, sleep_ms=CONFIG_ZMK_IDLE_SLEEP_TIMEOUT;
int32_t lism_idle_ms(void){return idle_ms;}
int32_t lism_sleep_ms(void){return sleep_ms;}
static uint8_t mode,percent=100,tint=7,last,flash;
static const struct device *const pwm=DEVICE_DT_GET(DT_NODELABEL(pwm1));
BUILD_ASSERT(DT_GPIO_PIN(DT_ALIAS(led_red),gpios)==26 && DT_GPIO_PIN(DT_ALIAS(led_green),gpios)==30 && DT_GPIO_PIN(DT_ALIAS(led_blue),gpios)==6);
K_MUTEX_DEFINE(rgb_lock);
static int render(void){
    if(!device_is_ready(pwm))return -ENODEV;
    uint8_t value=flash?flash:last;
    uint8_t mask=mode==1?0:mode==2 && value?tint:value;
    for(int i=0;i<3;i++){
        int rc=pwm_set(pwm,i,PWM_USEC(2000),(mask&BIT(i))?PWM_USEC(20)*percent:0,PWM_POLARITY_INVERTED);
        if(rc)return rc;
    }
    return 0;
}
static uint8_t transient;
static uint32_t expires;
static void overlay(struct k_work *w);
K_WORK_DELAYABLE_DEFINE(overlay_job,overlay);
static void overlay(struct k_work *w){
    ARG_UNUSED(w);
    k_mutex_lock(&rgb_lock,K_FOREVER);
    unsigned k=irq_lock();
    int32_t remaining=(int32_t)(expires-k_uptime_get_32());
    flash=remaining>0?transient:0;
    if(remaining>0)k_work_reschedule(&overlay_job,K_MSEC(remaining));
    irq_unlock(k);
    render();k_mutex_unlock(&rgb_lock);
}
void lism_flash_layer(uint8_t layer){
    static const uint8_t rgb[]={2,3,4,5,6,1,7,3};
    if(layer>=8)return;
    unsigned k=irq_lock();transient=rgb[layer];expires=k_uptime_get_32()+180;irq_unlock(k);
    k_work_reschedule(&overlay_job,K_NO_WAIT);
}
void lism_rgb_leds(uint8_t mask){
    k_mutex_lock(&rgb_lock,K_FOREVER);last=mask;(void)render();k_mutex_unlock(&rgb_lock);
}
static void adjust(struct k_work *work){
    ARG_UNUSED(work);
    struct lism_hand_ack next={0};
    unsigned k=irq_lock();next.prefs=pending;irq_unlock(k);
    struct lism_hand_prefs *p=&next.prefs;
    idle_ms=p->idle_seconds*1000;sleep_ms=p->sleep_minutes?p->sleep_minutes*60000:INT32_MAX;
    k_mutex_lock(&rgb_lock,K_FOREVER);
    mode=p->mode;percent=p->percent;tint=p->color;
    next.error=render();k_mutex_unlock(&rgb_lock);
#if defined(CONFIG_SHIELD_LISM_R)
    extern int lism_paw_cpi(const struct device *,uint16_t,uint16_t *);
    int rc=lism_paw_cpi(DEVICE_DT_GET(DT_NODELABEL(trackball_right)),p->cpi,&next.cpi);
    if(rc)next.error=rc;
#endif
    k=irq_lock();applied=next;irq_unlock(k);
}
K_WORK_DEFINE(hand_adjust,adjust);
void lism_hand_request(const struct lism_hand_prefs *p){
    unsigned k=irq_lock();pending=*p;irq_unlock(k);k_work_submit(&hand_adjust);
}
void lism_hand_ack(struct lism_hand_ack *out){
    unsigned k=irq_lock();*out=applied;irq_unlock(k);
}
ssize_t lism_pref_write(struct bt_conn *conn,const struct bt_gatt_attr *attr,const void *buf,
                        uint16_t len,uint16_t off,uint8_t flags){
    ARG_UNUSED(attr);
    if(!lism_ble_data_conn(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if(!off && len==3 && !(flags&BT_GATT_WRITE_FLAG_PREPARE)){
        const uint8_t *cmd=buf;
        if(cmd[0]==0x26 && cmd[1]==2 && cmd[2]<8){lism_flash_layer(cmd[2]);return len;}
        if(cmd[0]!=0x26 || cmd[1]!=1 || !lism_power_valid((int8_t)cmd[2]))
            return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
        lism_radio_power((int8_t)cmd[2]);return len;
    }
    if(off || len!=sizeof(struct lism_hand_prefs) || flags&BT_GATT_WRITE_FLAG_PREPARE)
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    struct lism_hand_prefs p;memcpy(&p,buf,sizeof(p));
    if(p.version!=1 || p.mode>2 || p.percent>100 || p.color<1 || p.color>7 ||
       p.idle_seconds<10 || p.idle_seconds>3600 || p.sleep_minutes>1440 ||
       (p.sleep_minutes && p.sleep_minutes*60<=p.idle_seconds) ||
       (p.cpi && (p.cpi<608 || p.cpi>4826 || p.cpi%38)))return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    lism_hand_request(&p);return len;
}
ssize_t lism_pref_read(struct bt_conn *conn,const struct bt_gatt_attr *attr,void *buf,uint16_t len,uint16_t off){
    if(!lism_ble_data_conn(conn))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    struct lism_hand_ack a;lism_hand_ack(&a);
    return bt_gatt_attr_read(conn,attr,buf,len,off,&a,sizeof(a));
}
