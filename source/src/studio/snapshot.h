/* SPDX-License-Identifier: MIT */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LISM_SNAPSHOT_SLOT_SIZE 16384u
#define LISM_SNAPSHOT_HEADER_SIZE 64u
#define LISM_SNAPSHOT_MAX_SIZE (LISM_SNAPSHOT_SLOT_SIZE - LISM_SNAPSHOT_HEADER_SIZE)
#define LISM_SNAPSHOT_REGION_SIZE (2u * LISM_SNAPSHOT_SLOT_SIZE)

/* I/O offsets are relative to the private 32 KiB partition, never global flash.
 * Callers serialize operations. Payloads use their own versioned encoding. */
struct lism_snapshot_io {
    void *context;
    int (*read)(void *, uint32_t, void *, size_t);
    int (*write)(void *, uint32_t, const void *, size_t);
    int (*erase)(void *, uint32_t, size_t);
};
struct lism_snapshot_identity { uint32_t schema, layout, role; };
struct lism_snapshot_info { uint32_t generation, length; int slot; };

/* -ENOENT means no committed snapshot. Incompatible valid headers are errors,
 * not an invitation to erase or restore older defaults. No read mutates flash. */
int lism_snapshot_load(const struct lism_snapshot_io *, const struct lism_snapshot_identity *,
                       void *payload, size_t capacity, struct lism_snapshot_info *);
/* Save only to the inactive slot, verify payload before writing the commit word.
 * A negative return never implies that a late interrupted commit is absent;
 * callers must read back before reporting persisted state. */
int lism_snapshot_save(const struct lism_snapshot_io *, const struct lism_snapshot_identity *,
                       const void *payload, size_t length, struct lism_snapshot_info *);
