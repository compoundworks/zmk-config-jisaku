/*
 * Conic (left half): "conic_sl" behavior. The right half runs it through the split link
 * (zmk_split_central_invoke_behavior) with param1 = sleep timeout in minutes (0 = never).
 * The device name must stay <= 8 characters (ZMK_SPLIT_RUN_BEHAVIOR_DEV_LEN 9 with the NUL).
 */

#define DT_DRV_COMPAT conic_behavior_sleep_time

#include <zephyr/device.h>
#include <zephyr/kernel.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

void conic_zmk_left_set_sleep(uint32_t min);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

static int on_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    ARG_UNUSED(e);
    conic_zmk_left_set_sleep(binding->param1);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    ARG_UNUSED(binding);
    ARG_UNUSED(e);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api sleep_time_api = {
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
    .binding_pressed = on_pressed,
    .binding_released = on_released,
};

BUILD_ASSERT(sizeof(DEVICE_DT_NAME(DT_DRV_INST(0))) <= 9, "split behavior names are <= 8 chars");

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &sleep_time_api);

#endif
