/*
 * Copyright 2026 4mple Lab
 * SPDX-License-Identifier: MIT
 *
 * The filter itself, with no Zephyr in it (tests/host runs it on a PC).
 *
 * The direction of the last few reports is kept as a decaying sum of X and Y. While it is close to
 * vertical, X is made smaller; from `full_slope` to `end_slope` (|X| / |Y| x 100) the effect fades
 * out, so nothing jumps where it ends. Y is never changed.
 */
#pragma once

#include <stdint.h>
#include <limits.h>
#include <stdlib.h>

struct straighten_params {
    int32_t strength;   /* how much of X to take away, percent (0 = off) */
    int32_t full_slope; /* up to this |X| / |Y| x 100: the whole strength */
    int32_t end_slope;  /* from this on: untouched */
    int32_t window_ms;  /* how long a report counts for the direction */
    int32_t reset_ms;   /* a pause this long starts a new movement */
};

struct straighten_state {
    int32_t x, y; /* the direction, x 256 */
    int32_t remainder;
    int64_t last_ms;
};

static inline void straighten_tick(const struct straighten_params *p, struct straighten_state *s,
                                   int64_t now_ms) {
    int64_t dt = now_ms - s->last_ms;

    s->last_ms = now_ms;
    if (dt >= p->reset_ms) {
        s->x = s->y = s->remainder = 0;
    } else if (dt > 0) {
        s->x = (int32_t)((int64_t)s->x * p->window_ms / (p->window_ms + dt));
        s->y = (int32_t)((int64_t)s->y * p->window_ms / (p->window_ms + dt));
    }
}

/* LisM: protect the accumulator against a burst of same-tick full scale reports. */
static inline int32_t straighten_sum(int32_t sum, int32_t value) {
    int64_t next=(int64_t)sum+(int64_t)value*256;
    return next>INT32_MAX ? INT32_MAX : next<INT32_MIN ? INT32_MIN : (int32_t)next;
}

static inline void straighten_y(const struct straighten_params *p, struct straighten_state *s,
                                int32_t value, int64_t now_ms) {
    straighten_tick(p, s, now_ms);
    s->y = straighten_sum(s->y, value);
}

/* Returns what is left of X. */
static inline int32_t straighten_x(const struct straighten_params *p, struct straighten_state *s,
                                   int32_t value, int64_t now_ms) {
    straighten_tick(p, s, now_ms);
    s->x = straighten_sum(s->x, value);
    if (p->strength <= 0) {
        s->remainder = 0;
        return value;
    }

    int64_t x = llabs((int64_t)s->x) * 100, y = llabs((int64_t)s->y);
    int32_t take = 0;

    if (x <= y * p->full_slope) {
        take = p->strength;
    } else if (x < y * p->end_slope) {
        take = (int32_t)(p->strength * (y * p->end_slope - x) /
                         (y * (p->end_slope - p->full_slope)));
    }

    /* What rounding cuts off is carried over, so slow movements are not lost. */
    int32_t scaled = value * (100 - take) + s->remainder;
    int32_t out = scaled / 100;

    s->remainder = scaled - out * 100;
    return out;
}
