/*
 * Conic: combos from the conic table 1 (combo, 32 entries).
 *
 * Copied from ZMK v0.3 (v0.3-branch acfd8e5) app/src/combo.c.
 * Original: Copyright (c) 2020 The ZMK Contributors, SPDX-License-Identifier: MIT.
 * The matching logic (candidates, timeouts, capture / release / re-raise, slow release,
 * require-prior-idle) is unchanged. Changes (see conic/zmk/NOTES.md, "打鍵のふるまい"):
 *  - `combos[]` is built at run time from table 1 instead of devicetree: enabled entries with
 *    1..8 valid key positions and a binding, sorted by key count (fewest first) and then by table
 *    index, like ZMK sorts its combos. Rebuilt (when no combo is pending) after the table changed.
 *  - timeout 0 = parameter typing_combo_timeout_ms (read when it is used).
 *  - layers: bit = layer *id*. ZMK compares the mask with the index of the highest active layer;
 *    here the index is turned into its id first (the same while layers are not reordered).
 *  - an active (pressed) combo keeps a copy of its binding, key count and slow-release flag, so it
 *    is released with what was pressed even if the table changed while it was held.
 *  - a table change while keys are pending (waiting for the rest of a combo) drops the pending
 *    combo and lets the captured keys through as normal keys (they were not pressed yet).
 *  - the behavior event position of a combo is CONIC_COMBO_POSITION(table index), placed after
 *    ZMK's virtual positions (ZMK has no combos of its own when this is used).
 *  - listener / global names: conic_combo, static (ZMK's combo.c still links, without combos).
 */

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/dlist.h>
#include <zephyr/sys/util.h>
#include <zephyr/kernel.h>

#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <zmk/matrix.h>
#include <zmk/keymap.h>
#include <zmk/virtual_key_position.h>

#include "typing_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define MAX_COMBO_KEYS CONIC_COMBO_MAX_KEYS
#define MAX_COMBOS CONIC_TABLE_COMBO_COUNT

/* after ZMK's own virtual positions (sensors, ZMK combos, 32 input processors per listener) */
#define CONIC_COMBO_POSITION(table_index)                                                          \
    (ZMK_VIRTUAL_KEY_POSITION_BEHAVIOR_INPUT_PROCESSOR(0, 32) + (table_index))

struct combo_cfg {
    int32_t key_positions[MAX_COMBO_KEYS];
    int16_t key_position_len;
    int16_t require_prior_idle_ms;
    int32_t timeout_ms; /* conic: 0 = parameter typing_combo_timeout_ms */
    uint32_t layer_mask;
    struct zmk_behavior_binding behavior;
    // if slow release is set, the combo releases when the last key is released.
    // otherwise, the combo releases when the first key is released.
    bool slow_release;
    uint16_t table_index; /* conic */
};

struct active_combo {
    uint16_t combo_idx;
    /* conic: what was pressed, so that the release does not depend on the table */
    struct zmk_behavior_binding behavior;
    uint32_t position;
    int16_t key_position_len;
    bool slow_release;
    // key_positions_pressed is filled with key_positions when the combo is pressed.
    // The keys are removed from this array when they are released.
    // Once this array is empty, the behavior is released.
    uint16_t key_positions_pressed_count;
    struct zmk_position_state_changed_event key_positions_pressed[MAX_COMBO_KEYS];
};

/* conic: built from table 1 (see rebuild_combos) */
static struct combo_cfg combos[MAX_COMBOS];
static size_t combo_count;
static bool combos_dirty = true;

// We need at least 4 bytes to avoid alignment issues
#define BYTES_FOR_COMBOS_MASK DIV_ROUND_UP(MAX_COMBOS, 32)

static uint8_t pressed_keys_count = 0;
// set of keys pressed
static struct zmk_position_state_changed_event pressed_keys[MAX_COMBO_KEYS] = {};
// the set of candidate combos based on the currently pressed_keys
static uint32_t candidates[BYTES_FOR_COMBOS_MASK];
// the last candidate that was completely pressed
static int16_t fully_pressed_combo = INT16_MAX;
// a lookup dict that maps a key position to all combos on that position
static uint32_t combo_lookup[ZMK_KEYMAP_LEN][BYTES_FOR_COMBOS_MASK] = {};
// combos that have been activated and still have (some) keys pressed
// this array is always contiguous from 0.
static struct active_combo active_combos[CONFIG_CONIC_TYPING_COMBO_MAX_PRESSED] = {};
static uint8_t active_combo_count = 0;

