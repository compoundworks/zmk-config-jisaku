/*
 * Conic HAL: keymap, behaviors, layers (ZMK keymap API).
 *
 * Layers: km_get / km_set / layer_state / activate take the layer *id*; layer_info / set_name /
 * move / remove take the *index* in ZMK's order (index 0 = bottom).
 *
 * Behavior ids are ZMK behavior local ids (stable across firmware updates with
 * CONFIG_ZMK_BEHAVIOR_LOCAL_ID_TYPE_SETTINGS_TABLE). The conic core checks KM_SET / table
 * bindings with "behavior < behavior_count", while local ids start at 1 and may have gaps, so
 * behavior_count returns (largest local id + 1) and behavior_info(i) answers for local id i,
 * with an empty name for ids that no behavior uses (see NOTES.md, "behavior の番号").
 *
 * Empty binding (0xFFFF) <-> a ZMK binding without behavior (NULL); writing 0xFFFF stores &trans.
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/keymap.h>
#include <zmk/virtual_key_position.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if defined(CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN)
#define LAYER_NAME_MAX CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN
#else
#define LAYER_NAME_MAX 64 /* names come from the devicetree only (no ZMK Studio) */
#endif

static int __maybe_unused st(int zmk_err) {
    switch (zmk_err) {
    case -EINVAL:
    case -ENODEV:
        return -CONIC_ST_OUT_OF_RANGE;
    case -ENOSPC:
        return -CONIC_ST_NO_SPACE;
    case -ENOTSUP:
        return -CONIC_ST_UNSUPPORTED;
    default:
        return zmk_err < 0 ? -CONIC_ST_INTERNAL : zmk_err;
    }
}

/* ---------------------------------------------------------------- behaviors */

static const struct device *behavior_by_id(uint16_t id) {
    STRUCT_SECTION_FOREACH(zmk_behavior_local_id_map, item) {
        if (item->local_id == id && device_is_ready(item->device)) {
            return item->device;
        }
    }
    return NULL;
}

static int beh_count(void *ctx) {
    ARG_UNUSED(ctx);
    int max = -1;
    STRUCT_SECTION_FOREACH(zmk_behavior_local_id_map, item) {
        if (device_is_ready(item->device) && item->local_id != UINT16_MAX &&
            item->local_id > max) {
            max = item->local_id;
        }
    }
    return max + 1;
}

static uint8_t param_count_of(const struct device *dev) {
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    struct behavior_parameter_metadata meta = {0};
    if (behavior_get_parameter_metadata(dev, &meta) == 0) {
        uint8_t n = 0;
        for (size_t i = 0; i < meta.sets_len; i++) {
            if (meta.sets[i].param2_values_len > 0) {
                n = 2;
            } else if (meta.sets[i].param1_values_len > 0 && n < 1) {
                n = 1;
            }
        }
        return n;
    }
#else
    ARG_UNUSED(dev);
#endif
    return 2; /* unknown: allow both parameters */
}

static int beh_info(void *ctx, uint16_t index, conic_behavior_info *out) {
    ARG_UNUSED(ctx);
    const struct device *dev = behavior_by_id(index);
    out->id = index;
    if (dev == NULL) {
        out->param_count = 0;
        out->name = "";
        return 0;
    }
    out->param_count = param_count_of(dev);
    out->name = dev->name;
    return 0;
}

bool conic_zmk_binding_to_zmk(const conic_binding *in, struct zmk_behavior_binding *out) {
    if (in->behavior == CONIC_BEHAVIOR_NONE) {
        return false;
    }
    const struct device *dev = behavior_by_id(in->behavior);
    if (dev == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_LOCAL_IDS_IN_BINDINGS)
    out->local_id = in->behavior;
#endif
    out->behavior_dev = dev->name;
    out->param1 = in->param1;
    out->param2 = in->param2;
    return true;
}

/* ---------------------------------------------------------------- bindings */

static bool layer_id_ok(uint8_t layer) { return layer < ZMK_KEYMAP_LAYERS_LEN; }

