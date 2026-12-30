/* SPDX-License-Identifier: MIT */
#pragma once
#include <zephyr/bluetooth/gatt.h>
#define LISM_OTA_UUID BT_UUID_DECLARE_128(BT_UUID_128_ENCODE(0x9af21d31,0x6405,0x40b9,0x996b,0x6c69736d3038))
#if defined(CONFIG_SHIELD_LISM_DONGLE)
#define OTA_ROLE (IS_ENABLED(CONFIG_LISM_HOME_JOYSTICKS)?1:2)
#elif defined(CONFIG_SHIELD_LISM_R)
#define OTA_ROLE 3
#elif defined(CONFIG_SHIELD_LISM_L)
#define OTA_ROLE 4
#elif defined(CONFIG_SHIELD_LISM_JOYSTICK)
#define OTA_ROLE 5
#elif defined(CONFIG_SHIELD_LISM_CIRCLEPAD)
#define OTA_ROLE 6
#else
#error "Unknown LisM OTA target"
#endif
enum ota_op { OTA_PROBE, OTA_BEGIN, OTA_DATA, OTA_CHECK, OTA_APPLY, OTA_ABORT, OTA_ID };
#define OTA_PREFIX 10
#define OTA_MAX (OTA_PREFIX + 256)
#define OTA_REPLY 16
int lism_ota_local(const uint8_t *, size_t, uint8_t *);
int lism_ota_rpc(const uint8_t *, size_t, uint8_t *);
bool lism_ota_installing(void);
bool lism_ota_route_guard(void);
void lism_ota_route_release(void);
int lism_ota_peer_commit(struct bt_conn *,const uint8_t *,size_t,uint8_t *);
ssize_t lism_ota_read(struct bt_conn *,const struct bt_gatt_attr *,void *,uint16_t,uint16_t);
ssize_t lism_ota_write(struct bt_conn *,const struct bt_gatt_attr *,const void *,uint16_t,uint16_t,uint8_t);
