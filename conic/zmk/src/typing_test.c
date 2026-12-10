/*
 * TEST ONLY (CONFIG_CONIC_TYPING_TEST, conic/zmk/tests/typing-*): `&conic_test N` writes conic
 * table entries when pressed, the way the Conic app would (conic_table_set on the system
 * workqueue), so the native tests can check that the typing behaviors follow the tables at run
 * time. Never enable on the keyboard.
 *
 * Scenarios (param1):
 *   1  table 3 #0 (&mt): tapping term 200 -> 400 (balanced, quick-tap 150)
 *   2  table 1 #0: combo on keys 8+9 -> &kp X (was keys 20+21 -> ESC)
 *   3  table 5 #0: tap1 &kp A, tap2 &kp B (term 0 = typing_tap_dance_term_ms)
 *   4  table 6 #0: normal &kp C, Shift -> &kp D (mods LSFT|RSFT, enabled)
 *   5  table 2 #5: TAP &kp E, CALL 6;  table 2 #6: TAP &kp F, CALL 7;  table 2 #7: TAP &kp G
 *   6  table 4 #2: key 2 tapping term 400
 *   7  table 1 #0: disabled
 *   8  table 6 #0: normal &kp H, Shift -> &kp I
 *   9  table 2 #8: PRESS &kp J, WAIT 300, RELEASE &kp J
 *  10  table 2 #8: TAP &kp K
 *  11  table 3 #0 (&mt): tap-preferred 400
 *  12  parameter typing_sticky_release_ms: 1000 -> 300
 *
 * Storage / lock / key counting (they answer with a key: O = OK / true, L = LOCKED, N = other):
 *  13  storage as read at boot (conic_zmk_storage_put_named, the glue's settings names):
 *      "ver" = this version, "p/201" (typing_combo_timeout_ms) = 300 -> O if taken
 *  14  "ver" = 99 (another version), "p/201" = 400 -> O if nothing was read (the parameter is
 *      back to its default 50) and STATUS's "dropped at boot" mark is set
 *  20  command KM_SET layer 0 position 13 = &kp Z (answers its status)
 *  21  command TABLE_SET table 1 #0 = combo keys 8+9 -> &kp X (answers its status)
 *  22  command REBOOT right (only pressed while locked: it would end the test)
 *  23  parameter security_lock = 0 (as a saved setting would)   24  security_lock = 1
 *  25  the Conic Link port closed (what link_uart.c reports when DTR falls)
 *  26  table 1 #0 = combo keys 9+8+10 -> &kp X (a combo whose keys include a click key)
 *  27  O if no click key is counted as held (core mouse_held == 0)
 *  28  command HELLO (closes the lock: HAL lock_close)
 *  29  command PARAM_SET trackball_am_layer (under the lock), answers the item's status
 *  30  command PARAM_SET trackball_am_enabled (not under the lock), answers the item's status
 *  31  the saved security_lock = 0 (core's param_saved; the current value is not touched)
 *  32  command DISCARD   33  the glue is told "security_lock = 0" (must not open ZMK Studio)
 *  34  command BT_SELECT profile 0   35  command OUTPUT_SELECT 0
 *  36  O if the Bluetooth link's queue keeps whole frames, their order, and cuts MTU - 3 pieces
 *  37  the Conic Link port closes and a KM_SET (seq 0xA7) arrives right after it (test bytes "from USB")
 *  38  the status of that KM_SET (LOCKED: the close is handled before the bytes)
 */

#define DT_DRV_COMPAT conic_behavior_test_table

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/ring_buffer.h>

#include <drivers/behavior.h>
#include <dt-bindings/zmk/keys.h>
#include <zmk/behavior.h>

#include <conic/frame.h>

#include "conic_zmk_internal.h"
#include "typing_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

static uint16_t kp_id(void) { return zmk_behavior_get_local_id("key_press"); }

static void put_kp(uint8_t *p, uint32_t keycode) {
    conic_binding b = {.behavior = kp_id(), .param1 = keycode, .param2 = 0};
    conic_write_binding(p, &b);
}

static void put_empty(uint8_t *p) {
    conic_binding b = {.behavior = CONIC_BEHAVIOR_NONE};
    conic_write_binding(p, &b);
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = v & 0xFF;
    p[1] = v >> 8;
}

