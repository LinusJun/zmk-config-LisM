#pragma once
#include <zephyr/bluetooth/conn.h>
#include <zmk/hid.h>
bool lism_ble_hog_connection_idle(struct bt_conn *conn);
#define HOST_DECLARE(kind) int zmk_hog_send_##kind##_report_to_profile(struct zmk_hid_##kind##_report_body *report,uint8_t profile);
HOST_DECLARE(keyboard)
HOST_DECLARE(consumer)
HOST_DECLARE(mouse)
