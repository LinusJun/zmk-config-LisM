/*
 * SPDX-License-Identifier: MIT
 * LisM complete-frame adaptation of the scroll-axis snapping concept from
 * kot149/zmk-scroll-snap. See vendor/zmk-scroll-snap/LISM_ADAPTATION.md.
 * Only the Device override uses this processor; PAW/ESB/pointer are untouched.
 */
#define DT_DRV_COMPAT lism_input_processor_device_scroll_snap

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>
#include <drivers/input_processor.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#if defined(CONFIG_LISM_STUDIO)
#include <studio/config.h>
#endif

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

enum snap_axis { SNAP_NONE, SNAP_X, SNAP_Y };

struct snap_data {
    enum snap_axis axis;
    int64_t last_motion_ms;
    int64_t lock_until_ms;
    atomic_val_t epoch;
    int32_t remainder;
    int32_t free_x,free_y;
    uint16_t divisor;
    bool snap;
};

/* Layer events and input events can run on different work queues. Only the
 * input thread owns snap_data; layer changes publish a lazy reset token. */
static atomic_t layer_epoch;

static int snap_layer_changed(const zmk_event_t *event) {
    ARG_UNUSED(event);
    atomic_inc(&layer_epoch);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(lism_device_scroll_snap, snap_layer_changed);
ZMK_SUBSCRIPTION(lism_device_scroll_snap, zmk_layer_state_changed);

static int snap_handle(const struct device *dev, struct input_event *event,
                       uint32_t param1, uint32_t param2,
                       struct zmk_input_processor_state *state) {
    ARG_UNUSED(param1);
    ARG_UNUSED(param2);
    ARG_UNUSED(state);
    if (event->type != INPUT_EV_REL || event->code != INPUT_REL_Z) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    struct snap_data *data = dev->data;
    const int64_t now = k_uptime_get();
    const atomic_val_t epoch = atomic_get(&layer_epoch);
    uint16_t divisor=16;bool snap=true;
#if defined(CONFIG_LISM_STUDIO)
    uint16_t num,den;lism_studio_pointer_options(&num,&den,&divisor,&snap);
#endif
    if (data->epoch != epoch || now - data->last_motion_ms >= 120 || data->divisor!=divisor || data->snap!=snap) {
        *data = (struct snap_data){.epoch = epoch,.divisor=divisor,.snap=snap};
    }

    /* Compare both coordinates from ONE radio frame, before zip_zxy emits
     * separate axis events. Never compare an unsigned 0xffff as +65535. */
    const uint32_t packed = (uint32_t)event->value;
    const int32_t x = (int16_t)(packed >> 16);
    const int32_t y = (int16_t)(packed & 0xffffU);
    const int32_t ax = x < 0 ? -x : x;
    const int32_t ay = y < 0 ? -y : y;
    if (ax == 0 && ay == 0) {
        return ZMK_INPUT_PROC_CONTINUE;
    }
    if(!snap) {
        int32_t tx=x+data->free_x,ty=y+data->free_y;
        int32_t dx=tx/divisor,dy=ty/divisor;
        data->free_x=tx-dx*divisor;data->free_y=ty-dy*divisor;
        event->value=(int32_t)(((uint32_t)(uint16_t)dx<<16)|(uint16_t)dy);
        data->last_motion_ms=now;return ZMK_INPUT_PROC_CONTINUE;
    }

    enum snap_axis axis = data->axis;
    if (axis == SNAP_NONE) {
        axis = ax > ay ? SNAP_X : SNAP_Y; /* Initial 45 degrees: vertical. */
    } else {
        const int32_t primary = axis == SNAP_X ? ax : ay;
        const int32_t other = axis == SNAP_X ? ay : ax;
        /* No ongoing lock refresh. Clear perpendicular movement changes
         * axis immediately; near-diagonal wobble needs a 25% advantage. */
        if (other > primary &&
            (primary == 0 || other >= primary * 2 ||
             (now >= data->lock_until_ms && other * 4 >= primary * 5))) {
            axis = axis == SNAP_X ? SNAP_Y : SNAP_X;
        }
    }
    if (axis != data->axis) {
        data->axis = axis;
        data->lock_until_ms = now + 40;
        data->remainder = 0; /* A fractional old-axis step must not leak. */
    }
    data->last_motion_ms = now;

    /* Same 1/16 sensitivity as the old Device scroller, but 32-bit math
     * safely handles signed16 extrema + a fractional remainder. */
    const int32_t total = (axis == SNAP_X ? x : y) + data->remainder;
    const int32_t scroll = total / divisor;
    data->remainder = total - scroll * divisor;
    const uint32_t out_x = axis == SNAP_X ? (uint16_t)scroll : 0;
    const uint32_t out_y = axis == SNAP_Y ? (uint16_t)scroll : 0;
    event->value = (int32_t)((out_x << 16) | out_y);
    /* Preserve code, device and sync. Downstream mapping/Y inversion keeps
     * the existing scroll sign conventions; no delayed work or replay. */
    return ZMK_INPUT_PROC_CONTINUE;
}

static int snap_init(const struct device *dev) {
    ARG_UNUSED(dev);
    LOG_INF("LisM v5.2.2 TEST: mouse combo idle 150ms; Device frame scroll snap");
    return 0;
}

static const struct zmk_input_processor_driver_api snap_api = {
    .handle_event = snap_handle,
};

#define SNAP_INST(n) \
    static struct snap_data snap_data_##n; \
    DEVICE_DT_INST_DEFINE(n, snap_init, NULL, &snap_data_##n, NULL, POST_KERNEL, \
                          CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &snap_api);

DT_INST_FOREACH_STATUS_OKAY(SNAP_INST)
