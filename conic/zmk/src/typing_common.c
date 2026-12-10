/*
 * Conic typing: shared helpers (see typing_internal.h).
 *
 * Table-change hook: the core reports changed entries through hal->table_changed, which
 * core_glue.c points at conic_zmk_hal_table_changed() (hal_device.c). To get those calls without
 * editing those files, this file wraps the HAL once the core is ready: it copies the HAL the core
 * uses (core_glue.c fills it once, before conic_init) and replaces table_changed with a function
 * that calls the original first and then conic_typing_table_changed(). The swap happens on the
 * system workqueue, the only thread that uses the core after boot.
 * If hal_device.c ever calls conic_typing_table_changed() itself, drop the wrapper
 * (CONFIG_CONIC_TYPING_WRAP_TABLE_CHANGED=n) so the calls are not doubled.
 */

#include <zephyr/init.h>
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

#if IS_ENABLED(CONFIG_CONIC_TYPING_WRAP_TABLE_CHANGED)

static conic_hal wrapped_hal;
static void (*orig_table_changed)(void *ctx, uint8_t table, uint16_t index);

static void wrapped_table_changed(void *ctx, uint8_t table, uint16_t index) {
    if (orig_table_changed != NULL) {
        orig_table_changed(ctx, table, index);
    }
    conic_typing_table_changed(table, index);
}

static void hook_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(hook_work, hook_work_cb);

static void hook_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    static uint16_t tries;
    if (!conic_zmk_ready()) {
        if (++tries < 600) { /* give up after ~30 s (the core normally starts within ~0.1 s) */
            k_work_schedule(&hook_work, K_MSEC(50));
        } else {
            LOG_ERR("conic typing: core not ready, table changes are not followed");
        }
        return;
    }
    const conic_hal *cur = conic_zmk_core.hal;
    if (cur == NULL || cur == &wrapped_hal) {
        return;
    }
    wrapped_hal = *cur;
    orig_table_changed = cur->table_changed;
    wrapped_hal.table_changed = wrapped_table_changed;
    conic_zmk_core.hal = &wrapped_hal;
    /* anything derived before the hook (nothing is built before ready, but be safe) */
    conic_typing_combo_table_changed(0xFFFF);
    conic_typing_macro_table_changed(0xFFFF);
    LOG_DBG("conic typing: table_changed hooked");
}

static int typing_hook_init(void) {
    k_work_schedule(&hook_work, K_MSEC(10));
    return 0;
}

SYS_INIT(typing_hook_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#endif
