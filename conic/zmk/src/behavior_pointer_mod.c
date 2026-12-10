/*
 * Conic: &conic_aim / &conic_boost ("conic,behavior-pointer-mod"). While held, pointing is slowed
 * down (AIM) or sped up (boost) by the core (conic_pointing_set_modifiers).
 */

#define DT_DRV_COMPAT conic_behavior_pointer_mod

#include <zephyr/device.h>
#include <zephyr/kernel.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "conic_zmk_internal.h"

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

struct pointer_mod_config {
    uint8_t which; /* 0 = aim, 1 = boost */
};

static int post(struct zmk_behavior_binding *binding, bool pressed) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct pointer_mod_config *cfg = dev->config;
    struct conic_zmk_ev ev = {.type = CONIC_ZMK_EV_MOD, .a = cfg->which, .b = pressed};
    conic_zmk_post(&ev);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    ARG_UNUSED(e);
    return post(binding, true);
}

static int on_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    ARG_UNUSED(e);
    return post(binding, false);
}

static const struct behavior_driver_api pointer_mod_api = {
    .locality = BEHAVIOR_LOCALITY_CENTRAL,
    .binding_pressed = on_pressed,
    .binding_released = on_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define PM_INST(n)                                                                                 \
    static const struct pointer_mod_config pointer_mod_config_##n = {                             \
        .which = DT_INST_PROP(n, boost) ? 1 : 0};                                                  \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &pointer_mod_config_##n, POST_KERNEL,             \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &pointer_mod_api);

DT_INST_FOREACH_STATUS_OKAY(PM_INST)

#endif
