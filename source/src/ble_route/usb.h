#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <zephyr/usb/usb_device.h>
void lism_usb_protocol_changed(void);
void lism_usb_transport_status(enum usb_dc_status_code status,const uint8_t *config);
bool lism_usb_dma_current(const uint8_t *data);
const uint8_t *lism_usb_prepare_dma(const uint8_t *data,size_t len,uint8_t *dma,size_t capacity);
