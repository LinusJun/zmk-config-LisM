/* Host test: compile the actual firmware persistence algorithm against NOR flash semantics. */
#include "snapshot.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
static unsigned char memory[LISM_SNAPSHOT_REGION_SIZE], baseline[LISM_SNAPSHOT_REGION_SIZE];
static int remaining = -1, mutations, corrupt_readback, silent_commit_loss;
static int step(void) { if (remaining == 0) return -EIO; if (remaining > 0) --remaining; ++mutations; return 0; }
static int read_flash(void *ctx, uint32_t at, void *out, size_t len) {
    (void)ctx; assert(at + len <= sizeof(memory)); memcpy(out, memory + at, len);
    if (corrupt_readback && at == LISM_SNAPSHOT_SLOT_SIZE + 64 && len) ((unsigned char *)out)[0] ^= 1;
    return 0;
}
static int write_flash(void *ctx, uint32_t at, const void *data, size_t len) {
    (void)ctx; assert(at % 4 == 0 && len % 4 == 0 && at + len <= sizeof(memory));
    const unsigned char *p = data;
    if (silent_commit_loss && at == LISM_SNAPSHOT_SLOT_SIZE + 60 && len == 4) return 0;
    for (size_t i = 0; i < len; i += 4) {
        if (step()) return -EIO;
        for (size_t j = 0; j < 4; ++j) {
            assert((memory[at+i+j] & p[i+j]) == p[i+j]); memory[at+i+j] &= p[i+j];
        }
    }
    return 0;
}
static int erase_flash(void *ctx, uint32_t at, size_t len) {
    (void)ctx; assert(at % 4096 == 0 && len % 4096 == 0 && at + len <= sizeof(memory));
    for (size_t i = 0; i < len; i += 4096) { if (step()) return -EIO; memset(memory + at + i, 0xff, 4096); }
    return 0;
}
static const struct lism_snapshot_io io = {0, read_flash, write_flash, erase_flash};
static const struct lism_snapshot_identity identity = {1, 0x4c353801, 1};
static unsigned char data[LISM_SNAPSHOT_MAX_SIZE], result[LISM_SNAPSHOT_MAX_SIZE];
int main(void) {
    struct lism_snapshot_info info;
    memset(memory, 0x42, sizeof(memory)); /* Old application bytes, not erased flash. */
    assert(lism_snapshot_load(&io, &identity, result, sizeof(result), &info) == -ENOENT);
    assert(mutations == 0);
    assert(lism_snapshot_save(&io, &identity, "old", 3, &info) == 0);
    assert(info.slot == 0 && info.generation == 1 && info.length == 3);
    memcpy(baseline, memory, sizeof(memory));
    for (size_t i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)(i * 17 + 3);
    /* Interrupt at every erase-page and 4-byte program boundary, including just
     * before and after commit. A reload must produce either complete old or new. */
    const int max_steps = 4 + 15 + (sizeof(data) + 3) / 4 + 1;
    for (int cut = 0; cut <= max_steps; ++cut) {
        memcpy(memory, baseline, sizeof(memory)); remaining = cut;
        int rc = lism_snapshot_save(&io, &identity, data, sizeof(data), &info);
        assert(rc == 0 || rc == -EIO);
        remaining = -1;
        assert(lism_snapshot_load(&io, &identity, result, sizeof(result), &info) == 0);
        if (info.generation == 1) assert(info.length == 3 && !memcmp(result, "old", 3));
        else assert(info.generation == 2 && info.length == sizeof(data) && !memcmp(result, data, sizeof(data)));
        assert(!memcmp(memory, baseline, LISM_SNAPSHOT_SLOT_SIZE));
    }
    assert(lism_snapshot_load(&io, &identity, result, 1, &info) == -ENOSPC);
    struct lism_snapshot_identity wrong = identity; wrong.role = 2;
    int before = mutations;
    assert(lism_snapshot_save(&io, &wrong, "x", 1, &info) == -EPROTONOSUPPORT);
    assert(mutations == before);
    memory[LISM_SNAPSHOT_SLOT_SIZE + 64] ^= 1; /* Corrupt newer payload, recover old. */
    assert(lism_snapshot_load(&io, &identity, result, sizeof(result), &info) == 0 && info.generation == 1);
    memcpy(memory, baseline, sizeof(memory)); silent_commit_loss = 1;
    info = (struct lism_snapshot_info){99, 99, 99};
    assert(lism_snapshot_save(&io, &identity, data, sizeof(data), &info) == -EIO);
    assert(info.generation == 99); /* No false success/old-slot acknowledgement. */
    silent_commit_loss = 0;
    assert(lism_snapshot_load(&io, &identity, result, sizeof(result), &info) == 0 && info.generation == 1);
    memcpy(memory, baseline, sizeof(memory)); corrupt_readback = 1;
    assert(lism_snapshot_save(&io, &identity, data, sizeof(data), &info) == -EIO);
    corrupt_readback = 0;
    assert(lism_snapshot_load(&io, &identity, result, sizeof(result), &info) == 0 && info.generation == 1);
    /* Unknown envelope must not be reformatted, even if its checksum scheme changed. */
    memcpy(memory, baseline, sizeof(memory)); memory[4] = 2; before = mutations;
    assert(lism_snapshot_save(&io, &identity, "x", 1, &info) == -EPROTONOSUPPORT);
    assert(mutations == before);
    assert(lism_snapshot_save(&io, &identity, data, sizeof(data) + 1, &info) == -EINVAL);
    printf("PASS: %d power-cut boundaries, full-capacity roundtrip, role guard, CRC recovery, unknown version, bounds\n", max_steps + 1);
    return 0;
}