static struct k_work_delayable timeout_task;
static int64_t timeout_task_timeout_at;

// this keeps track of the last non-combo, non-mod key tap
static int64_t last_tapped_timestamp = INT32_MIN;
// this keeps track of the last time a combo was pressed
static int64_t last_combo_timestamp = INT32_MIN;

static void store_last_tapped(int64_t timestamp) {
    if (timestamp > last_combo_timestamp) {
        last_tapped_timestamp = timestamp;
    }
}

/* conic: timeout 0 = the typing parameter */
static int32_t combo_timeout(const struct combo_cfg *combo) {
    if (combo->timeout_ms > 0) {
        return combo->timeout_ms;
    }
    return conic_typing_param(CONIC_PID_TYPING_COMBO_TIMEOUT_MS);
}

/* conic: one table entry -> combo_cfg. false if it cannot be used. */
static bool read_combo(uint16_t index, struct combo_cfg *out) {
    const uint8_t *d;
    if (conic_typing_entry(CONIC_TABLE_COMBO, index, &d) < CONIC_TABLE_COMBO_ENTRY_MIN) {
        return false;
    }
    uint8_t flags = d[CONIC_T_COMBO_FLAGS_OFF];
    uint8_t n = d[CONIC_T_COMBO_KEY_COUNT_OFF];
    if (!(flags & CONIC_T_COMBO_FLAGS_ENABLED) || n < 1 || n > MAX_COMBO_KEYS) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    for (uint8_t k = 0; k < n; k++) {
        uint8_t pos = d[CONIC_T_COMBO_KEYS_OFF + k * CONIC_T_COMBO_KEYS_STRIDE];
        if (pos >= ZMK_KEYMAP_LEN) {
            return false;
        }
        for (uint8_t j = 0; j < k; j++) {
            if (out->key_positions[j] == pos) {
                return false; /* the same key twice can never be completely pressed */
            }
        }
        out->key_positions[k] = pos;
    }
    if (!conic_typing_binding(d + CONIC_T_COMBO_BINDING_OFF, &out->behavior)) {
        return false;
    }
    out->key_position_len = n;
    out->timeout_ms = conic_typing_rd16(d + CONIC_T_COMBO_TIMEOUT_MS_OFF);
    out->require_prior_idle_ms = (int16_t)MIN(conic_typing_rd16(d + CONIC_T_COMBO_PRIOR_IDLE_MS_OFF),
                                              (uint16_t)INT16_MAX);
    out->layer_mask = conic_typing_rd32(d + CONIC_T_COMBO_LAYERS_OFF);
    out->slow_release = (flags & CONIC_T_COMBO_FLAGS_SLOW_RELEASE) != 0;
    out->table_index = index;
    return true;
}

/* conic: replaces ZMK's devicetree `combos[]` + combo_init(). Only called with nothing pending. */
static void rebuild_combos(void) {
    combo_count = 0;
    memset(combo_lookup, 0, sizeof(combo_lookup));
    if (!conic_typing_ready()) {
        return;
    }
    // ZMK orders the combos by key position length (shortest first), then devicetree order.
    for (int len = 1; len <= MAX_COMBO_KEYS; len++) {
        for (uint16_t i = 0; i < MAX_COMBOS; i++) {
            struct combo_cfg c;
            if (read_combo(i, &c) && c.key_position_len == len) {
                combos[combo_count++] = c;
            }
        }
    }
    // Store the combo key pointer in the combos array, one pointer for each key position
    for (size_t index = 0; index < combo_count; index++) {
        const struct combo_cfg *new_combo = &combos[index];
        for (size_t kp = 0; kp < new_combo->key_position_len; kp++) {
            sys_bitfield_set_bit((mem_addr_t)&combo_lookup[new_combo->key_positions[kp]], index);
        }
    }
    combos_dirty = false;
    LOG_DBG("conic combos: %d", (int)combo_count);
}

static bool combo_active_on_layer(const struct combo_cfg *combo, uint8_t layer) {
    if (!combo->layer_mask) {
        return true;
    }

    return combo->layer_mask & BIT(layer);
}

static bool is_quick_tap(const struct combo_cfg *combo, int64_t timestamp) {
    return (last_tapped_timestamp + combo->require_prior_idle_ms) > timestamp;
}