static int km_get(void *ctx, uint8_t layer, uint8_t position, conic_binding *out) {
    ARG_UNUSED(ctx);
    if (!layer_id_ok(layer) || position >= ZMK_KEYMAP_LEN) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(layer, position);
    out->behavior = CONIC_BEHAVIOR_NONE;
    out->param1 = 0;
    out->param2 = 0;
    if (b == NULL || b->behavior_dev == NULL) {
        return 0;
    }
    zmk_behavior_local_id_t id = zmk_behavior_get_local_id(b->behavior_dev);
    if (id != UINT16_MAX) {
        out->behavior = id;
        out->param1 = b->param1;
        out->param2 = b->param2;
    }
    return 0;
}

#if IS_ENABLED(CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE)
static int km_set(void *ctx, uint8_t layer, uint8_t position, const conic_binding *b) {
    ARG_UNUSED(ctx);
    if (!layer_id_ok(layer) || position >= ZMK_KEYMAP_LEN) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    struct zmk_behavior_binding zb;
    if (b->behavior == CONIC_BEHAVIOR_NONE) {
        conic_binding t = {.behavior = zmk_behavior_get_local_id("transparent")};
        if (!conic_zmk_binding_to_zmk(&t, &zb)) {
            return -CONIC_ST_INTERNAL;
        }
    } else if (!conic_zmk_binding_to_zmk(b, &zb)) {
        return -CONIC_ST_NOT_FOUND;
    }
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    if (zmk_behavior_validate_binding(&zb) < 0) {
        return -CONIC_ST_BAD_ARGS;
    }
#endif
    conic_zmk_lock_keymap_changed();
    return st(zmk_keymap_set_layer_binding_at_idx(layer, position, zb));
}

static int km_save(void *ctx) {
    ARG_UNUSED(ctx);
    int err = zmk_keymap_save_changes();
    return err < 0 ? -CONIC_ST_STORAGE : 0;
}

static int km_discard(void *ctx) {
    ARG_UNUSED(ctx);
    conic_zmk_lock_keymap_changed();
    return st(zmk_keymap_discard_changes());
}

static bool km_has_unsaved(void *ctx) {
    ARG_UNUSED(ctx);
    return zmk_keymap_check_unsaved_changes() > 0;
}

static int km_factory(void *ctx) {
    ARG_UNUSED(ctx);
    conic_zmk_lock_keymap_changed();
    int err = zmk_keymap_reset_settings();
    return err < 0 ? -CONIC_ST_STORAGE : 0;
}
#endif /* CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE */

/* ---------------------------------------------------------------- layers */

static int layer_count(void *ctx) {
    ARG_UNUSED(ctx);
    int n = 0;
    for (int i = 0; i < ZMK_KEYMAP_LAYERS_LEN; i++) {
        if (zmk_keymap_layer_index_to_id(i) != ZMK_KEYMAP_LAYER_ID_INVAL) {
            n++;
        }
    }
    return n;
}

static int layer_info(void *ctx, uint8_t index, conic_layer_info *out) {
    ARG_UNUSED(ctx);
    if (index >= ZMK_KEYMAP_LAYERS_LEN) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(index);
    if (id == ZMK_KEYMAP_LAYER_ID_INVAL) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    const char *name = zmk_keymap_layer_name(id);
    out->id = id;
    out->name = name ? name : "";
    out->name_len = name ? (uint8_t)strnlen(name, LAYER_NAME_MAX) : 0;
    return 0;
}

static uint32_t layer_state(void *ctx) {
    ARG_UNUSED(ctx);
    return zmk_keymap_layer_state();
}

static void layer_activate(void *ctx, uint8_t layer) {
    ARG_UNUSED(ctx);
    if (layer_id_ok(layer)) {
        zmk_keymap_layer_activate(layer);
    }
}

static void layer_deactivate(void *ctx, uint8_t layer) {
    ARG_UNUSED(ctx);
    if (layer_id_ok(layer)) {
        zmk_keymap_layer_deactivate(layer);
    }
}

#if IS_ENABLED(CONFIG_ZMK_KEYMAP_LAYER_REORDERING)
static int layer_set_name(void *ctx, uint8_t index, const char *name, size_t len) {
    ARG_UNUSED(ctx);
    if (index >= ZMK_KEYMAP_LAYERS_LEN) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(index);
    if (id == ZMK_KEYMAP_LAYER_ID_INVAL) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    /* ZMK copies with strlcpy: hand it a NUL-terminated copy */
    char buf[CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN];
    if (len >= sizeof(buf)) {
        return -CONIC_ST_NO_SPACE;
    }
    memcpy(buf, name, len);
    buf[len] = '\0';
    return st(zmk_keymap_set_layer_name(id, buf, len));
}

