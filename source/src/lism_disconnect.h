/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
bool lism_source_releasing(uint8_t source);
bool lism_disconnect_in_progress(void);
void lism_combo_discard_source(uint8_t source);
void lism_holdtap_discard_source(uint8_t source);
void lism_holdtap_before_tab_combo(const int32_t *positions, size_t count, int64_t timestamp);
