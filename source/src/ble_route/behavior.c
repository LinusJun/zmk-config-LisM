/* SPDX-License-Identifier: MIT */
#define DT_DRV_COMPAT lism_behavior_kb_route
#include "mode.h"
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/split/central.h>
#include <zmk/events/position_state_changed.h>
static int press(struct zmk_behavior_binding *binding,struct zmk_behavior_binding_event event){
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    /* Only the right hand owns mode/profile selection. Left synchronization
     * uses the encrypted companion transaction; joysticks never change mode. */
    int rc=zmk_split_central_invoke_behavior(1,binding,event,true);
    if(!rc)lism_ble_ui_mode(binding->param1==1 || (binding->param1>=10 && binding->param1<15));
    return rc;
#elif defined(CONFIG_SHIELD_LISM_R)
    uint32_t command=binding->param1;
    if(command==0){lism_ble_receiver_auto();return lism_ble_request(0,-1);}
    if(command==1)return lism_ble_request(1,-1);
    if(command>=10 && command<15)return lism_ble_request(1,command-10);
    if(command>=30 && command<32){int rc=lism_ble_receiver_select(command-30);return rc?rc:lism_ble_request(0,-1);}
    return -EINVAL;
#else
    ARG_UNUSED(binding);ARG_UNUSED(event);return ZMK_BEHAVIOR_OPAQUE;
#endif
}
static int release(struct zmk_behavior_binding *binding,struct zmk_behavior_binding_event event){ARG_UNUSED(binding);ARG_UNUSED(event);return ZMK_BEHAVIOR_OPAQUE;}
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#define ROUTE_VALUE(v,label) {.display_name=label,.type=BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,.value=v}
static const struct behavior_parameter_value_metadata values[]={
    ROUTE_VALUE(0,"Receiver auto"),ROUTE_VALUE(1,"Standalone"),
    ROUTE_VALUE(10,"Standalone BLE 1"),ROUTE_VALUE(11,"Standalone BLE 2"),
    ROUTE_VALUE(12,"Standalone BLE 3"),ROUTE_VALUE(13,"Standalone BLE 4"),ROUTE_VALUE(14,"Standalone BLE 5"),
    ROUTE_VALUE(30,"Receiver 1"),ROUTE_VALUE(31,"Receiver 2")};
static const struct behavior_parameter_metadata_set sets[]={{.param1_values=values,.param1_values_len=ARRAY_SIZE(values)}};
static const struct behavior_parameter_metadata metadata={.sets=sets,.sets_len=ARRAY_SIZE(sets)};
#endif
static const struct behavior_driver_api api={.binding_pressed=press,.binding_released=release,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata=&metadata,
#endif
};
BEHAVIOR_DT_INST_DEFINE(0,NULL,NULL,NULL,NULL,POST_KERNEL,CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,&api);
