/* SPDX-License-Identifier: MIT
 * Only built into the explicitly destructive settings_reset image.
 * Normal applications retain ZMK's existing reset implementation. */
#include <zephyr/storage/flash_map.h>
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(lism_reset, LOG_LEVEL_INF);
static int erase_one(uint8_t id) {
    const struct flash_area *area;
    int rc = flash_area_open(id, &area);
    if (rc) return rc;
    rc = flash_area_erase(area, 0, area->fa_size);
    flash_area_close(area);
    return rc;
}
int zmk_settings_erase(void) {
    int rc = erase_one(FIXED_PARTITION_ID(lism_studio_partition));
    if (!rc) rc = erase_one(FIXED_PARTITION_ID(storage_partition));
    if (rc) LOG_ERR("Incomplete full reset: %d", rc);
    else LOG_INF("Both 32 KiB partitions cleared");
    return rc;
}