static void set(uint8_t table, uint16_t index, const uint8_t *d, size_t len) {
    int st = conic_table_set(&conic_zmk_core, table, index, d, len);
    LOG_INF("conic test: table %d #%d -> %d", table, index, st);
}

static void hold_tap(uint8_t flavor, uint16_t term) {
    uint8_t d[CONIC_TABLE_HOLD_TAP_ENTRY_MAX] = {0};
    d[CONIC_T_HOLD_TAP_FLAVOR_OFF] = flavor;
    put16(d + CONIC_T_HOLD_TAP_TAPPING_TERM_MS_OFF, term);
    put16(d + CONIC_T_HOLD_TAP_QUICK_TAP_MS_OFF, 150);
    set(CONIC_TABLE_HOLD_TAP, 0, d, sizeof(d));
}

static void combo(uint8_t flags, uint8_t k0, uint8_t k1, uint32_t keycode) {
    uint8_t d[CONIC_TABLE_COMBO_ENTRY_MAX];
    memset(d, 0, sizeof(d));
    d[CONIC_T_COMBO_FLAGS_OFF] = flags;
    d[CONIC_T_COMBO_KEY_COUNT_OFF] = 2;
    memset(d + CONIC_T_COMBO_KEYS_OFF, 0xFF, CONIC_COMBO_MAX_KEYS);
    d[CONIC_T_COMBO_KEYS_OFF] = k0;
    d[CONIC_T_COMBO_KEYS_OFF + 1] = k1;
    put_kp(d + CONIC_T_COMBO_BINDING_OFF, keycode);
    set(CONIC_TABLE_COMBO, 0, d, sizeof(d));
}

static void mod_morph(uint32_t normal, uint32_t morphed) {
    uint8_t d[CONIC_TABLE_MOD_MORPH_ENTRY_MAX] = {0};
    d[CONIC_T_MOD_MORPH_FLAGS_OFF] = CONIC_T_MOD_MORPH_FLAGS_ENABLED;
    d[CONIC_T_MOD_MORPH_MODS_OFF] = 0x22;
    put_kp(d + CONIC_T_MOD_MORPH_NORMAL_OFF, normal);
    put_kp(d + CONIC_T_MOD_MORPH_MORPHED_OFF, morphed);
    set(CONIC_TABLE_MOD_MORPH, 0, d, sizeof(d));
}

/* steps: {kind, keycode or ms or macro} */
static void macro(uint16_t index, const uint32_t (*steps)[2], uint8_t n) {
    uint8_t d[CONIC_TABLE_MACRO_ENTRY_MAX];
    memset(d, 0, sizeof(d));
    put16(d + CONIC_T_MACRO_WAIT_MS_OFF, 15);
    put16(d + CONIC_T_MACRO_TAP_MS_OFF, 30);
    d[CONIC_T_MACRO_STEP_COUNT_OFF] = n;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t *st = d + CONIC_T_MACRO_STEPS_OFF + i * CONIC_T_MACRO_STEPS_STRIDE;
        st[CONIC_T_MACRO_STEPS_KIND_OFF] = (uint8_t)steps[i][0];
        uint8_t *bp = st + CONIC_T_MACRO_STEPS_BINDING_OFF;
        if (steps[i][0] == CONIC_MACRO_STEP_WAIT || steps[i][0] == CONIC_MACRO_STEP_CALL) {
            conic_binding b = {.behavior = CONIC_BEHAVIOR_NONE, .param1 = steps[i][1]};
            conic_write_binding(bp, &b);
        } else {
            put_kp(bp, steps[i][1]);
        }
    }
    set(CONIC_TABLE_MACRO, index, d, CONIC_T_MACRO_STEPS_OFF + n * CONIC_T_MACRO_STEPS_STRIDE);
}

/* ---- the Bluetooth link's queue and pieces (link_ble_queue.c), without Bluetooth ---- */

RING_BUF_DECLARE(test_ble_q, 64);