static int setup_candidates_for_first_keypress(int32_t position, int64_t timestamp) {
    int number_of_combo_candidates = 0;
    /* conic: the mask is by layer id */
    uint8_t highest_active_layer =
        zmk_keymap_layer_index_to_id(zmk_keymap_highest_layer_active());

    for (size_t i = 0; i < combo_count; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&combo_lookup[position], i)) {
            const struct combo_cfg *combo = &combos[i];
            if (combo_active_on_layer(combo, highest_active_layer) &&
                !is_quick_tap(combo, timestamp)) {
                sys_bitfield_set_bit((mem_addr_t)&candidates, i);
                number_of_combo_candidates++;
            }
        }
    }

    return number_of_combo_candidates;
}

static inline uint8_t zero_one_or_more_bits(uint32_t field) {
    if (field == 0) {
        return 0;
    }
    if ((field & (field - 1)) == 0) {
        return 1;
    }
    return 2;
}

static int filter_candidates(int32_t position) {
    int matches = 0;
    for (int i = 0; i < BYTES_FOR_COMBOS_MASK; i++) {
        candidates[i] &= combo_lookup[position][i];
        if (matches < 2) {
            matches += zero_one_or_more_bits(candidates[i]);
        }
    }

    LOG_DBG("combo matches after filter %d", matches);
    return matches;
}

static int64_t first_candidate_timeout(void) {
    if (pressed_keys_count == 0) {
        return LONG_MAX;
    }

    int64_t first_timeout = LONG_MAX;
    for (int i = 0; i < combo_count; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {
            first_timeout = MIN(first_timeout, combo_timeout(&combos[i]));
        }
    }

    return pressed_keys[0].data.timestamp + first_timeout;
}

static inline bool candidate_is_completely_pressed(const struct combo_cfg *candidate) {
    // this code assumes set(pressed_keys) <= set(candidate->key_positions)
    // this invariant is enforced by filter_candidates
    // since events may have been reraised after clearing one or more slots at
    // the start of pressed_keys (see: release_pressed_keys), we have to check
    // that each key needed to trigger the combo was pressed, not just the last.
    return candidate->key_position_len == pressed_keys_count;
}

static int cleanup(void);

static int filter_timed_out_candidates(int64_t timestamp) {
    __ASSERT(pressed_keys_count > 0, "Searching for a candidate timeout with no keys pressed");

    int remaining_candidates = 0;
    for (int i = 0; i < combo_count; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {

            if (pressed_keys[0].data.timestamp + combo_timeout(&combos[i]) > timestamp) {
                remaining_candidates++;
            } else {
                sys_bitfield_clear_bit((mem_addr_t)&candidates, i);
            }
        }
    }

    LOG_DBG(
        "after filtering out timed out combo candidates: remaining_candidates=%d timestamp=%lld",
        remaining_candidates, timestamp);

    return remaining_candidates;
}

static int capture_pressed_key(const struct zmk_position_state_changed *ev) {
    if (pressed_keys_count == MAX_COMBO_KEYS) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    pressed_keys[pressed_keys_count++] = copy_raised_zmk_position_state_changed(ev);
    return ZMK_EV_EVENT_CAPTURED;
}

const struct zmk_listener zmk_listener_conic_combo;

static int release_pressed_keys(void) {
    uint8_t count = pressed_keys_count;
    pressed_keys_count = 0;
    for (int i = 0; i < count; i++) {
        struct zmk_position_state_changed_event *ev = &pressed_keys[i];
        if (i == 0) {
            LOG_DBG("combo: releasing position event %d", ev->data.position);
            ZMK_EVENT_RELEASE(*ev);
        } else {
            // reprocess events (see tests/combo/fully-overlapping-combos-3 for why this is needed)
            LOG_DBG("combo: reraising position event %d", ev->data.position);
            ZMK_EVENT_RAISE(*ev);
        }
    }

    return count;
}

static inline int press_combo_behavior(struct active_combo *active_combo, int32_t timestamp) {
    struct zmk_behavior_binding_event event = {
        .position = active_combo->position,
        .timestamp = timestamp,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };

    last_combo_timestamp = timestamp;

    return zmk_behavior_invoke_binding(&active_combo->behavior, event, true);
}

static inline int release_combo_behavior(struct active_combo *active_combo, int32_t timestamp) {
    struct zmk_behavior_binding_event event = {
        .position = active_combo->position,
        .timestamp = timestamp,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };

    return zmk_behavior_invoke_binding(&active_combo->behavior, event, false);
}

