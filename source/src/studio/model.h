/* SPDX-License-Identifier: MIT */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#define LISM_MODEL_MAGIC 0x434d534cu
#define LISM_MODEL_SCHEMA 3
#define LISM_R25_BYTES 10592
#define LISM_R7_BYTES 9940
#define LISM_MODEL_LAYERS 8
#define LISM_MODEL_KEYS 58
#define LISM_MODEL_NAMES 64
#define LISM_MODEL_COMBOS 32
#define LISM_MODEL_COMBO_KEYS 4
/* This wire image is little endian. A schema change requires an explicit
 * migration; unknown schemas must never be reformatted automatically. */
struct lism_model_binding { uint16_t name, reserved; uint32_t param1, param2; };
struct lism_model_combo {
    struct lism_model_binding binding;
    uint16_t positions[LISM_MODEL_COMBO_KEYS];
    uint8_t count, enabled, slow_release, reserved;
    uint32_t layers;
    uint16_t timeout_ms; int16_t prior_idle_ms;
    char name[32];
};
struct lism_model_holdtap { int32_t term, quick, prior, flavor; uint32_t flags; };
struct lism_sequence {
    char name[16];
    uint16_t interval;
    uint8_t count, reserved;
    uint32_t steps[12];
};
struct lism_extra {
    uint16_t cpi, idle_seconds, sleep_minutes, dim_seconds;
    uint8_t led_mode, led_percent, led_color, brightness, dim_percent, page, startup_profile, reserved;
    char aliases[5][16];
    struct lism_sequence slots[8];
    uint8_t profile_layers[5],reserved_tail[3];
};
_Static_assert(sizeof(struct lism_extra)==648, "advanced ABI");
struct lism_model {
    uint32_t magic;
    uint16_t schema, names_count;
    uint32_t bytes, reserved;
    char names[LISM_MODEL_NAMES][32];
    char layers[LISM_MODEL_LAYERS][24];
    struct lism_model_binding bindings[LISM_MODEL_LAYERS][LISM_MODEL_KEYS];
    struct lism_model_combo combos[LISM_MODEL_COMBOS];
    struct lism_model_holdtap holdtap[2];
    /* left stick, right trackball, Home JP19, Home CirclePad; 0=off, 1=on. */
    uint8_t modules[4];
    uint16_t pointer_numerator, pointer_denominator, scroll_divisor;
    uint8_t snap_enabled, swap_xy; /* R10, previously zero, same snapshot offsets */
    uint32_t reserved3[4];
    struct lism_extra extra;
    uint16_t pointer_y_numerator,pointer_y_denominator;
    /* Schema 3 appends steps 13..64. Keep every legacy offset unchanged. */
    uint32_t macro_tail[4][52];
};
_Static_assert(sizeof(struct lism_model_binding)==12, "binding ABI");
_Static_assert(sizeof(struct lism_model_combo)==64, "combo ABI");
_Static_assert(sizeof(struct lism_model_holdtap)==20, "hold-tap ABI");
_Static_assert(sizeof(struct lism_model)<16320, "snapshot slot capacity");
_Static_assert(offsetof(struct lism_model,extra)==LISM_R7_BYTES, "preserve old offsets");
_Static_assert(offsetof(struct lism_model,pointer_y_numerator)==10588 && offsetof(struct lism_model,macro_tail)==LISM_R25_BYTES && sizeof(struct lism_model)==11424,"independent axes ABI");
int lism_model_upgrade(struct lism_model *,size_t);
int lism_model_add_name(struct lism_model *, const char *);
int lism_model_validate(const struct lism_model *, unsigned role);
void lism_model_init(struct lism_model *, unsigned role);
int lism_model_stock_read(unsigned role, const struct lism_model_holdtap holdtap[2],
                          size_t offset, void *out, size_t n);

static inline uint32_t lism_step(const struct lism_model *m,unsigned slot,unsigned step) {
    return step<12 ? m->extra.slots[slot].steps[step] : m->macro_tail[slot][step-12];
}
