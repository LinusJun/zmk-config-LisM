/* SPDX-License-Identifier: MIT */
#define DT_DRV_COMPAT lism_behavior_screen_next
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#if defined(CONFIG_SHIELD_LISM_DONGLE)
#include <zmk/display.h>
extern void lism_ble_screen_toggle(void);
static void toggle_work(struct k_work *work){ARG_UNUSED(work);lism_ble_screen_toggle();}
K_WORK_DEFINE(page_work,toggle_work);
#endif
static int press(struct zmk_behavior_binding *binding,struct zmk_behavior_binding_event event){
    ARG_UNUSED(binding);ARG_UNUSED(event);
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    k_work_submit_to_queue(zmk_display_work_q(),&page_work);
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}
static int release(struct zmk_behavior_binding *binding,struct zmk_behavior_binding_event event){ARG_UNUSED(binding);ARG_UNUSED(event);return ZMK_BEHAVIOR_OPAQUE;}
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static const struct behavior_parameter_metadata metadata={.sets_len=0};
#endif
static const struct behavior_driver_api api={.binding_pressed=press,.binding_released=release,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata=&metadata,
#endif
};
BEHAVIOR_DT_INST_DEFINE(0,NULL,NULL,NULL,NULL,POST_KERNEL,CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,&api);
