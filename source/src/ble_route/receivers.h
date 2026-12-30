/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define LISM_RECEIVER_COUNT 2
#define LISM_RECEIVER_ADDR_LEN 7
/* Byte-only layout: settings records are independent of compiler padding. */
struct lism_receiver_bank {
    uint8_t version,count,selected;
    uint8_t address[LISM_RECEIVER_COUNT][LISM_RECEIVER_ADDR_LEN];
};
bool lism_receiver_bank_valid(const struct lism_receiver_bank *bank);
int lism_receiver_find(const struct lism_receiver_bank *bank,const void *address);
int lism_receiver_add(struct lism_receiver_bank *bank,const void *address);
int lism_receiver_select(struct lism_receiver_bank *bank,const void *address);
