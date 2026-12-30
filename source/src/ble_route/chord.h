/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Fixed physical positions for the offline/Base recovery chord.
 * 39/40 are the real right-hand bottom-row F1/F2 positions, not optional keys.
 * The route wrapper bypasses recognition during ordinary receiver-connected
 * input and non-Base standalone layers. Once started, a chord owns its edges
 * until completion even if eligibility changes. */
struct lism_mode_chord {
    bool down[2], forwarded[2], paired, armed, suppress[2];
    uint8_t first, selection;
    int64_t pressed[2], paired_at, armed_at;
    uint8_t selector_down;
    uint8_t bypass_anchors;
    uint8_t other_down[16];
    void *context;
    void (*emit)(void *, uint32_t, bool, int64_t);
    void (*request)(void *, uint8_t);
};
void lism_mode_chord_init(struct lism_mode_chord *c,
    void (*emit)(void *,uint32_t,bool,int64_t), void (*request)(void *,uint8_t), void *context);
void lism_mode_chord_event(struct lism_mode_chord *c,uint32_t position,bool pressed,int64_t now);
void lism_mode_chord_route_event(struct lism_mode_chord *c,uint32_t position,bool pressed,
                               int64_t now,bool allow_begin);
void lism_mode_chord_tick(struct lism_mode_chord *c,int64_t now);
int64_t lism_mode_chord_deadline(const struct lism_mode_chord *c);
