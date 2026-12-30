/* SPDX-License-Identifier: MIT */
#pragma once
#include "snapshot.h"

/* Call from a dedicated persistence worker, not a Bluetooth callback, input
 * critical section or system workqueue. No automatic format/migration occurs. */
int lism_studio_storage_read(void *, size_t, struct lism_snapshot_info *);
int lism_studio_storage_save(const void *, size_t, struct lism_snapshot_info *);
