/*
 * Conic: build conic_board_defaults with ZMK behavior local ids (see board_defaults.h).
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "board_defaults.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define BD_MAX_ENTRIES 16
#define BD_MAX_BYTES 512

static uint8_t bd_bytes[BD_MAX_BYTES];
static conic_table_init bd_inits[BD_MAX_ENTRIES];
static conic_board_defaults bd;

const conic_board_defaults *conic_board_defaults_build(void) {
    size_t used = 0;
    size_t n = 0;

    for (size_t i = 0; i < conic_bd_entry_count && i < BD_MAX_ENTRIES; i++) {
        const struct conic_bd_entry *e = &conic_bd_entries[i];
        if (used + e->len > BD_MAX_BYTES) {
            LOG_ERR("conic: board defaults do not fit (%u bytes)", (unsigned)(used + e->len));
            break;
        }
        memcpy(bd_bytes + used, e->data, e->len);
        bd_inits[n] = (conic_table_init){
            .table = e->table, .index = e->index, .len = e->len, .data = bd_bytes + used};
        used += e->len;
        n++;
    }

    for (size_t p = 0; p < conic_bd_patch_count; p++) {
        const struct conic_bd_patch *pa = &conic_bd_patches[p];
        if (pa->entry >= n) {
            continue;
        }
        uint8_t *at = (uint8_t *)bd_inits[pa->entry].data + pa->offset;
        uint16_t name_idx = (uint16_t)(at[0] | (at[1] << 8));
        uint16_t id = CONIC_BEHAVIOR_NONE;
        if (name_idx < conic_bd_name_count) {
            zmk_behavior_local_id_t lid = zmk_behavior_get_local_id(conic_bd_names[name_idx]);
            if (lid != UINT16_MAX) {
                id = lid;
            } else {
                LOG_WRN("conic: board default behavior \"%s\" not found", conic_bd_names[name_idx]);
            }
        }
        at[0] = (uint8_t)(id & 0xFF);
        at[1] = (uint8_t)(id >> 8);
    }

    bd.tables = bd_inits;
    bd.table_count = n;
    return &bd;
}
