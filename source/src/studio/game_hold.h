/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct zmk_behavior_binding;
struct zmk_behavior_binding_event;
bool lism_game_binding(const struct zmk_behavior_binding *,const struct zmk_behavior_binding_event *,bool);
void lism_game_reset(bool report);
void lism_game_source_gone(uint8_t source);
void lism_game_overlay(uint8_t *keys,size_t count);
bool lism_game_idle(void);
void lism_game_forget_taps(void);
int lism_game_control(unsigned op,uint32_t value,uint32_t expected,void *reply,size_t *length);
