/*
 * Conic typing (stage 2, second half): shared helpers for the typing behaviors that read their
 * settings from the conic tables instead of devicetree constants.
 *
 *   typing_hold_tap.c   copy of ZMK v0.3 app/src/behaviors/behavior_hold_tap.c   (tables 3 / 4)
 *   typing_combo.c      copy of ZMK v0.3 app/src/combo.c                          (table 1)
 *   typing_tap_dance.c  copy of ZMK v0.3 app/src/behaviors/behavior_tap_dance.c   (table 5)
 *   typing_mod_morph.c  copy of ZMK v0.3 app/src/behaviors/behavior_mod_morph.c   (table 6)
 *   typing_macro.c      after ZMK v0.3 app/src/behaviors/behavior_macro.c and
 *                       app/src/behavior_queue.c                                  (table 2)
 *
 * Threading: everything here runs on the system workqueue (ZMK's key events, behaviors and
 * their timers), which is also the only thread that calls the conic core (conic_zmk_internal.h).
 * The tables are read in place (conic_table_get points into the core).
 *
 * Table changes: conic_typing_table_changed() is called for every changed table entry
 * (from conic_zmk_hal_table_changed() in hal_device.c) and lets each part drop or rebuild what it derived
 * from the table. Every part copies what a press needs (bindings, times) when the press starts,
 * so a release always undoes exactly what was pressed, even if the table changed in between.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <conic/conic.h>

/* true when the core is ready and we are on the system workqueue (the only thread that may read
 * the tables). Before that, the typing behaviors act as if their tables were empty. */
bool conic_typing_ready(void);

/* One table entry (pointer into the core). Returns the length, or a negative value. */
int conic_typing_entry(uint8_t table, uint16_t index, const uint8_t **data);

/* A conic binding (10 bytes in a table entry) as a ZMK binding. false if empty / unknown. */
bool conic_typing_binding(const uint8_t *p, struct zmk_behavior_binding *out);

int32_t conic_typing_param(uint16_t id);

/* How deep the conic typing behaviors may call each other through table bindings (a mod-morph
 * whose binding is a tap-dance whose binding is that mod-morph ...): deeper calls are not made. */
#define CONIC_TYPING_NEST_MAX 4
/* zmk_behavior_invoke_binding() with that depth count (all the typing behaviors use it) */
int conic_typing_invoke(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event,
                        bool pressed);

static inline uint16_t conic_typing_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t conic_typing_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Called (on the system workqueue) after a table entry changed. */
void conic_typing_table_changed(uint8_t table, uint16_t index);

/* per part (weak no-ops when the part is not built) */
void conic_typing_combo_table_changed(uint16_t index);
void conic_typing_macro_table_changed(uint16_t index);

/* Parameter metadata "param1 = table index 0..count-1" (ZMK Studio and the HAL behavior list
 * use it to count the parameters: one). */
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#define CONIC_TYPING_INDEX_METADATA(name, label, count)                                            \
    static const struct behavior_parameter_value_metadata name##_p1[] = {{                         \
        .display_name = label,                                                                     \
        .type = BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE,                                               \
        .range = {.min = 0, .max = (count)-1},                                                     \
    }};                                                                                            \
    static const struct behavior_parameter_metadata_set name##_set = {                             \
        .param1_values = name##_p1,                                                                \
        .param1_values_len = ARRAY_SIZE(name##_p1),                                                \
    };                                                                                             \
    static const struct behavior_parameter_metadata name = {.sets_len = 1, .sets = &name##_set};
#else
#define CONIC_TYPING_INDEX_METADATA(name, label, count)
#endif