static bool ble_queue_ok(void) {
    /* pieces: ATT MTU - 3, never above the buffer, never 0 */
    if (conic_ble_chunk_max(23, 62) != 20 || conic_ble_chunk_max(65, 62) != 62 ||
        conic_ble_chunk_max(247, 62) != 62 || conic_ble_chunk_max(3, 62) != 1 ||
        conic_ble_chunk_max(0, 62) != 1) {
        LOG_ERR("conic test: ble chunk_max");
        return false;
    }
    uint8_t a[30], b[25], c[20], got[64], piece[20];
    for (int i = 0; i < 30; i++) {
        a[i] = (uint8_t)(i + 1);
    }
    for (int i = 0; i < 25; i++) {
        b[i] = (uint8_t)(100 + i);
    }
    memset(c, 0xEE, sizeof(c));
    ring_buf_reset(&test_ble_q);
    if (conic_ble_q_put(&test_ble_q, a, sizeof(a)) != 30 || conic_ble_q_put(&test_ble_q, b, sizeof(b)) != 25) {
        LOG_ERR("conic test: ble put");
        return false;
    }
    /* 9 bytes left: a 20-byte frame is refused whole, nothing of it goes in */
    if (conic_ble_q_put(&test_ble_q, c, sizeof(c)) != -ENOSPC || ring_buf_size_get(&test_ble_q) != 55) {
        LOG_ERR("conic test: ble overflow");
        return false;
    }
    size_t n = 0;
    bool failed_once = false;
    for (;;) {
        size_t k = conic_ble_q_chunk(&test_ble_q, piece, conic_ble_chunk_max(23, sizeof(piece)));
        if (k == 0) {
            break;
        }
        if (k > 20) {
            return false;
        }
        if (!failed_once && n == 20) {
            failed_once = true; /* this piece "could not be sent": peek again, same bytes */
            continue;
        }
        memcpy(got + n, piece, k);
        n += k;
        conic_ble_q_consume(&test_ble_q, k);
    }
    if (n != 55 || memcmp(got, a, 30) != 0 || memcmp(got + 30, b, 25) != 0 || !failed_once) {
        LOG_ERR("conic test: ble order (%d bytes)", (int)n);
        return false;
    }
    return conic_ble_q_put(&test_ble_q, c, sizeof(c)) == 20;
}

/* ---- answers and commands ---- */

static uint32_t test_position;

static void answer(uint32_t keycode) {
    struct zmk_behavior_binding b = {.behavior_dev = "key_press", .param1 = keycode};
    struct zmk_behavior_binding_event e = {.position = test_position, .timestamp = k_uptime_get()};
    zmk_behavior_invoke_binding(&b, e, true);
    zmk_behavior_invoke_binding(&b, e, false);
}

static void answer_status(int st) { answer(st == CONIC_ST_OK ? O : st == CONIC_ST_LOCKED ? L : N); }

static int command(uint8_t op, const uint8_t *payload, uint16_t len) {
    static uint8_t seq;
    if (++seq == 0) {
        seq = 1;
    }
    conic_packet p = {.kind = CONIC_KIND_REQUEST, .seq = seq, .op = op, .len = len, .payload = payload};
    conic_handle_packet(&conic_zmk_core, &p);
    LOG_INF("conic test: op 0x%02x -> %d", op, conic_zmk_core.last_req.status);
    return conic_zmk_core.last_req.status;
}

static void put_named_i32(const char *key, int32_t v) {
    uint8_t d[4] = {v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF};
    conic_zmk_storage_put_named(key, d, sizeof(d));
}

static void put_named_ver(uint16_t v) {
    uint8_t d[2] = {v & 0xFF, v >> 8};
    conic_zmk_storage_put_named("ver", d, sizeof(d));
}

static void combo_data(uint8_t *d, const uint8_t *keys, uint8_t n, uint16_t behavior, uint32_t param1) {
    memset(d, 0, CONIC_TABLE_COMBO_ENTRY_MAX);
    d[CONIC_T_COMBO_FLAGS_OFF] = CONIC_T_COMBO_FLAGS_ENABLED;
    d[CONIC_T_COMBO_KEY_COUNT_OFF] = n;
    memset(d + CONIC_T_COMBO_KEYS_OFF, 0xFF, CONIC_COMBO_MAX_KEYS);
    memcpy(d + CONIC_T_COMBO_KEYS_OFF, keys, n);
    conic_binding b = {.behavior = behavior, .param1 = param1};
    conic_write_binding(d + CONIC_T_COMBO_BINDING_OFF, &b);
}

