/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define KV_ENABLED 1u
#define KV_LARGE_BALL 2u
#define KV_MASK 3u
#define KV_COUNT 46u
#define KV_BODY 42u
struct kv_input {
    uint32_t down[2], pulse[2], cut[2];
};
struct kv_frame {
    uint64_t shown, recent;
};
/* The input producer uses the original event critical section. Never call
 * LVGL, schedule work, queue packets or delay an event here. */
static inline void kv_edge(struct kv_input *in, unsigned p, bool down) {
    if (p >= KV_COUNT) return;
    unsigned i = p >> 5;
    uint32_t b = 1u << (p & 31);
    if (down) { in->down[i] |= b; in->pulse[i] |= b; in->cut[i] &= ~b; }
    else in->down[i] &= ~b;
}
static inline void kv_cut(struct kv_input *in, unsigned p) {
    if (p >= KV_COUNT) return;
    unsigned i = p >> 5;
    uint32_t b = 1u << (p & 31);
    in->down[i] &= ~b; in->pulse[i] &= ~b; in->cut[i] |= b;
}
static inline uint64_t kv_bits(const uint32_t w[2]) {
    return w[0] | ((uint64_t)w[1] << 32);
}
/* Two frames of visibility for a press shorter than a refresh period.
 * Physical releases are never held. A disconnect cancels even the afterglow. */
static inline uint64_t kv_step(struct kv_frame *f, const struct kv_input *in, bool reset) {
    uint64_t old=f->shown;
    if (reset) { f->recent=0; f->shown=kv_bits(in->down); }
    else {
        uint64_t pulse=kv_bits(in->pulse);
        f->shown=(kv_bits(in->down) | pulse | f->recent) & ~kv_bits(in->cut);
        f->recent=pulse;
    }
    return old ^ f->shown;
}
struct kv_layout {
    uint64_t via; /* Keys that hold the current layer from the base map. */
    uint32_t revision, layers;
    uint8_t modules, active_layer;
    char names[KV_BODY][5], title[10];
    uint8_t hold[KV_BODY]; /* 0 absent, 1..4 Ctrl/Shift/Alt/GUI, 5..12 layer_tap target plus 5. */
};
uint8_t lism_view_flags(void);
bool lism_view_vivid(void);
int lism_view_command(unsigned op, uint32_t value, uint32_t expected, uint8_t *out, size_t *n);
void lism_view_take(struct kv_input *out);
int lism_view_layout(struct kv_layout *out, uint32_t state, uint8_t base);

