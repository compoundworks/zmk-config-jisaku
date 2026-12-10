/*
 * Conic typing: shared helpers (see typing_internal.h).
 *
 * Table changes: the core reports changed entries through hal->table_changed
 * (conic_zmk_hal_table_changed() in hal_device.c), which calls conic_typing_table_changed().
 */

#include <string.h>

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

/* A press refused at the depth limit is remembered, so that its release is dropped as well
 * (otherwise the release could get through at a lower depth: a release without a press). If the
 * list is full the oldest is forgotten: its release then gets through as before (it can only let
 * go of something, never leave a key held). 8 entries need 8 refused presses held at once. */
#define CONIC_TYPING_REFUSED_MAX 8

struct refused_press {
    const char *dev;
    uint32_t param1;
    uint32_t param2;
    uint32_t position;
};

static struct refused_press refused[CONIC_TYPING_REFUSED_MAX]; /* system workqueue only */
static uint8_t refused_count;

static bool refused_match(const struct refused_press *r, const struct zmk_behavior_binding *b,
                          uint32_t position) {
    return r->position == position && r->param1 == b->param1 && r->param2 == b->param2 &&
           (r->dev == b->behavior_dev || (r->dev != NULL && b->behavior_dev != NULL &&
                                          strcmp(r->dev, b->behavior_dev) == 0));
}

static void refused_add(const struct zmk_behavior_binding *b, uint32_t position) {
    if (refused_count == CONIC_TYPING_REFUSED_MAX) {
        memmove(&refused[0], &refused[1], sizeof(refused[0]) * (CONIC_TYPING_REFUSED_MAX - 1));
        refused_count--;
    }
    refused[refused_count++] = (struct refused_press){
        .dev = b->behavior_dev, .param1 = b->param1, .param2 = b->param2, .position = position};
}

/* true = this release belongs to a refused press (and is forgotten now) */
static bool refused_take(const struct zmk_behavior_binding *b, uint32_t position) {
    for (int i = refused_count - 1; i >= 0; i--) {
        if (refused_match(&refused[i], b, position)) {
            memmove(&refused[i], &refused[i + 1], sizeof(refused[0]) * (refused_count - i - 1));
            refused_count--;
            return true;
        }
    }
    return false;
}

int conic_typing_invoke(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event,
                        bool pressed) {
    static uint8_t nest; /* system workqueue only */
    if (!pressed && refused_count > 0 && refused_take(binding, event.position)) {
        LOG_WRN("conic typing: %s not released (its press was refused)", binding->behavior_dev);
        return -ELOOP;
    }
    if (nest >= CONIC_TYPING_NEST_MAX) {
        LOG_WRN("conic typing: %s not %s, called %d deep", binding->behavior_dev,
                pressed ? "pressed" : "released", nest + 1);
        if (pressed) {
            refused_add(binding, event.position);
        }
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