static void scenario(uint32_t n) {
    switch (n) {
    case 1:
        hold_tap(CONIC_HOLD_TAP_FLAVOR_BALANCED, 400);
        break;
    case 2:
        combo(CONIC_T_COMBO_FLAGS_ENABLED, 8, 9, X);
        break;
    case 3: {
        uint8_t d[CONIC_TABLE_TAP_DANCE_ENTRY_MAX] = {0};
        put_kp(d + CONIC_T_TAP_DANCE_TAP1_OFF, A);
        put_kp(d + CONIC_T_TAP_DANCE_TAP2_OFF, B);
        put_empty(d + CONIC_T_TAP_DANCE_TAP3_OFF);
        set(CONIC_TABLE_TAP_DANCE, 0, d, sizeof(d));
        break;
    }
    case 4:
        mod_morph(C, D);
        break;
    case 5: {
        static const uint32_t m5[][2] = {{CONIC_MACRO_STEP_TAP, E}, {CONIC_MACRO_STEP_CALL, 6}};
        static const uint32_t m6[][2] = {{CONIC_MACRO_STEP_TAP, F}, {CONIC_MACRO_STEP_CALL, 7}};
        static const uint32_t m7[][2] = {{CONIC_MACRO_STEP_TAP, G}};
        macro(7, m7, 1);
        macro(6, m6, 2);
        macro(5, m5, 2);
        break;
    }
    case 6: {
        uint8_t d[CONIC_TABLE_KEY_TIMING_ENTRY_MAX] = {0};
        put16(d + CONIC_T_KEY_TIMING_TAPPING_TERM_MS_OFF, 400);
        set(CONIC_TABLE_KEY_TIMING, 2, d, sizeof(d));
        break;
    }
    case 7:
        combo(0, 8, 9, X);
        break;
    case 8:
        mod_morph(H, I);
        break;
    case 9: {
        static const uint32_t m8[][2] = {
            {CONIC_MACRO_STEP_PRESS, J}, {CONIC_MACRO_STEP_WAIT, 300}, {CONIC_MACRO_STEP_RELEASE, J}};
        macro(8, m8, 3);
        break;
    }
    case 10: {
        static const uint32_t m8[][2] = {{CONIC_MACRO_STEP_TAP, K}};
        macro(8, m8, 1);
        break;
    }
    case 11:
        hold_tap(CONIC_HOLD_TAP_FLAVOR_TAP_PREFERRED, 400);
        break;
    case 12: {
        int st = conic_param_set(&conic_zmk_core, CONIC_PID_TYPING_STICKY_RELEASE_MS, 300);
        if (st != CONIC_ST_OK) {
            LOG_ERR("conic test: param set failed %d", st);
        }
        break;
    }
    case 13:
        put_named_ver(CONIC_STORAGE_VERSION);
        put_named_i32("p/201", 300);
        answer(conic_param(&conic_zmk_core, CONIC_PID_TYPING_COMBO_TIMEOUT_MS) == 300 &&
                       !conic_zmk_core.load_dropped
                   ? O
                   : N);
        break;
    case 14:
        put_named_ver(99);
        put_named_i32("p/201", 400);
        answer(conic_param(&conic_zmk_core, CONIC_PID_TYPING_COMBO_TIMEOUT_MS) == 50 &&
                       conic_zmk_core.load_dropped
                   ? O
                   : N);
        break;
    case 20: {
        uint8_t pl[3 + 10] = {0, 13, 1};
        put_kp(pl + 3, Z);
        answer_status(command(CONIC_OP_KM_SET, pl, sizeof(pl)));
        break;
    }
    case 21: {
        uint8_t pl[3 + CONIC_TABLE_COMBO_ENTRY_MAX] = {CONIC_TABLE_COMBO, 0, 0};
        static const uint8_t keys[] = {8, 9};
        combo_data(pl + 3, keys, 2, kp_id(), X);
        answer_status(command(CONIC_OP_TABLE_SET, pl, sizeof(pl)));
        break;
    }
    case 22: {
        static const uint8_t pl[2] = {CONIC_REBOOT_TARGET_RIGHT, 0};
        answer_status(command(CONIC_OP_REBOOT, pl, sizeof(pl)));
        break;
    }
    case 23:
    case 24:
        answer_status(conic_param_set(&conic_zmk_core, CONIC_PID_SYSTEM_SECURITY_LOCK, n == 23 ? 0 : 1));
        break;
    case 25:
        conic_zmk_link_closed();
        break;
    case 26: {
        uint8_t d[CONIC_TABLE_COMBO_ENTRY_MAX];
        static const uint8_t keys[] = {9, 8, 10};
        combo_data(d, keys, 3, kp_id(), X);
        set(CONIC_TABLE_COMBO, 0, d, sizeof(d));
        break;
    }
    case 27:
        answer(conic_zmk_core.mouse_held == 0 ? O : N);
        break;
    case 28: /* HELLO (a newly connected app always sends it): closes the lock */
        answer_status(command(CONIC_OP_HELLO, NULL, 0));
        break;
    case 29:   /* PARAM_SET trackball_am_layer (under the lock) -> the item's status */
    case 30: { /* PARAM_SET trackball_am_enabled (outside the lock) -> the item's status */
        uint16_t id = n == 29 ? CONIC_PID_TRACKBALL_AM_LAYER : CONIC_PID_TRACKBALL_AM_ENABLED;
        int32_t v = conic_param(&conic_zmk_core, id) == 0 ? 1 : 0; /* always a change */
        uint8_t pl[1 + 6] = {1, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)v, 0, 0, 0};
        int st = command(CONIC_OP_PARAM_SET, pl, sizeof(pl));
        /* answer: items[u8]{id u16, status u8, value i32} */
        answer_status(st != CONIC_ST_OK ? st : conic_zmk_core.resp[0] == 1 ? conic_zmk_core.resp[3] : -1);
        break;
    }
    case 31: { /* the saved security_lock is 0 (the current one stays as it is) */
        int i = conic_param_index(CONIC_PID_SYSTEM_SECURITY_LOCK);
        if (i >= 0) {
            conic_zmk_core.param_saved[i] = 0;
        }
        answer(i >= 0 ? O : N);
        break;
    }
    case 32:
        answer_status(command(CONIC_OP_DISCARD, NULL, 0));
        break;
    case 33: /* the glue told "security_lock is 0" while locked: must not open ZMK Studio */
        conic_zmk_lock_param_changed(0);
        answer(O);
        break;
    case 34: {
        static const uint8_t pl[1] = {0};
        answer_status(command(CONIC_OP_BT_SELECT, pl, sizeof(pl)));
        break;
    }
    case 35: {
        static const uint8_t pl[1] = {0};
        answer_status(command(CONIC_OP_OUTPUT_SELECT, pl, sizeof(pl)));
        break;
    }
    case 36:
        answer(ble_queue_ok() ? O : N);
        break;
    case 37: { /* the USB port closes, and a KM_SET arrives right after (same main work run) */
        uint8_t pl[3 + 10] = {0, 13, 1};
        uint8_t frame[CONIC_FRAME_MAX];
        put_kp(pl + 3, Z);
        size_t n = conic_packet_build(CONIC_KIND_REQUEST, 0xA7, CONIC_OP_KM_SET, 0, pl, sizeof(pl), frame,
                                      sizeof(frame));
        conic_zmk_link_closed();
        conic_zmk_test_rx(frame, n);
        answer(n > 0 ? O : N);
        break;
    }
    case 38: /* the status of that KM_SET */
        answer_status(conic_zmk_core.last_req.op == CONIC_OP_KM_SET && conic_zmk_core.last_req.seq == 0xA7
                          ? conic_zmk_core.last_req.status
                          : -1);
        break;
    default:
        LOG_WRN("conic test: no scenario %d", n);
        break;
    }
}

static int on_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    if (!conic_typing_ready()) {
        LOG_ERR("conic test: core not ready");
        return ZMK_BEHAVIOR_OPAQUE;
    }
    test_position = e.position;
    scenario(binding->param1);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event e) {
    ARG_UNUSED(binding);
    ARG_UNUSED(e);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api test_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define TEST_INST(n)                                                                               \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &test_api);

DT_INST_FOREACH_STATUS_OKAY(TEST_INST)

#endif
