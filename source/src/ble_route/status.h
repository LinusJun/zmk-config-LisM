/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define LISM_STATUS_UUID BT_UUID_128_ENCODE(0x9ddf4104,0xc125,0x484c,0x9832,0xb5261b4d7037)
#define LISM_STATUS_VERSION 0x10
#define LISM_STATUS_DIRECT 1
#define LISM_STATUS_CONNECTED 2
#define LISM_STATUS_TTL_MS 6000
#include "palette.h"
#define LISM_STATUS_GREEN LISM_DIRECT
enum lism_status_state {LISM_STATUS_NONE,LISM_STATUS_WAITING,LISM_STATUS_ONLINE,LISM_STATUS_STALE};
struct lism_status_view {enum lism_status_state state;uint8_t profile;};
/* Broadcast telemetry is a display hint, never input/routing authorization. */
struct lism_status_view lism_ble_status_view(void);
void lism_ble_status_clear(void);
void lism_ble_output_refresh(void); /* Display queue/timer only. */
