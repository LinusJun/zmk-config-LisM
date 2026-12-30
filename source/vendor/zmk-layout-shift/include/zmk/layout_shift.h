// SPDX-License-Identifier: MIT

#pragma once

#include <stdbool.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>

/**
 * Public API for reading and changing layout shift states from other modules,
 * e.g. to turn a layout map on or off depending on the connected host.
 *
 * A layout map is a device: get it with ZMK_LAYOUT_SHIFT_MAP(label), where label is
 * the node label of a `zmk,layout-shift-map` node (e.g. layout_shift_map_us_to_jis).
 * The map must be referenced or enabled so that it is not omitted from the devicetree.
 */
#define ZMK_LAYOUT_SHIFT_MAP(label) DEVICE_DT_GET(DT_NODELABEL(label))

/** Whether the layout map is active. */
bool zmk_layout_shift_is_active(const struct device *map);

/**
 * Turn the layout map on or off, as the toggle behaviors do (saved when
 * CONFIG_LAYOUT_SHIFT_PERSISTENT_STATE is enabled). Returns true when the state changed.
 */
bool zmk_layout_shift_set_active(const struct device *map, bool active);
