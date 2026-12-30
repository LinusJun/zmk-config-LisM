/* SPDX-License-Identifier: MIT */
#include "mode.h"
#include <zephyr/kernel.h>
static struct {bt_addr_le_t addr;uint8_t role;int64_t seen;} hints[8];
static K_MUTEX_DEFINE(hint_lock);
void lism_ble_role_hint(const bt_addr_le_t *addr,uint8_t role){
    if(role>3)return;
    k_mutex_lock(&hint_lock,K_FOREVER);unsigned next=0;
    for(unsigned i=0;i<ARRAY_SIZE(hints);i++){
        if(!bt_addr_le_cmp(addr,&hints[i].addr)){next=i;break;}
        if(hints[i].seen<hints[next].seen)next=i;
    }
    hints[next].addr=*addr;hints[next].role=role;hints[next].seen=k_uptime_get();k_mutex_unlock(&hint_lock);
}
int lism_ble_role_candidate(const bt_addr_le_t *addr){
    k_mutex_lock(&hint_lock,K_FOREVER);int result=-ENOENT;
    for(unsigned i=0;i<ARRAY_SIZE(hints);i++)if(!bt_addr_le_cmp(addr,&hints[i].addr) && k_uptime_get()-hints[i].seen<5000){result=hints[i].role;break;}
    k_mutex_unlock(&hint_lock);return result;
}
