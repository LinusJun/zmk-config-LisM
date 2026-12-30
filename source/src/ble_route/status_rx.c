/* SPDX-License-Identifier: MIT
 * Identity matching filters unrelated broadcasts; it is NOT authentication.
 * This module has no access to pairing, route changes or scan policy. */
#include "mode.h"
#include "status.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
static struct k_spinlock status_lock;
static struct {bool seen,online;uint8_t profile;int64_t received;} remote;
bool lism_ble_status_parse(struct bt_data *data,void *arg){
    const bt_addr_le_t *addr=arg;
    const struct bt_uuid_128 uuid=BT_UUID_INIT_128(LISM_STATUS_UUID);
    if(data->type!=BT_DATA_SVC_DATA128 || data->data_len!=19 || memcmp(data->data,uuid.val,16))return true;
    const uint8_t *p=data->data+16;
    if((p[0]&0xf0)!=LISM_STATUS_VERSION || (p[0]&0x0f)>=5 ||
       !(p[1]&LISM_STATUS_DIRECT) || (p[1]&~(LISM_STATUS_DIRECT|LISM_STATUS_CONNECTED)))return false;
    bt_addr_le_t saved;
    if(lism_ble_saved_address(1,&saved) || bt_addr_le_cmp(&saved,addr))return false;
    k_spinlock_key_t key=k_spin_lock(&status_lock);
    remote.seen=true;remote.online=(p[1]&LISM_STATUS_CONNECTED)!=0;
    remote.profile=p[0]&0x0f;remote.received=k_uptime_get();
    k_spin_unlock(&status_lock,key);return false;
}
struct lism_status_view lism_ble_status_view(void){
    k_spinlock_key_t key=k_spin_lock(&status_lock);
    struct lism_status_view view={.state=LISM_STATUS_NONE,.profile=255};
    if(remote.seen){
        if(k_uptime_get()-remote.received>=LISM_STATUS_TTL_MS)view.state=LISM_STATUS_STALE;
        else {view.state=remote.online?LISM_STATUS_ONLINE:LISM_STATUS_WAITING;view.profile=remote.profile;}
    }
    k_spin_unlock(&status_lock,key);return view;
}
void lism_ble_status_clear(void){
    k_spinlock_key_t key=k_spin_lock(&status_lock);memset(&remote,0,sizeof(remote));k_spin_unlock(&status_lock,key);
}
