/* SPDX-License-Identifier: MIT */
#include "storage.h"
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/drivers/flash.h>

#define STUDIO DT_NODELABEL(lism_studio_partition)
#define LEGACY DT_NODELABEL(storage_partition)
BUILD_ASSERT(DT_REG_ADDR(STUDIO) == 0xe4000 && DT_REG_SIZE(STUDIO) == LISM_SNAPSHOT_REGION_SIZE);
BUILD_ASSERT(DT_REG_ADDR(LEGACY) == 0xec000 && DT_REG_SIZE(LEGACY) == 0x8000);
BUILD_ASSERT(CONFIG_SETTINGS_NVS_SECTOR_COUNT == 8, "Do not remount existing bonds as 16-sector NVS");
BUILD_ASSERT(!IS_ENABLED(CONFIG_NVS_DATA_CRC), "Legacy NVS format must stay unchanged");
BUILD_ASSERT(!IS_ENABLED(CONFIG_NVS_INIT_BAD_MEMORY_REGION), "Never auto-erase the legacy region");

#if defined(CONFIG_SHIELD_LISM_DONGLE)
#if defined(CONFIG_LISM_HOME_JOYSTICKS)
#define ROLE 1
#else
#define ROLE 2
#endif
#elif defined(CONFIG_SHIELD_LISM_R)
#define ROLE 3
#else
#define ROLE 4
#endif
static const struct lism_snapshot_identity identity = {1, 0x4c353801u, ROLE};
K_MUTEX_DEFINE(store_lock);

static int read_area(void *area, uint32_t off, void *data, size_t len) {
    return flash_area_read(area, off, data, len);
}
static int write_area(void *area, uint32_t off, const void *data, size_t len) {
    return flash_area_write(area, off, data, len);
}
static int erase_area(void *area, uint32_t off, size_t len) {
    return flash_area_erase(area, off, len);
}
static int access_storage(void *payload, size_t length, struct lism_snapshot_info *info, bool save) {
    if (k_is_in_isr()) return -EWOULDBLOCK;
    k_mutex_lock(&store_lock, K_FOREVER);
    const struct flash_area *area = NULL;
    int rc = flash_area_open(FIXED_PARTITION_ID(lism_studio_partition), &area);
    if (!rc) {
        struct lism_snapshot_io io = {(void *)area, read_area, write_area, erase_area};
        if (!flash_area_device_is_ready(area) || flash_get_write_block_size(area->fa_dev) != 4) {
            rc = -ENOTSUP;
        } else {
            rc = save ? lism_snapshot_save(&io, &identity, payload, length, info) :
                        lism_snapshot_load(&io, &identity, payload, length, info);
        }
        flash_area_close(area);
    }
    k_mutex_unlock(&store_lock);
    return rc;
}
int lism_studio_storage_read(void *payload, size_t capacity, struct lism_snapshot_info *info) {
    return access_storage(payload, capacity, info, false);
}
int lism_studio_storage_save(const void *payload, size_t length, struct lism_snapshot_info *info) {
    return access_storage((void *)payload, length, info, true);
}
