/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
int lism_rpc_receive(const void *,size_t,uint32_t expected_epoch);
void lism_rpc_session_reset(void);
bool lism_rpc_reset_if_epoch(uint32_t expected_epoch);
