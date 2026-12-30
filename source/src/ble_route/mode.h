/* SPDX-License-Identifier: MIT */
#pragma once
#include <zephyr/bluetooth/conn.h>
#include <zephyr/input/input.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/split/transport/peripheral.h>
int zmk_split_transport_peripheral_bt_report_event(const struct zmk_split_transport_peripheral_event *event);
#define LISM_COMPANION_UUID BT_UUID_128_ENCODE(0x9ddf4102,0xc125,0x484c,0x9832,0xb5261b4d7037)
#define LISM_ROUTE_UUID BT_UUID_128_ENCODE(0x9ddf4103,0xc125,0x484c,0x9832,0xb5261b4d7037)
#define LISM_SPLIT_ROLE_UUID BT_UUID_128_ENCODE(0x8a7b9c10,0x6138,0x4a56,0xa328,0x7c29d191ef03)
#define LISM_LEFT IS_ENABLED(CONFIG_SHIELD_LISM_L)
#define LISM_RIGHT IS_ENABLED(CONFIG_SHIELD_LISM_R)
#define LISM_ROLE (LISM_LEFT ? 0 : LISM_RIGHT ? 1 : IS_ENABLED(CONFIG_SHIELD_LISM_JOYSTICK) ? 2 : 3)
bool lism_ble_direct(void);
bool lism_ble_running(void);
bool lism_ble_control_enabled(void);
bool lism_ble_left_addr(const bt_addr_le_t *addr);
bool lism_ble_pairing_allowed(struct bt_conn *conn);
bool lism_ble_host_conn(struct bt_conn *conn);
bool lism_ble_control_conn(struct bt_conn *conn);
bool lism_ble_split_conn(struct bt_conn *conn);
bool lism_ble_data_conn(struct bt_conn *conn);
struct bt_conn *lism_ble_data_connection(void); /* Caller owns the reference. */
void lism_ble_link_wake(void);
void lism_ble_link_close_data(void);
bool lism_ble_link_data_closed(void);
void lism_ble_peer_poll(struct bt_conn *conn);
bool lism_ble_companion_ready(void);
void lism_ble_central_enable(bool enabled);
bool lism_ble_central_drained(void);
bool lism_ble_central_connecting(void);
void lism_ble_host_update(void);
void lism_ble_host_adv_consumed(void);
int lism_ble_host_advertise(void); /* System workqueue owner only. */
void lism_ble_host_adv_reset(void); /* Only after a successful stop. */
bool lism_ble_host_adv_idle(void);
uint32_t lism_ble_host_poll_ms(void);
void lism_ble_hog_purge(void);
void lism_ble_service_purge(void);
uint32_t lism_ble_generation(void);
void lism_ble_new_generation(void);
int lism_ble_request(uint8_t mode, int profile); /* 0=receiver, 1=right HID */
int lism_ble_profile_select(uint8_t index);
void lism_ble_mode_synced(uint8_t mode, uint32_t transaction);
uint8_t lism_ble_mode(void);
void lism_ble_coord_request(uint8_t mode);
void lism_ble_coord_wake(void);
void lism_ble_coord_peer_ready(void);
bool lism_ble_coord_pending(void);
bool lism_ble_event(zmk_event_t *event);
bool lism_ble_studio_guard(void);
void lism_ble_studio_unguard(void);
void lism_ble_replay(const struct zmk_position_state_changed *event);
void lism_ble_route_input(struct input_event *event);
void lism_ble_pointer_reset(void);
void lism_ble_listener_reset(void);
void lism_ble_note_activity(void);
int lism_ble_receiver_select(unsigned index);
bool lism_ble_receiver_selection_changed(void);
void lism_ble_receiver_auto(void);
void lism_ble_enroll(void);
int lism_ble_saved_role(const bt_addr_le_t *addr);
int lism_ble_saved_address(unsigned role, bt_addr_le_t *addr);
void lism_ble_role_hint(const bt_addr_le_t *addr, uint8_t role);
int lism_ble_role_candidate(const bt_addr_le_t *addr);
void lism_ble_ui_mode(bool direct);

void lism_ble_role_release(unsigned role);
int lism_ble_role_commit(const bt_addr_le_t *addr);
