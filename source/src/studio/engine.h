/* SPDX-License-Identifier: MIT */
#pragma once
#include "model.h"
#include <zmk/behavior.h>
#include <zmk/event_manager.h>

unsigned lism_studio_role(void);
int lism_studio_model_binding(struct lism_model *, struct lism_model_binding *, const struct zmk_behavior_binding *);
struct zmk_behavior_binding lism_studio_native_binding(const struct lism_model *, const struct lism_model_binding *);
void lism_studio_keymap_export(struct lism_model *);
void lism_studio_keymap_apply(const struct lism_model *);
void lism_studio_combo_export(struct lism_model *);
void lism_studio_combo_apply(const struct lism_model *);
bool lism_studio_combo_idle(void);
void lism_studio_holdtap_export(struct lism_model *);
void lism_studio_holdtap_apply(const struct lism_model *);
bool lism_studio_holdtap_idle(void);
void lism_studio_event_enter(zmk_event_t *, uint8_t);
void lism_studio_event_exit(void);
bool lism_studio_position_allowed(zmk_event_t *);
bool lism_studio_behavior_queue_idle(void);
int lism_studio_model_start(void);
