/*
 * Conic typing: shared helpers (see typing_internal.h).
 *
 * Table changes: the core reports changed entries through hal->table_changed
 * (conic_zmk_hal_table_changed() in hal_device.c), which calls conic_typing_table_changed().
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "conic_zmk_internal.h"
#include "typing_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

bool conic_typing_ready(void) { return conic_zmk_ready() && conic_zmk_on_sysq(); }

int conic_typing_entry(uint8_t table, uint16_t index, const uint8_t **data) {
    if (!conic_typing_ready()) {
        return -CONIC_ST_BUSY;
    }
    return conic_table_get(&conic_zmk_core, table, index, data);
}

bool conic_typing_binding(const uint8_t *p, struct zmk_behavior_binding *out) {
    conic_binding b = conic_read_binding(p);
    return conic_zmk_binding_to_zmk(&b, out);
}

int32_t conic_typing_param(uint16_t id) {
    /* before the core is ready nothing reads a table (the parts act as if they were empty) */
    return conic_typing_ready() ? conic_param(&conic_zmk_core, id) : 0;
}

int conic_typing_invoke(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event,
                        bool pressed) {
    static uint8_t nest; /* system workqueue only */
    if (nest >= CONIC_TYPING_NEST_MAX) {
        LOG_WRN("conic typing: %s not %s, called %d deep", binding->behavior_dev,
                pressed ? "pressed" : "released", nest + 1);
        return -ELOOP;
    }
    nest++;
    int ret = zmk_behavior_invoke_binding(binding, event, pressed);
    nest--;
    return ret;
}

__weak void conic_typing_combo_table_changed(uint16_t index) { ARG_UNUSED(index); }
__weak void conic_typing_macro_table_changed(uint16_t index) { ARG_UNUSED(index); }

void conic_typing_table_changed(uint8_t table, uint16_t index) {
    switch (table) {
    case CONIC_TABLE_COMBO:
        conic_typing_combo_table_changed(index);
        break;
    case CONIC_TABLE_MACRO:
        conic_typing_macro_table_changed(index);
        break;
    default:
        /* hold-tap (3, 4), tap-dance (5), mod-morph (6): read when a key is pressed and copied
         * into the press, nothing derived to rebuild */
        break;
    }
}
