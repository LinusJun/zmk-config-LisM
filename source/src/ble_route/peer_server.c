/* SPDX-License-Identifier: MIT */
#include "mode.h"
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>
#include <zephyr/kernel.h>
struct companion {bt_addr_le_t owner,direct;};
static struct companion peer;
static K_MUTEX_DEFINE(lock);
static struct bt_uuid_128 uuid=BT_UUID_INIT_128(LISM_COMPANION_UUID);
static int source(struct bt_conn *conn){
    struct bt_conn_info info;
    if(bt_conn_get_info(conn,&info) || info.role!=BT_CONN_ROLE_CENTRAL || bt_conn_get_security(conn)<BT_SECURITY_L2)return -1;
    int role=lism_ble_saved_role(bt_conn_get_dst(conn));
    if(role>=0 && lism_ble_role_commit(bt_conn_get_dst(conn)))return -1;
    return role;
}
static ssize_t read_peer(struct bt_conn *conn,const struct bt_gatt_attr *attr,void *buf,uint16_t len,uint16_t offset){
    int role=source(conn);if(role<0 || role>3)return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    uint8_t wire[8]={1};bt_addr_le_t address=*BT_ADDR_LE_ANY,owner;
    k_mutex_lock(&lock,K_FOREVER);
    if(role==0)lism_ble_saved_address(1,&address);
    else if(role==1 && !lism_ble_saved_address(0,&owner) && !bt_addr_le_cmp(&owner,&peer.owner))address=peer.direct;
    k_mutex_unlock(&lock);memcpy(wire+1,&address,sizeof(address));
    return bt_gatt_attr_read(conn,attr,buf,len,offset,wire,sizeof(wire));
}
static ssize_t write_peer(struct bt_conn *conn,const struct bt_gatt_attr *attr,const void *buf,uint16_t len,uint16_t offset,uint8_t flags){
    ARG_UNUSED(attr);ARG_UNUSED(flags);const uint8_t *wire=buf;
    if(source(conn)!=0)return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if(offset || len!=8 || wire[0]!=1)return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    struct companion next={.owner=*bt_conn_get_dst(conn)};memcpy(&next.direct,wire+1,sizeof(next.direct));
    if(!bt_addr_le_cmp(&next.direct,BT_ADDR_LE_ANY) || next.direct.type>BT_ADDR_LE_RANDOM)return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    k_mutex_lock(&lock,K_FOREVER);int rc=0;
    if(memcmp(&next,&peer,sizeof(peer))){rc=settings_save_one("lism_companion/a",&next,sizeof(next));if(!rc)peer=next;}
    k_mutex_unlock(&lock);return rc?BT_GATT_ERR(BT_ATT_ERR_UNLIKELY):len;
}
BT_GATT_SERVICE_DEFINE(lism_companion_service,BT_GATT_PRIMARY_SERVICE(&uuid),
    BT_GATT_CHARACTERISTIC(&uuid.uuid,BT_GATT_CHRC_READ|BT_GATT_CHRC_WRITE,
        BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT,read_peer,write_peer,NULL));
static int load(const char *name,size_t len,settings_read_cb read,void *arg){
    if(strcmp(name,"a"))return -ENOENT;
    if(len!=sizeof(peer))return -EINVAL;
    return read(arg,&peer,len)==len?0:-EIO;
}
SETTINGS_STATIC_HANDLER_DEFINE(lism_companion,"lism_companion",NULL,load,NULL,NULL);
