/* SPDX-License-Identifier: MIT
 * One serialized Studio request at a time. SPLIT writes are fragmented at the
 * negotiated MTU. No flash operations inside a Bluetooth RX callback. */
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/random/random.h>
#include <string.h>
#include "ota.h"
#include "ble_route/mode.h"
#define FRAG 6
/* 16-bit transaction, signed result and 16 byte reply fit an ATT MTU of 23. */
#define RESPONSE (4 + OTA_REPLY)

#if !defined(CONFIG_SHIELD_LISM_DONGLE)
static struct k_spinlock lock;
static struct {
    uint8_t request[OTA_MAX], response[RESPONSE];
    uint16_t id, used, total;
    struct bt_conn *sender;
} rx;
static void process(struct k_work *work) {
    uint8_t result[RESPONSE]={0};
    struct bt_conn *peer=rx.sender;
    sys_put_le16(rx.id,result);
    int err=-EACCES;
    if(lism_ble_data_conn(peer)) {
        if (rx.request[1]!=OTA_APPLY) {
            err=lism_ota_local(rx.request,rx.total,result+4);
        } else {
#if defined(CONFIG_SHIELD_LISM_R)
            err=lism_ota_peer_commit(peer,rx.request,rx.total,result+4);
#else
            err=-EBUSY;
            if(lism_ota_route_guard()) {
                if(lism_ble_data_conn(peer))err=lism_ota_local(rx.request,rx.total,result+4);
                lism_ota_route_release();
            }
#endif
        }
    }
    sys_put_le16((int16_t)err,result+2);
    k_spinlock_key_t key=k_spin_lock(&lock);
    memcpy(rx.response,result,sizeof(result));
    rx.sender=NULL;
    rx.used=0;
    k_spin_unlock(&lock,key);
    bt_conn_unref(peer);
}
static K_WORK_DEFINE(receive,process);

ssize_t lism_ota_write(struct bt_conn *conn,const struct bt_gatt_attr *attr,
                       const void *buf,uint16_t len,uint16_t offset,uint8_t flags) {
    if (!lism_ble_data_conn(conn)) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if (offset || len<=FRAG || (flags & BT_GATT_WRITE_FLAG_PREPARE))
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    const uint8_t *p=buf;
    uint16_t id=sys_get_le16(p), off=sys_get_le16(p+2), n=sys_get_le16(p+4);
    if (!id || n<OTA_PREFIX || n>OTA_MAX || off>=n || len-FRAG>n-off)
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    k_spinlock_key_t key=k_spin_lock(&lock);
    if (!rx.sender) {
        if (!off) { rx.id=id; rx.total=n; rx.used=0; sys_put_le16(0,rx.response); }
        if (id==rx.id && n==rx.total && off==rx.used) {
            memcpy(rx.request+off,p+FRAG,len-FRAG);
            rx.used+=len-FRAG;
            if(rx.used==rx.total) {
                rx.sender=bt_conn_ref(conn);
                k_work_submit(&receive);
            }
        }
    }
    k_spin_unlock(&lock,key);
    return len;
}
ssize_t lism_ota_read(struct bt_conn *conn,const struct bt_gatt_attr *attr,
                      void *buf,uint16_t len,uint16_t offset) {
    if(!lism_ble_data_conn(conn)) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    uint8_t snapshot[RESPONSE];
    k_spinlock_key_t key=k_spin_lock(&lock);
    memcpy(snapshot,rx.response,sizeof(snapshot));
    k_spin_unlock(&lock,key);
    return bt_gatt_attr_read(conn,attr,buf,len,offset,snapshot,sizeof(snapshot));
}
#endif

#if defined(CONFIG_LISM_STUDIO)
extern struct bt_conn *lism_ota_conn(unsigned i,uint16_t *handle);
static struct bt_gatt_read_params read_params;
static uint8_t answer[RESPONSE];
static atomic_t reading;
static K_SEM_DEFINE(received,0,1);
static uint8_t complete(struct bt_conn *conn,uint8_t err,struct bt_gatt_read_params *params,
                        const void *data,uint16_t n) {
    memset(answer,0,sizeof(answer));
    if(!err && data && n==sizeof(answer))memcpy(answer,data,n);
    k_sem_give(&received);
    atomic_clear(&reading);
    return BT_GATT_ITER_STOP;
}
static int send(struct bt_conn *conn,uint16_t h,const uint8_t *req,size_t n,uint8_t *reply) {
    if(bt_conn_get_security(conn)<BT_SECURITY_L2) return -EACCES;
    uint16_t mtu=bt_gatt_get_mtu(conn);
    if(mtu<23 || atomic_get(&reading))return -EBUSY;
    static uint16_t serial;
    if(!++serial)++serial;
    uint8_t part[FRAG+256];
    sys_put_le16(serial,part);
    sys_put_le16(n,part+4);
    for(size_t off=0;off<n;) {
        size_t chunk=MIN(MIN(mtu-3-FRAG,256), n-off);
        sys_put_le16(off,part+2);
        memcpy(part+FRAG,req+off,chunk);
        /* Only retry submissions rejected locally, never an acknowledged
         * fragment or an APPLY whose reply may have been lost. */
        int rc;
        for (unsigned tries=0;;tries++) {
            rc=bt_gatt_write_without_response(conn,h,part,FRAG+chunk,false);
            if ((rc!=-ENOMEM && rc!=-EAGAIN && rc!=-ENOBUFS) || tries==4) break;
            k_msleep(4U<<tries);
        }
        if(rc)return rc;
        off+=chunk;
    }
    int64_t end=k_uptime_get()+3500;
    while(k_uptime_get()<end) {
        k_msleep(12);
        if(!atomic_cas(&reading,0,1))return -EBUSY;
        k_sem_reset(&received);
        read_params=(struct bt_gatt_read_params){
            .func=complete,.handle_count=1,.single={.handle=h,.offset=0},
        };
        int rc=bt_gatt_read(conn,&read_params);
        if(rc) {
            atomic_clear(&reading);
            if (rc==-ENOMEM || rc==-EAGAIN || rc==-ENOBUFS) continue;
            return rc;
        }
        if(k_sem_take(&received,K_MSEC(1500)))return -ETIMEDOUT;
        if(sys_get_le16(answer)==serial) {
            memcpy(reply,answer+4,OTA_REPLY);
            return (int16_t)sys_get_le16(answer+2);
        }
    }
    return -ETIMEDOUT;
}
int lism_ota_rpc(const uint8_t *req,size_t n,uint8_t *reply) {
    if(n<OTA_PREFIX || n>OTA_MAX || req[1]>OTA_ID)return -EINVAL;
    unsigned slot;
    if(req[0]==4) slot=0;
    else if (req[0]==3 && OTA_ROLE!=3)slot=1;
    else if (req[0]>=5 && req[0]<=6 && OTA_ROLE==1)slot=req[0]-3;
    else return -EINVAL;
    uint16_t handle=0;
    struct bt_conn *conn=lism_ota_conn(slot,&handle);
    if(!conn)return -ENOTCONN;
    int rc=send(conn,handle,req,n,reply);
    bt_conn_unref(conn);
    return rc;
}
#endif