static void move_pressed_keys_to_active_combo(struct active_combo *active_combo) {

    int combo_length = MIN(pressed_keys_count, active_combo->key_position_len);
    for (int i = 0; i < combo_length; i++) {
        active_combo->key_positions_pressed[i] = pressed_keys[i];
    }
    active_combo->key_positions_pressed_count = combo_length;

    // move any other pressed keys up
    for (int i = 0; i + combo_length < pressed_keys_count; i++) {
        pressed_keys[i] = pressed_keys[i + combo_length];
    }

    pressed_keys_count -= combo_length;
}

static struct active_combo *store_active_combo(int32_t combo_idx) {
    for (int i = 0; i < CONFIG_CONIC_TYPING_COMBO_MAX_PRESSED; i++) {
        if (active_combos[i].combo_idx == UINT16_MAX) {
            const struct combo_cfg *c = &combos[combo_idx];
            active_combos[i].combo_idx = combo_idx;
            active_combos[i].behavior = c->behavior;
            active_combos[i].position = CONIC_COMBO_POSITION(c->table_index);
            active_combos[i].key_position_len = c->key_position_len;
            active_combos[i].slow_release = c->slow_release;
            active_combo_count++;
            return &active_combos[i];
        }
    }
    LOG_ERR("Unable to store combo; already %d active. Increase "
            "CONFIG_CONIC_TYPING_COMBO_MAX_PRESSED",
            CONFIG_CONIC_TYPING_COMBO_MAX_PRESSED);
    return NULL;
}

static void activate_combo(int combo_idx) {
    struct active_combo *active_combo = store_active_combo(combo_idx);
    if (active_combo == NULL) {
        // unable to store combo
        release_pressed_keys();
        return;
    }
    move_pressed_keys_to_active_combo(active_combo);
    press_combo_behavior(active_combo, active_combo->key_positions_pressed[0].data.timestamp);
}

static void deactivate_combo(int active_combo_index) {
    active_combo_count--;
    if (active_combo_index != active_combo_count) {
        memcpy(&active_combos[active_combo_index], &active_combos[active_combo_count],
               sizeof(struct active_combo));
    }
    active_combos[active_combo_count] = (struct active_combo){0};
    active_combos[active_combo_count].combo_idx = UINT16_MAX;
}

/* returns true if a key was released. */
static bool release_combo_key(int32_t position, int64_t timestamp) {
    for (int combo_idx = 0; combo_idx < active_combo_count; combo_idx++) {
        struct active_combo *active_combo = &active_combos[combo_idx];

        bool key_released = false;
        bool all_keys_pressed =
            active_combo->key_positions_pressed_count == active_combo->key_position_len;
        bool all_keys_released = true;
        for (int i = 0; i < active_combo->key_positions_pressed_count; i++) {
            if (key_released) {
                active_combo->key_positions_pressed[i - 1] = active_combo->key_positions_pressed[i];
                all_keys_released = false;
            } else if (active_combo->key_positions_pressed[i].data.position != position) {
                all_keys_released = false;
            } else { // position matches
                key_released = true;
            }
        }

        if (key_released) {
            active_combo->key_positions_pressed_count--;
            if ((active_combo->slow_release && all_keys_released) ||
                (!active_combo->slow_release && all_keys_pressed)) {
                release_combo_behavior(active_combo, timestamp);
            }
            if (all_keys_released) {
                deactivate_combo(combo_idx);
            }
            return true;
        }
    }
    return false;
}

static int cleanup(void) {
    k_work_cancel_delayable(&timeout_task);
    memset(candidates, 0, BYTES_FOR_COMBOS_MASK * sizeof(uint32_t));
    if (fully_pressed_combo != INT16_MAX) {
        activate_combo(fully_pressed_combo);
        fully_pressed_combo = INT16_MAX;
    }
    return release_pressed_keys();
}

static void update_timeout_task(void) {
    int64_t first_timeout = first_candidate_timeout();
    if (timeout_task_timeout_at == first_timeout) {
        return;
    }
    if (first_timeout == LLONG_MAX) {
        timeout_task_timeout_at = 0;
        k_work_cancel_delayable(&timeout_task);
        return;
    }
    if (k_work_schedule(&timeout_task, K_MSEC(first_timeout - k_uptime_get())) >= 0) {
        timeout_task_timeout_at = first_timeout;
    }
}

