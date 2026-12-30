/* SPDX-License-Identifier: MIT */
#pragma once
#include "model.h"
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/conn.h>
#define LISM_PREFS_UUID BT_UUID_DECLARE_128(BT_UUID_128_ENCODE(0x9af21d30,0x6405,0x40b9,0x996b,0x6c69736d3038))
struct lism_hand_prefs {
    uint16_t cpi,idle_seconds,sleep_minutes;
    uint8_t version,mode,percent,color;
};
struct lism_hand_ack { struct lism_hand_prefs prefs; uint16_t cpi; int16_t error; };
void lism_hand_request(const struct lism_hand_prefs *p);
void lism_hand_ack(struct lism_hand_ack *out);
void lism_apply_route(void);
void lism_peer_changed(unsigned index);
struct bt_conn *lism_peer_conn(unsigned i,uint16_t *handle);
void lism_plus_changed(const struct lism_extra *x,bool boot);
void lism_plus_activity(void);
bool lism_config_input_idle(void);
void lism_profile_manual(uint8_t slot);
void lism_diag(uint8_t *,size_t *);
int lism_plus_control(unsigned op,uint32_t arg,uint32_t token,uint8_t *reply,size_t *n);
bool lism_sequences_idle(void);
void lism_sequences_cancel(void);
extern const struct lism_extra *lism_settings;
uint8_t lism_backlight(void);
