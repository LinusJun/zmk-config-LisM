/* SPDX-License-Identifier: MIT */
#ifndef LISM_PROSPECTOR_PALETTE_H
#define LISM_PROSPECTOR_PALETTE_H
#include <stdbool.h>
#include <stdint.h>
/* Only the display queue reads this applied state. Studio changes an atomic
 * preference instead, so every pixel in a refresh uses the same palette. */
extern bool lism_vivid;
#define LISM_PAINT(classic, vivid) (lism_vivid ? (vivid) : (classic))
/* R21 stored 0/1. Keep that ABI. Slot 1 now follows the Scanner main
 * screen (t-ogura, prospector-zmk-module v2.2.3, custom_status_screen.c).
 * Keyboard battery colors are distinct from the scanner's own battery. */
#define LISM_YELLOW 0xffcc00
#define LISM_ORANGE 0xff8800
#define LISM_BLUE   0x4a90e2
/* Match the sky and orange layer accents. Apply only to receiver titles. */
#define LISM_BLE_ONLINE_INK 0x87ceeb
#define LISM_USB_ACTIVE_INK 0xff9f43
#define LISM_GREEN  0x00cc66
/* Current profile only. The radio status is shown separately by BLE. */
static inline uint32_t lism_slot_ink(unsigned slot) {
    static const uint32_t colors[]={0x66ceff,0x53f2ae,0xffdf56,0xff89b6,0xc5a3ff};
    return slot<5 ? colors[slot] : 0xffffff;
}
#define LISM_WHITE  0xffffff
#define LISM_SUBTLE LISM_PAINT(0x3b527c,0x737e90)
#define LISM_RULE   LISM_PAINT(0x606060,0x323b48)
#define LISM_DIRECT LISM_PAINT(0x54806c,LISM_GREEN)
#define LISM_WAIT   LISM_PAINT(0xc8a56c,LISM_BLUE)
extern uint32_t lism_ble_ink;
uint32_t lism_scanner_layer(unsigned index);
static inline uint32_t lism_scanner_battery(unsigned level){
    return level>=80 ? LISM_GREEN : level>=60 ? 0x66cc00 :
           level>=40 ? LISM_YELLOW : level>=20 ? LISM_ORANGE : 0xff3333;
}
#endif
