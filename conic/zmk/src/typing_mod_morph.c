/*
 * Conic: mod-morph ("Shift で別の文字") from the conic table 6 (mod_morph, 16 entries).
 * `&conic_mod_morph N` ("conic,behavior-mod-morph"), N = table index.
 *
 * Copied from ZMK v0.3 (v0.3-branch acfd8e5) app/src/behaviors/behavior_mod_morph.c.
 * Original: Copyright (c) 2020 The ZMK Contributors, SPDX-License-Identifier: MIT.
 * The press / release logic is unchanged. Changes (see conic/zmk/NOTES.md):
 *  - normal / morphed bindings and mods come from table 6 entry `param1`, read at press.
 *    The binding that was pressed is copied (per entry), so the release releases it even if the
 *    table changed while the key was held.
 *  - keep-mods: the table has one flag (KEEP_MODS) instead of ZMK's mask. KEEP_MODS set =
 *    keep all of `mods` (masked_mods = 0); not set = ZMK's default without keep-mods
 *    (masked_mods = mods).
 *  - ENABLED not set: the normal binding is always used (no morph).
 *  - "Can't press the same mod-morph twice" is kept per table entry (ZMK: per instance).
 */

#define DT_DRV_COMPAT conic_behavior_mod_morph

#include <string.h>

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>
#include <zmk/behavior.h>

#include <zmk/matrix.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/modifiers_state_changed.h>
#include <zmk/hid.h>

#include "typing_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

struct behavior_mod_morph_config {
    struct zmk_behavior_binding normal_binding;
    struct zmk_behavior_binding morph_binding;
    bool has_normal, has_morph; /* conic: a table binding can be empty */
    zmk_mod_flags_t mods;
    zmk_mod_flags_t masked_mods;
};

/* conic: per table entry (ZMK: per instance) */
struct behavior_mod_morph_data {
    struct zmk_behavior_binding pressed;
    struct zmk_behavior_binding *pressed_binding;
};

static struct behavior_mod_morph_data entries[CONIC_TABLE_MOD_MORPH_COUNT];

/* conic: table 6 entry -> config */
static bool read_mod_morph(uint32_t index, struct behavior_mod_morph_config *cfg) {
    const uint8_t *d;
    memset(cfg, 0, sizeof(*cfg));
    if (conic_typing_entry(CONIC_TABLE_MOD_MORPH, (uint16_t)index, &d) <
        CONIC_TABLE_MOD_MORPH_ENTRY_MIN) {
        return false;
    }
    uint8_t flags = d[CONIC_T_MOD_MORPH_FLAGS_OFF];
    cfg->has_normal = conic_typing_binding(d + CONIC_T_MOD_MORPH_NORMAL_OFF, &cfg->normal_binding);
    if (flags & CONIC_T_MOD_MORPH_FLAGS_ENABLED) {
        cfg->has_morph =
            conic_typing_binding(d + CONIC_T_MOD_MORPH_MORPHED_OFF, &cfg->morph_binding);
        cfg->mods = d[CONIC_T_MOD_MORPH_MODS_OFF];
        cfg->masked_mods = (flags & CONIC_T_MOD_MORPH_FLAGS_KEEP_MODS) ? 0 : cfg->mods;
    }
    return true;
}

static int on_mod_morph_binding_pressed(struct zmk_behavior_binding *binding,
                                        struct zmk_behavior_binding_event event) {
    struct behavior_mod_morph_config table_cfg;
    const struct behavior_mod_morph_config *cfg = &table_cfg;
    if (binding->param1 >= CONIC_TABLE_MOD_MORPH_COUNT) {
        return -ENOTSUP;
    }
    struct behavior_mod_morph_data *data = &entries[binding->param1];

    if (data->pressed_binding != NULL) {
        LOG_ERR("Can't press the same mod-morph twice");
        return -ENOTSUP;
    }

    if (!read_mod_morph(binding->param1, &table_cfg)) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    bool morph = cfg->mods != 0 && (zmk_hid_get_explicit_mods() & cfg->mods);
    if (morph ? !cfg->has_morph : !cfg->has_normal) {
        return ZMK_BEHAVIOR_OPAQUE; /* conic: empty binding, nothing to press */
    }
    if (morph) {
        zmk_hid_masked_modifiers_set(cfg->masked_mods);
        data->pressed = cfg->morph_binding;
    } else {
        data->pressed = cfg->normal_binding;
    }
    data->pressed_binding = &data->pressed;
    return zmk_behavior_invoke_binding(data->pressed_binding, event, true);
}

static int on_mod_morph_binding_released(struct zmk_behavior_binding *binding,
                                         struct zmk_behavior_binding_event event) {
    if (binding->param1 >= CONIC_TABLE_MOD_MORPH_COUNT) {
        return -ENOTSUP;
    }
    struct behavior_mod_morph_data *data = &entries[binding->param1];

    if (data->pressed_binding == NULL) {
        LOG_DBG("Mod-morph already released"); /* conic: also an empty entry */
        return -ENOTSUP;
    }

    struct zmk_behavior_binding *pressed_binding = data->pressed_binding;
    data->pressed_binding = NULL;
    int err;
    err = zmk_behavior_invoke_binding(pressed_binding, event, false);
    zmk_hid_masked_modifiers_clear();
    return err;
}

CONIC_TYPING_INDEX_METADATA(mod_morph_metadata, "Mod-morph", CONIC_TABLE_MOD_MORPH_COUNT)

static const struct behavior_driver_api behavior_mod_morph_driver_api = {
    .binding_pressed = on_mod_morph_binding_pressed,
    .binding_released = on_mod_morph_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &mod_morph_metadata, /* conic: param1 = table 6 index */
#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
};

#define KP_INST(n)                                                                                 \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_mod_morph_driver_api);

DT_INST_FOREACH_STATUS_OKAY(KP_INST)

#endif
