/* SPDX-License-Identifier: MIT */
#pragma once
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/conn.h>
void lism_radio_power(int8_t dbm);
int8_t lism_applied_tx(void);
int8_t lism_radio_rssi(struct bt_conn *conn);
uint8_t lism_last_disconnect(uint32_t *seconds);
bool lism_power_valid(int8_t dbm);
int8_t lism_hand_power(unsigned i);
uint8_t lism_wheel_mode(void);
bool lism_wheel_override(uint8_t layer);
bool lism_wheel_reverse(void);
void lism_options_start(void);
int lism_options_command(unsigned op,uint32_t expected,const void *data,size_t length,uint8_t *out,size_t *size);
bool lism_layer_flash(void);
void lism_flash_layer(uint8_t layer);