static int position_state_down(const zmk_event_t *ev, struct zmk_position_state_changed *data) {
    int num_candidates;
    if (data->position >= ZMK_KEYMAP_LEN) { /* conic: not a key of the matrix */
        return ZMK_EV_EVENT_BUBBLE;
    }
    if (!pressed_keys_count) {
        if (combos_dirty) { /* conic: nothing is pending here, safe to rebuild */
            rebuild_combos();
        }
        num_candidates = setup_candidates_for_first_keypress(data->position, data->timestamp);
        if (num_candidates == 0) {
            return ZMK_EV_EVENT_BUBBLE;
        }
    } else {
        filter_timed_out_candidates(data->timestamp);
        num_candidates = filter_candidates(data->position);
    }

    LOG_DBG("combo: capturing position event %d", data->position);
    int ret = capture_pressed_key(data);
    update_timeout_task();

    if (num_candidates) {
        for (int i = 0; i < combo_count; i++) {
            if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {
                const struct combo_cfg *candidate_combo = &combos[i];
                if (candidate_is_completely_pressed(candidate_combo)) {
                    fully_pressed_combo = i;
                    if (num_candidates == 1) {
                        cleanup();
                    }
                }

                return ret;
            }
        }
    } else {
        cleanup();
        return ret;
    }

    return -EINVAL;
}

static int position_state_up(const zmk_event_t *ev, struct zmk_position_state_changed *data) {
    int released_keys = cleanup();
    if (release_combo_key(data->position, data->timestamp)) {
        return ZMK_EV_EVENT_HANDLED;
    }
    if (released_keys > 1) {
        // The second and further key down events are re-raised. To preserve
        // correct order for e.g. hold-taps, reraise the key up event too.
        struct zmk_position_state_changed_event dupe_ev =
            copy_raised_zmk_position_state_changed(data);
        ZMK_EVENT_RAISE(dupe_ev);
        return ZMK_EV_EVENT_CAPTURED;
    }
    return ZMK_EV_EVENT_BUBBLE;
}

static void combo_timeout_handler(struct k_work *item) {
    if (timeout_task_timeout_at == 0 || k_uptime_get() < timeout_task_timeout_at) {
        // timer was cancelled or rescheduled.
        return;
    }
    if (filter_timed_out_candidates(timeout_task_timeout_at) == 0) {
        LOG_DBG("CLEANUP!");
        cleanup();
    }

    LOG_DBG("ABOUT TO UPDATE IN TIMEOUT");
    update_timeout_task();
}

static int position_state_changed_listener(const zmk_event_t *ev) {
    struct zmk_position_state_changed *data = as_zmk_position_state_changed(ev);
    if (data == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (data->state) { // keydown
        return position_state_down(ev, data);
    } else { // keyup
        return position_state_up(ev, data);
    }
}

static int keycode_state_changed_listener(const zmk_event_t *eh) {
    struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev->state && !is_mod(ev->usage_page, ev->keycode)) {
        store_last_tapped(ev->timestamp);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

static int conic_combo_listener(const zmk_event_t *eh) {
    if (as_zmk_position_state_changed(eh) != NULL) {
        return position_state_changed_listener(eh);
    } else if (as_zmk_keycode_state_changed(eh) != NULL) {
        return keycode_state_changed_listener(eh);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_combo, conic_combo_listener);
ZMK_SUBSCRIPTION(conic_combo, zmk_position_state_changed);
ZMK_SUBSCRIPTION(conic_combo, zmk_keycode_state_changed);

/* ---------------------------------------------------------------- conic: table changes */

/* Runs after the core call that changed the table has returned (not inside the core). */
static void table_flush_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (pressed_keys_count > 0) {
        /* keys are waiting for a combo that may no longer exist: let them through as typed */
        LOG_DBG("conic combos: table changed while pending, releasing %d keys",
                (int)pressed_keys_count);
        fully_pressed_combo = INT16_MAX;
        cleanup();
    }
    if (pressed_keys_count == 0) {
        rebuild_combos();
    }
}
static K_WORK_DEFINE(table_flush_work, table_flush_cb);

void conic_typing_combo_table_changed(uint16_t index) {
    ARG_UNUSED(index);
    combos_dirty = true;
    k_work_submit(&table_flush_work);
}

static int combo_init(void) {
    for (size_t i = 0; i < CONFIG_CONIC_TYPING_COMBO_MAX_PRESSED; i++) {
        active_combos[i].combo_idx = UINT16_MAX;
    }

    k_work_init_delayable(&timeout_task, combo_timeout_handler);
    return 0;
}

SYS_INIT(combo_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