static int layer_move(void *ctx, uint8_t from, uint8_t to) {
    ARG_UNUSED(ctx);
    conic_zmk_lock_keymap_changed();
    return st(zmk_keymap_move_layer(from, to));
}

static int layer_add(void *ctx) {
    ARG_UNUSED(ctx);
    conic_zmk_lock_keymap_changed();
    return st(zmk_keymap_add_layer());
}

static int layer_remove(void *ctx, uint8_t index) {
    ARG_UNUSED(ctx);
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(index);
    if (id == ZMK_KEYMAP_LAYER_ID_INVAL) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    if (zmk_keymap_layer_active(id)) {
        zmk_keymap_layer_deactivate(id);
    }
    conic_zmk_lock_keymap_changed();
    return st(zmk_keymap_remove_layer(index));
}
#endif /* CONFIG_ZMK_KEYMAP_LAYER_REORDERING */

/* ---------------------------------------------------------------- key class */

static uint8_t class_of(const struct zmk_behavior_binding *b) {
    const char *n = b->behavior_dev;
    if (strcmp(n, "mouse_key_press") == 0) {
        return CONIC_KEY_CLASS_MOUSE;
    }
    if (strcmp(n, "momentary_layer") == 0 || strcmp(n, "layer_tap") == 0 ||
        strcmp(n, "conic_layer_tap") == 0 || strcmp(n, "toggle_layer") == 0 || strcmp(n, "to_layer") == 0 ||
        strcmp(n, "sticky_layer") == 0) {
        return CONIC_KEY_CLASS_LAYER;
    }
    if (strcmp(n, "conic_aim") == 0 || strcmp(n, "conic_boost") == 0 ||
        strcmp(n, "conic_aim_tap") == 0 || strcmp(n, "conic_boost_tap") == 0) {
        return CONIC_KEY_CLASS_MODIFIER;
    }
    if (strcmp(n, "key_press") == 0) {
        /* ZMK_HID_USAGE(page, id) = page << 16 | id, implicit modifiers in bits 24..31 */
        uint32_t page = (b->param1 >> 16) & 0xFF;
        uint32_t id = b->param1 & 0xFFFF;
        if (page == 0x07 && id >= 0xE0 && id <= 0xE7) {
            return CONIC_KEY_CLASS_MODIFIER;
        }
    }
    return CONIC_KEY_CLASS_OTHER;
}

/* Same walk as zmk_keymap_position_state_changed(): top layer down to the default layer,
 * active layers only, skipping &trans and empty bindings. */
uint8_t conic_zmk_key_class(uint32_t position) {
    if (position >= ZMK_KEYMAP_LEN) {
        return CONIC_KEY_CLASS_OTHER;
    }
    zmk_keymap_layer_id_t def = zmk_keymap_layer_default();
    for (int idx = ZMK_KEYMAP_LAYERS_LEN - 1; idx >= 0; idx--) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(idx);
        if (id == ZMK_KEYMAP_LAYER_ID_INVAL || !zmk_keymap_layer_active(id)) {
            continue;
        }
        const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(id, position);
        if (b != NULL && b->behavior_dev != NULL && strcmp(b->behavior_dev, "transparent") != 0) {
            return class_of(b);
        }
        if (id == def) {
            break;
        }
    }
    return CONIC_KEY_CLASS_OTHER;
}

void conic_zmk_hal_keymap_fill(conic_hal *hal) {
    hal->behavior_count = beh_count;
    hal->behavior_info = beh_info;
    hal->km_get = km_get;
    hal->layer_count = layer_count;
    hal->layer_info = layer_info;
    hal->layer_state = layer_state;
    hal->layer_activate = layer_activate;
    hal->layer_deactivate = layer_deactivate;
#if IS_ENABLED(CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE)
    hal->km_set = km_set;
    hal->km_save = km_save;
    hal->km_discard = km_discard;
    hal->km_has_unsaved = km_has_unsaved;
    hal->km_factory_reset = km_factory;
#endif
#if IS_ENABLED(CONFIG_ZMK_KEYMAP_LAYER_REORDERING)
    hal->layer_set_name = layer_set_name;
    hal->layer_move = layer_move;
    hal->layer_add = layer_add;
    hal->layer_remove = layer_remove;
#endif
}
