/* SPDX-License-Identifier: MIT */
#pragma once
#include "model.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* Last acknowledged Studio image = active plus the originals of changed
 * blocks. RAM only, exact byte equality, no dependency on the state of flash
 * after an ambiguous write. Only accessed by Studio under config_lock, never
 * by an input event, display timer or ISR. No per-key allocations. */
enum { UNDO_BLOCK = 96, UNDO_COUNT = sizeof(struct lism_model) / UNDO_BLOCK };
_Static_assert(UNDO_COUNT <= 255 && UNDO_COUNT * UNDO_BLOCK == sizeof(struct lism_model),
               "review rollback coverage when changing the model");
struct undo_piece {
    uint8_t index;
    uint8_t bytes[UNDO_BLOCK];
};
struct undo_batch {
    struct undo_batch *next;
    uint16_t count;
    struct undo_piece piece[];
};

static void undo_free(struct undo_batch *p) {
    while (p) {
        struct undo_batch *next = p->next;
        free(p);
        p = next;
    }
}

/* Reserve all new originals before switching engines. The same block can be
 * edited arbitrarily many times but occurs just once across all batches. */
static int undo_prepare(const struct undo_batch *history,
                        const struct lism_model *live, const struct lism_model *next,
                        struct undo_batch **pending, bool *clean) {
    const uint8_t *old = (const uint8_t *)live;
    const uint8_t *data = (const uint8_t *)next;
    uint8_t seen[UNDO_COUNT] = {0};
    *pending = NULL;
    *clean = true;
    for (const struct undo_batch *p = history; p; p = p->next) {
        for (unsigned n = 0; n < p->count; ++n) {
            const struct undo_piece *b = &p->piece[n];
            seen[b->index] = 1;
            if (*clean && memcmp(data + b->index * UNDO_BLOCK, b->bytes, UNDO_BLOCK)) {
                *clean = false;
            }
        }
    }
    unsigned count = 0;
    for (unsigned i = 0; i < UNDO_COUNT; ++i) {
        unsigned off = i * UNDO_BLOCK;
        if (!seen[i] && memcmp(data + off, old + off, UNDO_BLOCK)) {
            ++count;
            seen[i] = 2;
        }
    }
    if (!count) return 0;
    *clean = false;
    struct undo_batch *batch = malloc(sizeof(*batch) + count * sizeof(struct undo_piece));
    if (!batch) return -ENOMEM;
    batch->next = NULL;
    batch->count = 0;
    for (unsigned i = 0; i < UNDO_COUNT; ++i) {
        if (seen[i] != 2) continue;
        struct undo_piece *b = &batch->piece[batch->count++];
        b->index = i;
        memcpy(b->bytes, old + i * UNDO_BLOCK, UNDO_BLOCK);
    }
    *pending = batch;
    return 0;
}

static int undo_read(const struct undo_batch *p, const struct lism_model *live,
                     size_t offset, void *out, size_t length) {
    if (offset > sizeof(*live) || length > sizeof(*live) - offset) return -EINVAL;
    uint8_t *dst = out;
    memcpy(dst, (const uint8_t *)live + offset, length);
    for (; p; p = p->next) {
        for (unsigned n = 0; n < p->count; ++n) {
            const struct undo_piece *b = &p->piece[n];
            size_t start = b->index * UNDO_BLOCK;
            size_t first = start > offset ? start : offset;
            size_t last = start + UNDO_BLOCK < offset + length ? start + UNDO_BLOCK : offset + length;
            if (first < last)
                memcpy(dst + (first - offset), b->bytes + (first - start), last - first);
        }
    }
    return 0;
}
