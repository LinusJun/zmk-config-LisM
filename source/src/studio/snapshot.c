/* SPDX-License-Identifier: MIT */
#include "snapshot.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define MAGIC 0x534d534cu /* LSMS, little endian */
#define ENVELOPE 1u
#define COMMITTED 0x434d534cu

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8 * i));
}
static uint32_t crc_step(uint32_t crc, const void *data, size_t length) {
    const uint8_t *p = data;
    while (length--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return crc;
}
static int payload_crc(const struct lism_snapshot_io *io, uint32_t at, uint32_t length,
                       uint32_t *out) {
    uint8_t chunk[128]; uint32_t crc = UINT32_MAX;
    while (length) {
        size_t count = length < sizeof(chunk) ? length : sizeof(chunk);
        int rc = io->read(io->context, at, chunk, count);
        if (rc) return rc;
        crc = crc_step(crc, chunk, count); at += count; length -= count;
    }
    *out = ~crc;
    return 0;
}
/* Header offsets: magic, envelope, schema, layout, role, generation, length,
 * payload CRC, reserved[6], header CRC at 56, commit word at 60. */
static int inspect(const struct lism_snapshot_io *io, int slot, uint8_t *header) {
    int rc = io->read(io->context, slot * LISM_SNAPSHOT_SLOT_SIZE, header, LISM_SNAPSHOT_HEADER_SIZE);
    if (rc) return rc;
    if (get32(header) != MAGIC || get32(header + 60) != COMMITTED) return -ENOENT;
    if (get32(header + 4) != ENVELOPE) return -EPROTONOSUPPORT;
    if (get32(header + 56) != ~crc_step(UINT32_MAX, header, 56)) return -ENOENT;
    uint32_t length = get32(header + 24), crc;
    if (!length || length > LISM_SNAPSHOT_MAX_SIZE || !get32(header + 20)) return -EBADMSG;
    rc = payload_crc(io, slot * LISM_SNAPSHOT_SLOT_SIZE + LISM_SNAPSHOT_HEADER_SIZE, length, &crc);
    if (rc) return rc;
    return crc == get32(header + 28) ? 0 : -ENOENT;
}
static int current(const struct lism_snapshot_io *io, const struct lism_snapshot_identity *identity,
                   struct lism_snapshot_info *info) {
    uint8_t headers[2][LISM_SNAPSHOT_HEADER_SIZE];
    int result[2];
    for (int i = 0; i < 2; ++i) {
        result[i] = inspect(io, i, headers[i]);
        if (result[i] && result[i] != -ENOENT) return result[i];
    }
    if (result[0] && result[1]) return -ENOENT;
    int slot = result[0] ? 1 : result[1] ? 0 :
        (get32(headers[1] + 20) > get32(headers[0] + 20) ? 1 : 0);
    const uint8_t *h = headers[slot];
    if (get32(h + 8) != identity->schema || get32(h + 12) != identity->layout ||
        get32(h + 16) != identity->role) return -EPROTONOSUPPORT;
    if (!result[0] && !result[1] && get32(headers[0] + 20) == get32(headers[1] + 20) &&
        memcmp(headers[0], headers[1], LISM_SNAPSHOT_HEADER_SIZE)) return -EBADMSG;
    *info = (struct lism_snapshot_info){get32(h + 20), get32(h + 24), slot};
    return 0;
}
int lism_snapshot_load(const struct lism_snapshot_io *io, const struct lism_snapshot_identity *identity,
                       void *payload, size_t capacity, struct lism_snapshot_info *info) {
    if (!io || !io->read || !identity || !info || !payload) return -EINVAL;
    struct lism_snapshot_info selected;
    int rc = current(io, identity, &selected);
    if (rc) return rc;
    if (capacity < selected.length) return -ENOSPC;
    rc = io->read(io->context, selected.slot * LISM_SNAPSHOT_SLOT_SIZE + LISM_SNAPSHOT_HEADER_SIZE,
                  payload, selected.length);
    if (!rc) *info = selected;
    return rc;
}
int lism_snapshot_save(const struct lism_snapshot_io *io, const struct lism_snapshot_identity *identity,
                       const void *payload, size_t length, struct lism_snapshot_info *info) {
    if (!io || !io->read || !io->write || !io->erase || !identity || !payload || !info ||
        !length || length > LISM_SNAPSHOT_MAX_SIZE) return -EINVAL;
    struct lism_snapshot_info previous = {0, 0, 1};
    int rc = current(io, identity, &previous);
    if (rc && rc != -ENOENT) return rc;
    if (previous.generation == UINT32_MAX) return -EOVERFLOW;
    uint32_t base = (1 - previous.slot) * LISM_SNAPSHOT_SLOT_SIZE;
    uint8_t h[LISM_SNAPSHOT_HEADER_SIZE]; memset(h, 0xff, sizeof(h));
    put32(h, MAGIC); put32(h + 4, ENVELOPE); put32(h + 8, identity->schema);
    put32(h + 12, identity->layout); put32(h + 16, identity->role);
    put32(h + 20, previous.generation + 1); put32(h + 24, length);
    put32(h + 28, ~crc_step(UINT32_MAX, payload, length));
    put32(h + 56, ~crc_step(UINT32_MAX, h, 56));
    rc = io->erase(io->context, base, LISM_SNAPSHOT_SLOT_SIZE);
    if (rc) return rc;
    rc = io->write(io->context, base, h, 60);
    if (rc) return rc;
    const uint8_t *data = payload;
    size_t full = length & ~(size_t)3;
    if (full) rc = io->write(io->context, base + sizeof(h), data, full);
    if (rc) return rc;
    if (full != length) {
        uint8_t tail[4] = {0xff, 0xff, 0xff, 0xff}; memcpy(tail, data + full, length - full);
        rc = io->write(io->context, base + sizeof(h) + full, tail, 4);
        if (rc) return rc;
    }
    uint32_t crc; uint8_t check[60];
    rc = io->read(io->context, base, check, sizeof(check));
    if (rc) return rc;
    if (memcmp(h, check, sizeof(check))) return -EIO;
    rc = payload_crc(io, base + sizeof(h), length, &crc);
    if (rc) return rc;
    if (crc != get32(h + 28)) return -EIO;
    uint8_t commit[4]; put32(commit, COMMITTED);
    rc = io->write(io->context, base + 60, commit, sizeof(commit));
    if (rc) return rc;
    struct lism_snapshot_info selected;
    rc = current(io, identity, &selected);
    if (rc) return rc;
    /* Falling back to the old valid slot is recovery, not acknowledgement of
     * this save. Only the exact new generation and content may report success. */
    if (selected.slot != 1 - previous.slot ||
        selected.generation != previous.generation + 1 || selected.length != length)
        return -EIO;
    rc = io->read(io->context, base, check, sizeof(check));
    if (rc) return rc;
    if (memcmp(h, check, sizeof(check))) return -EIO;
    *info = selected;
    return 0;
}
