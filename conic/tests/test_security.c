/* ロック・知らせの期限・表の中の呼び合い・保存の検査（第5回の見直しの分） */
#include <time.h>

#include "test.h"
#include "../core/src/conic_internal.h"

#define DEV_PID(dev, item) ((uint16_t)(((CONIC_PGROUP_TRACKBALL + (dev)) << 8) | (item)))


static const uint8_t lock_ops[] = {CONIC_OP_KM_SET,       CONIC_OP_KM_LAYER_SET_NAME, CONIC_OP_KM_LAYER_MOVE,
                                   CONIC_OP_KM_LAYER_ADD, CONIC_OP_KM_LAYER_REMOVE,   CONIC_OP_TABLE_SET,
                                   CONIC_OP_TABLE_CLEAR,  CONIC_OP_TABLE_RESET,       CONIC_OP_FACTORY_RESET,
                                   CONIC_OP_BT_CLEAR,     CONIC_OP_REBOOT,            CONIC_OP_BT_SELECT,
                                   CONIC_OP_OUTPUT_SELECT};
static const uint16_t lock_params[] = {CONIC_PID_SYSTEM_SECURITY_LOCK, CONIC_PID_TRACKBALL_MODE, CONIC_PID_TRACKBALL_AM_LAYER,
                                       CONIC_PID_TRACKPAD_MODE,        CONIC_PID_TRACKPAD_AM_LAYER, CONIC_PID_STICK_MODE};

static void telem_on(conic_sim *s, uint32_t mask) {
    uint8_t b[6];
    t_put32(b, mask);
    t_put16(b + 4, 0);
    t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL);
}

TEST(lock_marks_exactly_the_listed_commands) {
    int marked = 0;
    for (int op = 0; op < 256; op++) marked += conic_op_needs_unlock((uint8_t)op);
    CHECK_EQ(marked, (int)sizeof(lock_ops));
    for (size_t i = 0; i < sizeof(lock_ops); i++) CHECK(conic_op_needs_unlock(lock_ops[i]));
    CHECK(!conic_op_needs_unlock(CONIC_OP_PARAM_SET));
    CHECK(!conic_op_needs_unlock(CONIC_OP_SAVE));
    CHECK(!conic_op_needs_unlock(CONIC_OP_TELEMETRY_SET));
    CHECK(!conic_op_needs_unlock(CONIC_OP_DISCARD));
    int dirty = 0;
    for (int op = 0; op < 256; op++) dirty += conic_op_locked_when_dirty((uint8_t)op);
    CHECK_EQ(dirty, 2);
    CHECK(conic_op_locked_when_dirty(CONIC_OP_SAVE));
    CHECK(conic_op_locked_when_dirty(CONIC_OP_DISCARD));
    int pmarked = 0;
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) pmarked += conic_param_needs_unlock(conic_param_desc_at(i)->id);
    CHECK_EQ(pmarked, (int)(sizeof(lock_params) / sizeof(lock_params[0])));
    for (size_t i = 0; i < sizeof(lock_params) / sizeof(lock_params[0]); i++) CHECK(conic_param_needs_unlock(lock_params[i]));
    CHECK(!conic_param_needs_unlock(CONIC_PID_TRACKBALL_AM_ENABLED));
    CHECK(!conic_param_needs_unlock(CONIC_PID_TRACKBALL_CPI));
}

TEST(locked_commands_answer_locked_and_do_nothing) {
    conic_sim *s = t_sim();
    t_resp r;
    conic_sim_set_locked(s, true);
    CHECK(conic_is_locked(&s->core));
    uint32_t writes = s->storage_writes;
    uint8_t junk[64] = {0};
    for (size_t i = 0; i < sizeof(lock_ops); i++) {
        for (size_t len = 0; len <= 13; len += 13) /* 中身に関係なく LOCKED */
            CHECK_EQ(t_request(s, lock_ops[i], junk, len, NULL), CONIC_ST_LOCKED);
    }
    CHECK_EQ(s->storage_writes, writes);
    CHECK_EQ(s->reboot_at, 0);
    /* 読む命令とロックの外の命令は通る */
    CHECK_EQ(t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0] & 32, 32); /* STATUS の LOCKED */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_OK);
    /* 外すと通る */
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0] & 32, 0);
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OK);
    uint8_t km[13] = {0, 3, 1};
    conic_binding kp = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(km + 3, &kp);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, 13, NULL), CONIC_ST_OK);
}

TEST(hello_reports_locking_capability) {
    conic_sim *s = t_sim();
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
    CHECK(conic_get_u32(r.data + 9) & CONIC_CAP_LOCKING);
}

TEST(lock_touch_only_for_locked_changes) {
    conic_sim *s = t_sim();
    uint32_t n0 = s->lock_touches;
    /* 読む命令・HELLO 以外のあいさつ・知らせ・普通のパラメーター・SAVE では延ばさない */
    for (int i = 0; i < 50; i++) t_request(s, CONIC_OP_STATUS_GET, NULL, 0, NULL);
    t_request(s, CONIC_OP_PARAM_GET, NULL, 0, NULL);
    telem_on(s, CONIC_TELEM_INPUT);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    t_param_set(s, CONIC_PID_TRACKBALL_AM_ENABLED, 0);
    t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 7); /* 同じ値: 変わっていない */
    t_request(s, CONIC_OP_SAVE, NULL, 0, NULL);
    CHECK_EQ(s->lock_touches - n0, 0);
    /* ロックの下の命令が通った時と、ロックの下のパラメーターを変えた時に延ばす */
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OK);
    CHECK_EQ(s->lock_touches - n0, 1);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5), CONIC_ST_OK);
    CHECK_EQ(s->lock_touches - n0, 2);
    uint8_t one[3] = {1, 0, 0};
    t_put16(one + 1, CONIC_PID_TRACKBALL_AM_LAYER);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, one, 3, NULL), CONIC_ST_OK);
    CHECK_EQ(s->lock_touches - n0, 3);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 7);
    /* ロック中は延ばさない */
    conic_sim_set_locked(s, true);
    t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL);
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, NULL);
    CHECK_EQ(s->lock_touches - n0, 3);
}

TEST(hello_closes_the_lock) {
    conic_sim *s = t_sim();
    CHECK(!conic_is_locked(&s->core));
    uint32_t c0 = s->lock_closes;
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(s->lock_closes - c0, 1);
    CHECK(conic_is_locked(&s->core));
    CHECK_EQ(t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0] & 32, 32);
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_LOCKED);
    /* security_lock = 0 の時は閉じない */
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 0), CONIC_ST_OK);
    c0 = s->lock_closes;
    t_request(s, CONIC_OP_HELLO, NULL, 0, NULL);
    CHECK_EQ(s->lock_closes - c0, 0);
    CHECK(!conic_is_locked(&s->core));
}

TEST(lock_changes_forget_resend_memory) {
    conic_sim *s = t_sim();
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request_seq(s, 9, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_LOCKED);
    conic_sim_set_locked(s, false);
    CHECK(!s->core.last_req.valid);
    CHECK_EQ(t_request_seq(s, 9, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OK); /* 前の LOCKED を送り直さない */
    t_request_seq(s, 10, CONIC_OP_TABLE_RESET, b, 3, NULL);
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request_seq(s, 10, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_LOCKED); /* 前の OK を送り直さない */
}

TEST(locked_params_cannot_change_while_locked) {
    conic_sim *s = t_sim();
    conic_sim_set_locked(s, true);
    /* 筋書き: オートマウスレイヤーを「F キーと Bluetooth」のレイヤーにしようとする */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_ENABLED, 1), CONIC_ST_OK); /* 入切はよい */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5), CONIC_ST_LOCKED);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 7);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 7), CONIC_ST_OK); /* 同じ値はよい */
    for (size_t i = 0; i < sizeof(lock_params) / sizeof(lock_params[0]); i++) {
        int32_t cur = t_param_get(s, lock_params[i]);
        CHECK_EQ(t_param_set(s, lock_params[i], cur == 0 ? 1 : 0), CONIC_ST_LOCKED);
        CHECK_EQ(t_param_get(s, lock_params[i]), cur);
    }
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_MODE, CONIC_POINTER_MODE_KEYS), CONIC_ST_LOCKED);
    /* 1つの頼みの中で、ロックの下の件だけ LOCKED・ほかの件は通る */
    int32_t stick_mode = t_param_get(s, CONIC_PID_STICK_MODE);
    uint8_t req[1 + 12] = {2};
    t_put16(req + 1, CONIC_PID_TRACKBALL_CPI);
    t_put32(req + 3, 1200);
    t_put16(req + 7, CONIC_PID_STICK_MODE);
    t_put32(req + 9, (uint32_t)(stick_mode == CONIC_POINTER_MODE_KEYS ? CONIC_POINTER_MODE_CURSOR : CONIC_POINTER_MODE_KEYS));
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_SET, req, sizeof(req), &r), CONIC_ST_LOCKED);
    CHECK_EQ(r.data[1 + 2], CONIC_ST_OK);
    CHECK_EQ(r.data[1 + 7 + 2], CONIC_ST_LOCKED);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1200);
    CHECK_EQ(t_param_get(s, CONIC_PID_STICK_MODE), stick_mode);
    /* 外すと変えられる */
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 5);
}

TEST(param_reset_respects_locked_params) {
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5), CONIC_ST_OK);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200), CONIC_ST_OK);
    conic_sim_set_locked(s, true);
    /* 1件ずつ: ロックの下の件だけ変えない */
    uint8_t two[5] = {2};
    t_put16(two + 1, CONIC_PID_TRACKBALL_AM_LAYER);
    t_put16(two + 3, CONIC_PID_TRACKBALL_CPI);
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, two, 5, &r), CONIC_ST_LOCKED);
    CHECK_EQ(conic_get_u16(r.data), 1);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 5);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
    /* 全部: ロックの下の物が既定と違えば、全体を LOCKED にして何も変えない */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200), CONIC_ST_OK);
    uint8_t all[1] = {0};
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, all, 1, &r), CONIC_ST_LOCKED);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1200);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 5);
    /* ロックの下の物が既定なら、全部は通る */
    conic_sim_set_locked(s, false);
    t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 7);
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, all, 1, &r), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
}

TEST(save_and_discard_locked_only_when_lock_dirty) {
    conic_sim *s = t_sim();
    /* 普通のパラメーターだけが変わっている: ロック中でも通る */
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1400);
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1200);
    /* 保存していない割り当てがある: SAVE も DISCARD も LOCKED・何も変わらない */
    conic_sim_set_locked(s, false);
    uint8_t km[13] = {0, 3, 1};
    conic_binding kp = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(km + 3, &kp);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, 13, NULL), CONIC_ST_OK);
    conic_sim_set_locked(s, true);
    conic_sim_advance(s, CONIC_SAVE_MIN_INTERVAL_MS);
    uint32_t w = s->storage_writes;
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_LOCKED);
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_LOCKED);
    CHECK(s->km_dirty);
    CHECK_EQ(s->km.km[0][3].param1, 0x70004);
    CHECK_EQ(s->storage_writes, w);
    /* 保存していない表の1件・ロックの下のパラメーターも同じ */
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    uint8_t e[16] = {0};
    e[CONIC_T_MACRO_STEP_COUNT_OFF] = 1;
    e[CONIC_T_MACRO_STEPS_OFF] = CONIC_MACRO_STEP_TAP;
    conic_write_binding(e + CONIC_T_MACRO_STEPS_OFF + 1, &kp);
    uint8_t ts[3 + 16] = {CONIC_TABLE_MACRO, 9, 0};
    memcpy(ts + 3, e, 16);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, ts, sizeof(ts), NULL), CONIC_ST_OK);
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_LOCKED);
    conic_sim_set_locked(s, false);
    conic_sim_advance(s, CONIC_SAVE_MIN_INTERVAL_MS);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    t_param_set(s, CONIC_PID_TRACKPAD_AM_LAYER, 5);
    conic_sim_set_locked(s, true);
    conic_sim_advance(s, CONIC_SAVE_MIN_INTERVAL_MS);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_LOCKED);
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_LOCKED);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKPAD_AM_LAYER), 5);
    /* 外すと通る */
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    CHECK(!conic_has_unsaved(&s->core));
}

TEST(bt_and_output_select_are_locked) {
    conic_sim *s = t_sim();
    conic_sim_set_locked(s, true);
    uint8_t one[1] = {3};
    CHECK_EQ(t_request(s, CONIC_OP_BT_SELECT, one, 1, NULL), CONIC_ST_LOCKED);
    one[0] = CONIC_OUTPUT_BLE;
    CHECK_EQ(t_request(s, CONIC_OP_OUTPUT_SELECT, one, 1, NULL), CONIC_ST_LOCKED);
    CHECK_EQ(s->dev.output, CONIC_OUTPUT_USB);
    conic_sim_set_locked(s, false);
    CHECK_EQ(t_request(s, CONIC_OP_OUTPUT_SELECT, one, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->dev.output, CONIC_OUTPUT_BLE);
}

TEST(security_lock_off_means_always_unlocked) {
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_SECURITY_LOCK), 1);
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 0), CONIC_ST_OK); /* 外れている時は切れる */
    conic_sim_set_locked(s, true);
    CHECK(!conic_is_locked(&s->core));
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OK);
    uint8_t km[13] = {0, 3, 1};
    conic_binding kp = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(km + 3, &kp);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, 13, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.km[0][3].param1, 0x70004);
    uint8_t one[1] = {CONIC_OUTPUT_BLE};
    CHECK_EQ(t_request(s, CONIC_OP_OUTPUT_SELECT, one, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->dev.output, CONIC_OUTPUT_BLE);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 5);
    /* 0 の時はロック中でも 1 に戻せる（固くする向きはいつでも） */
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 1), CONIC_ST_OK);
    CHECK(conic_is_locked(&s->core));
}

TEST(security_lock_cannot_be_turned_off_while_locked) {
    conic_sim *s = t_sim();
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 0), CONIC_ST_LOCKED);
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_SECURITY_LOCK), 1);
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 1), CONIC_ST_OK); /* 同じ値はよい */
    /* PARAM_RESET（全部）でも切れない: 既定が 1 */
    uint8_t z[1] = {0};
    t_request(s, CONIC_OP_PARAM_RESET, z, 1, NULL);
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_SECURITY_LOCK), 1);
    /* 保存してある値が 0・今が 1 の時、ロック中の DISCARD は LOCKED で、0 の通知が1度も出ない */
    conic_sim_set_locked(s, false);
    t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 0);
    s->core.saved_once = false;
    t_request(s, CONIC_OP_SAVE, NULL, 0, NULL);
    t_param_set(s, CONIC_PID_SYSTEM_SECURITY_LOCK, 1);
    conic_sim_set_locked(s, true);
    uint32_t notes = s->param_notes;
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_LOCKED);
    CHECK_EQ(s->param_notes, notes);
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_SECURITY_LOCK), 1);
    CHECK(conic_is_locked(&s->core));
    /* 芯の口 conic_discard を直に呼んでも（命令の検査を通らない道）、ロック中は対象にしない */
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    notes = s->param_notes;
    uint16_t restored = 0;
    CHECK_EQ(conic_discard(&s->core, &restored), CONIC_ST_OK);
    CHECK_EQ(restored, 1);
    CHECK_EQ(s->param_notes - notes, 1);
    CHECK_EQ(s->last_note_id, CONIC_PID_TRACKBALL_CPI);
    CHECK_EQ(s->last_note_value, 800);
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_SECURITY_LOCK), 1);
    CHECK(conic_is_locked(&s->core));
}

TEST(lock_drops_key_telemetry) {
    conic_sim *s = t_sim();
    uint8_t b[6];
    t_put32(b, CONIC_TELEM_KEY | CONIC_TELEM_INPUT);
    t_put16(b + 4, 0);
    t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL);
    CHECK_EQ(s->core.telem_mask, CONIC_TELEM_KEY | CONIC_TELEM_INPUT);
    conic_sim_set_locked(s, true); /* 閉じた時に落ちる */
    CHECK_EQ(s->core.telem_mask, CONIC_TELEM_INPUT);
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, &r), CONIC_ST_OK); /* ロック中に選んでも落ちる */
    CHECK_EQ(conic_get_u32(r.data), CONIC_TELEM_INPUT);
    t_clear_events();
    conic_sim_key(s, 25, true);
    conic_sim_key(s, 25, false);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_KEY), 0);
}

TEST(bt_info_hides_addresses_while_locked) {
    conic_sim *s = t_sim();
    t_resp a, b;
    CHECK_EQ(t_request(s, CONIC_OP_BT_INFO, NULL, 0, &a), CONIC_ST_OK);
    int nonzero = 0;
    for (int i = 0; i < CONIC_BT_PROFILES; i++)
        for (int k = 0; k < 6; k++) nonzero += a.data[2 + 8 * i + 2 + k] != 0;
    CHECK(nonzero > 0);
    conic_sim_set_locked(s, true);
    CHECK_EQ(t_request(s, CONIC_OP_BT_INFO, NULL, 0, &b), CONIC_ST_OK);
    CHECK_EQ(a.len, b.len);
    for (int i = 0; i < CONIC_BT_PROFILES; i++) {
        CHECK_EQ(b.data[2 + 8 * i], a.data[2 + 8 * i]);
        for (int k = 0; k < 6; k++) CHECK_EQ(b.data[2 + 8 * i + 2 + k], 0);
    }
}

/* ---------------------------------------------------------------- 知らせの期限 */


TEST(telemetry_stops_on_hello_link_closed_and_after_60s) {
    conic_sim *s = t_sim();
    telem_on(s, CONIC_TELEM_INPUT);
    t_request(s, CONIC_OP_HELLO, NULL, 0, NULL);
    CHECK_EQ(s->core.telem_mask, 0);
    telem_on(s, CONIC_TELEM_INPUT);
    conic_link_closed(&s->core);
    CHECK_EQ(s->core.telem_mask, 0);
    CHECK(!s->core.link_req[CONIC_LINK_USB].valid);
    CHECK_EQ(conic_peer_link(&s->core), CONIC_LINK_NONE);
    t_request(s, CONIC_OP_HELLO, NULL, 0, NULL); /* つなぎ直した */
    conic_sim_set_locked(s, false);
    telem_on(s, CONIC_TELEM_INPUT | CONIC_TELEM_STATUS);
    conic_sim_advance(s, CONIC_TELEMETRY_LEASE_MS - 100);
    CHECK(s->core.telem_mask != 0);
    telem_on(s, CONIC_TELEM_INPUT); /* 送り直すと延びる */
    conic_sim_advance(s, CONIC_TELEMETRY_LEASE_MS - 100);
    CHECK(s->core.telem_mask != 0);
    conic_sim_advance(s, 200);
    CHECK_EQ(s->core.telem_mask, 0);
    CHECK_EQ(conic_next_tick_ms(&s->core), 0);
    t_clear_events();
    conic_sim_ball(s, 5, 5);
    conic_sim_advance(s, 100);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_INPUT), 0);
}

TEST(link_closed_drops_half_read_frame) {
    conic_sim *s = t_sim();
    uint8_t half[3] = {5, 1, 2};
    conic_sim_rx(s, half, sizeof(half));
    conic_link_closed(&s->core);
    CHECK_EQ(s->core.readers[CONIC_LINK_USB].len, 0);
    CHECK_EQ(t_request(s, CONIC_OP_STATUS_GET, NULL, 0, NULL), CONIC_ST_OK);
}

/* 何も触っていない時、どの入力・慣性・知らせの組み合わせでも、短い間で起こし続けない */
TEST(idle_never_keeps_short_ticks) {
    static const uint16_t inertia_pid[3] = {CONIC_PID_TRACKBALL_INERTIA, CONIC_PID_TRACKPAD_INERTIA, CONIC_PID_STICK_INERTIA};
    for (int dev = 0; dev < 3; dev++) {
        for (int inertia = 0; inertia < 2; inertia++) {
            for (int scroll = 0; scroll < 2; scroll++) {
                for (int telem = 0; telem < 3; telem++)
                for (int fast = 0; fast < 2; fast++) {
                    conic_sim *s = t_sim();
                    t_param_set(s, inertia_pid[dev], inertia);
                    t_param_set(s, DEV_PID(dev, CONIC_PITEM_POINTER_MODE),
                                scroll ? CONIC_POINTER_MODE_SCROLL : CONIC_POINTER_MODE_CURSOR);
                    if (telem == 1) telem_on(s, CONIC_TELEM_INPUT | CONIC_TELEM_STICK);
                    if (telem == 2) telem_on(s, CONIC_TELEM_INPUT | CONIC_TELEM_STICK | CONIC_TELEM_STATUS);
                    /* 遅い動き（慣性が始まらない速さ）と速い動きの両方 */
                    for (int i = 0; i < 5; i++) {
                        int16_t v = (int16_t)(fast && i >= 3 ? 30 : 1); /* fast = 0: 遅い動きだけ */
                        if (dev == 0) conic_sim_ball(s, v, v);
                        if (dev == 1) conic_sim_pad(s, v, v);
                        if (dev == 2) conic_sim_stick(s, (int16_t)(v * 20), 0);
                        conic_sim_advance(s, 10);
                    }
                    if (dev == 2) conic_sim_stick(s, 0, 0);
                    conic_sim_advance(s, 5000);
                    uint32_t next = conic_next_tick_ms(&s->core);
                    if (telem == 0) CHECK_EQ(next, 0);
                    else if (telem == 1) CHECK(next >= 1000); /* 期限の時刻だけ */
                    else CHECK_EQ(next, CONIC_STATUS_POLL_MS);
                    if (next != 0 && telem == 0) printf("  dev %d inertia %d scroll %d fast %d\n", dev, inertia, scroll, fast);
                }
            }
        }
    }
}

TEST(stick_keys_forget_repress_after_layer_change) {
    conic_sim *s = t_sim();
    s->core.ptr[CONIC_DEV_STICK].stick_dir = 2;
    conic_stick_keys_forget(&s->core);
    CHECK_EQ(s->core.ptr[CONIC_DEV_STICK].stick_dir, CONIC_DIR_NONE);
}

/* ---------------------------------------------------------------- 表の中の呼び合い・時間の上限 */

static int set_entry(conic_sim *s, uint8_t table, uint16_t index, const uint8_t *data, size_t len) {
    uint8_t b[CONIC_MAX_PAYLOAD];
    b[0] = table;
    t_put16(b + 1, index);
    memcpy(b + 3, data, len);
    return t_request(s, CONIC_OP_TABLE_SET, b, 3 + len, NULL);
}

static size_t macro_entry(uint8_t *e, uint8_t kind, conic_binding b) {
    memset(e, 0, 5 + 11);
    e[CONIC_T_MACRO_STEP_COUNT_OFF] = 1;
    e[CONIC_T_MACRO_STEPS_OFF] = kind;
    conic_write_binding(e + CONIC_T_MACRO_STEPS_OFF + 1, &b);
    return 5 + 11;
}

TEST(macro_steps_cannot_press_conic_macro) {
    conic_sim *s = t_sim();
    CHECK_EQ(s->core.beh_macro, CONIC_SIM_BEH_CONIC_MACRO);
    CHECK_EQ(s->core.beh_tap_dance, CONIC_SIM_BEH_CONIC_TAP_DANCE);
    CHECK_EQ(s->core.beh_mod_morph, CONIC_SIM_BEH_CONIC_MOD_MORPH);
    uint8_t e[64];
    static const uint16_t nested[3] = {CONIC_SIM_BEH_CONIC_MACRO, CONIC_SIM_BEH_CONIC_TAP_DANCE, CONIC_SIM_BEH_CONIC_MOD_MORPH};
    for (int k = 0; k < 3; k++) {
        for (uint8_t kind = CONIC_MACRO_STEP_TAP; kind <= CONIC_MACRO_STEP_RELEASE; kind++) {
            size_t n = macro_entry(e, kind, (conic_binding){nested[k], 1, 0});
            CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OUT_OF_RANGE);
        }
    }
    size_t n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_KP, 0x70004, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OK);
    /* CALL はよい */
    n = macro_entry(e, CONIC_MACRO_STEP_CALL, (conic_binding){CONIC_BEHAVIOR_NONE, 1, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OK);
}

TEST(macro_wait_limit_and_call_full_width) {
    conic_sim *s = t_sim();
    uint8_t e[64];
    size_t n = macro_entry(e, CONIC_MACRO_STEP_WAIT, (conic_binding){CONIC_BEHAVIOR_NONE, CONIC_MACRO_WAIT_MAX_MS, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OK);
    n = macro_entry(e, CONIC_MACRO_STEP_WAIT, (conic_binding){CONIC_BEHAVIOR_NONE, CONIC_MACRO_WAIT_MAX_MS + 1, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OUT_OF_RANGE);
    /* 下 8 ビットだけ見ると 1 になる番号（0x101）は拒む */
    n = macro_entry(e, CONIC_MACRO_STEP_CALL, (conic_binding){CONIC_BEHAVIOR_NONE, 0x101, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OUT_OF_RANGE);
    n = macro_entry(e, CONIC_MACRO_STEP_CALL, (conic_binding){CONIC_BEHAVIOR_NONE, 0x80000001u, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OUT_OF_RANGE);
    n = macro_entry(e, CONIC_MACRO_STEP_CALL, (conic_binding){CONIC_BEHAVIOR_NONE, 31, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OK);
}

TEST(tap_dance_and_mod_morph_cannot_nest_themselves) {
    conic_sim *s = t_sim();
    const uint8_t *d;
    uint8_t e[64];
    int len = conic_table_get(&s->core, CONIC_TABLE_TAP_DANCE, 0, &d);
    CHECK(len > 0);
    memcpy(e, d, (size_t)len);
    conic_binding td = {CONIC_SIM_BEH_CONIC_TAP_DANCE, 1, 0}, mc = {CONIC_SIM_BEH_CONIC_MACRO, 1, 0};
    conic_write_binding(e + CONIC_T_TAP_DANCE_TAP2_OFF, &td);
    CHECK_EQ(set_entry(s, CONIC_TABLE_TAP_DANCE, 0, e, (size_t)len), CONIC_ST_OUT_OF_RANGE);
    conic_write_binding(e + CONIC_T_TAP_DANCE_TAP2_OFF, &mc);
    CHECK_EQ(set_entry(s, CONIC_TABLE_TAP_DANCE, 0, e, (size_t)len), CONIC_ST_OK);
    len = conic_table_get(&s->core, CONIC_TABLE_MOD_MORPH, 0, &d);
    CHECK(len > 0);
    memcpy(e, d, (size_t)len);
    conic_binding mm = {CONIC_SIM_BEH_CONIC_MOD_MORPH, 1, 0};
    conic_write_binding(e + CONIC_T_MOD_MORPH_MORPHED_OFF, &mm);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MOD_MORPH, 0, e, (size_t)len), CONIC_ST_OUT_OF_RANGE);
    conic_write_binding(e + CONIC_T_MOD_MORPH_MORPHED_OFF, &mc);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MOD_MORPH, 0, e, (size_t)len), CONIC_ST_OK);
}

TEST(hal_binding_validate_applies_to_tables_and_km_set) {
    conic_sim *s = t_sim();
    /* 練習の相手の検査: 引数の無い behavior（&trans）に引数を付けたら拒む */
    uint8_t e[64];
    size_t n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_TRANS, 5, 0});
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 0, e, n), CONIC_ST_OUT_OF_RANGE);
    uint8_t km[13] = {0, 3, 1};
    conic_binding bad = {CONIC_SIM_BEH_TRANS, 5, 0};
    conic_write_binding(km + 3, &bad);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, 13, NULL), CONIC_ST_OUT_OF_RANGE);
    conic_binding good = {CONIC_SIM_BEH_TRANS, 0, 0};
    conic_write_binding(km + 3, &good);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, 13, NULL), CONIC_ST_OK);
}

TEST(km_set_checks_all_then_rolls_back_on_hal_failure) {
    conic_sim *s = t_sim();
    uint8_t km[3 + 30] = {0, 10, 3};
    conic_binding before[3];
    for (int i = 0; i < 3; i++) before[i] = s->km.km[0][10 + i];
    conic_binding a = {CONIC_SIM_BEH_KP, 0x70004, 0}, bad = {CONIC_SIM_BEH_TRANS, 5, 0};
    conic_write_binding(km + 3, &a);
    conic_write_binding(km + 13, &a);
    conic_write_binding(km + 23, &bad); /* 3つ目が検査に通らない: 1つも書かない */
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, sizeof(km), NULL), CONIC_ST_OUT_OF_RANGE);
    for (int i = 0; i < 3; i++) CHECK(!memcmp(&s->km.km[0][10 + i], &before[i], sizeof(conic_binding)));
    conic_write_binding(km + 23, &a);
    s->km_set_fail_in = 3; /* 3つ目を書く時に HAL が失敗する: 書いた2つを戻す */
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, sizeof(km), NULL), CONIC_ST_STORAGE);
    for (int i = 0; i < 3; i++) CHECK(!memcmp(&s->km.km[0][10 + i], &before[i], sizeof(conic_binding)));
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, km, sizeof(km), NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.km[0][12].param1, 0x70004);
}

/* ---------------------------------------------------------------- SAVE と保存の読み込み */

TEST(save_minimum_interval) {
    conic_sim *s = t_sim();
    t_resp r;
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, &r), CONIC_ST_OK);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1400);
    uint32_t w = s->storage_writes;
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, &r), CONIC_ST_BUSY);
    CHECK_EQ(conic_get_u16(r.data), 0);
    CHECK_EQ(s->storage_writes, w);
    CHECK(conic_has_unsaved(&s->core));
    conic_sim_advance(s, CONIC_SAVE_MIN_INTERVAL_MS);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 1);
}

static void put_raw(conic_sim *s, uint32_t key, const uint8_t *d, size_t n) {
    CHECK_EQ(s->core.hal->storage_write(s->core.hal->ctx, key, d, n), 0);
}

TEST(load_applies_same_checks_and_reports_dropped) {
    conic_sim *s = t_sim();
    uint8_t e[64], def[8][CONIC_MAX_PAYLOAD];
    int def_len[8];
    for (uint16_t i = 0; i < 8; i++) {
        const uint8_t *d;
        def_len[i] = conic_table_get(&s->core, CONIC_TABLE_MACRO, i, &d);
        memcpy(def[i], d, (size_t)def_len[i]);
    }
    size_t n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_CONIC_MACRO, 1, 0});
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 2), e, n);
    n = macro_entry(e, CONIC_MACRO_STEP_WAIT, (conic_binding){CONIC_BEHAVIOR_NONE, 60000, 0});
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 3), e, n);
    n = macro_entry(e, CONIC_MACRO_STEP_CALL, (conic_binding){CONIC_BEHAVIOR_NONE, 0x104, 0});
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 4), e, n);
    n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_CONIC_TAP_DANCE, 1, 0}); /* マクロ → 2回押し */
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 7), e, n);
    n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_TRANS, 9, 0}); /* HAL の検査 */
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 5), e, n);
    n = macro_entry(e, CONIC_MACRO_STEP_TAP, (conic_binding){CONIC_SIM_BEH_KP, 0x70005, 0});
    put_raw(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_MACRO, 6), e, n);
    conic_sim_restart(s);
    for (uint16_t i = 2; i <= 7; i++) { /* 検査に通らない物は板の既定に戻る */
        if (i == 6) continue;
        const uint8_t *d;
        int n2 = conic_table_get(&s->core, CONIC_TABLE_MACRO, i, &d);
        CHECK_EQ(n2, def_len[i]);
        CHECK(!memcmp(d, def[i], (size_t)def_len[i]));
    }
    const uint8_t *d6;
    CHECK_EQ(conic_table_get(&s->core, CONIC_TABLE_MACRO, 6, &d6), 5 + 11);
    CHECK_EQ(conic_get_u16(d6 + 6 + 2), 0x0005); /* 通る物は読む */
    CHECK(s->core.load_dropped);
    t_resp r;
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r);
    CHECK_EQ(r.data[0] & 64, 64);
    /* 捨てる物が無い起動では立たない */
    conic_sim *s2 = t_sim();
    t_param_set(s2, CONIC_PID_TRACKBALL_CPI, 1200);
    t_request(s2, CONIC_OP_SAVE, NULL, 0, NULL);
    conic_sim_restart(s2);
    CHECK(!s2->core.load_dropped);
    CHECK_EQ(t_param_get(s2, CONIC_PID_TRACKBALL_CPI), 1200);
}

TEST(storage_version_mismatch_starts_from_defaults) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    conic_sim_restart(s);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1200); /* 同じ版は読む */
    uint8_t v[2];
    t_put16(v, CONIC_STORAGE_VERSION + 1);
    put_raw(s, CONIC_STORAGE_KEY_VERSION, v, 2);
    conic_sim_restart(s);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), conic_param_desc_at(conic_param_index(CONIC_PID_TRACKBALL_CPI))->def);
    CHECK(s->core.load_dropped);
    CHECK(!conic_has_unsaved(&s->core));
    /* 次の SAVE で古い物を消し、今の版を書く */
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1400);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    conic_sim_restart(s);
    CHECK(!s->core.load_dropped);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1400);
}

/* ---------------------------------------------------------------- マクロの検査の最悪の量 */

TEST(macro_graph_worst_case_time) {
    conic_sim *s = t_sim();
    uint8_t e[5 + 11 * CONIC_MACRO_MAX_STEPS];
    /* 0..9 は 10..19 を、10..19 は 20..31 を、20 手順ずつ全部 CALL で呼ぶ（呼ぶ段 2 = 上限） */
    clock_t t0 = clock();
    int sets = 0;
    for (int m = 31; m >= 0; m--) {
        memset(e, 0, sizeof(e));
        int steps = m >= 20 ? 0 : CONIC_MACRO_MAX_STEPS;
        e[CONIC_T_MACRO_STEP_COUNT_OFF] = (uint8_t)steps;
        for (int k = 0; k < steps; k++) {
            uint8_t *sp = e + CONIC_T_MACRO_STEPS_OFF + 11 * k;
            sp[0] = CONIC_MACRO_STEP_CALL;
            conic_binding b = {CONIC_BEHAVIOR_NONE, (uint32_t)(m < 10 ? 10 + k % 10 : 20 + k % 12), 0};
            conic_write_binding(sp + 1, &b);
        }
        if (steps == 0) continue;
        CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, (uint16_t)m, e, 5 + 11 * (size_t)steps), CONIC_ST_OK);
        sets++;
    }
    /* 一番重い拒み方: 20..31 のどれかが 0..9 を 20 回呼ぶ（呼ぶ段 3 と輪） */
    memset(e, 0, sizeof(e));
    e[CONIC_T_MACRO_STEP_COUNT_OFF] = CONIC_MACRO_MAX_STEPS;
    for (int k = 0; k < CONIC_MACRO_MAX_STEPS; k++) {
        uint8_t *sp = e + CONIC_T_MACRO_STEPS_OFF + 11 * k;
        sp[0] = CONIC_MACRO_STEP_CALL;
        conic_binding b = {CONIC_BEHAVIOR_NONE, (uint32_t)(k % 10), 0};
        conic_write_binding(sp + 1, &b);
    }
    clock_t t1 = clock();
    int reps = 20;
    for (int i = 0; i < reps; i++)
        CHECK_EQ(conic_table_validate(&s->core, CONIC_TABLE_MACRO, 31, e, sizeof(e)), CONIC_ST_BAD_ARGS);
    clock_t t2 = clock();
    printf("  マクロの検査: 書き込み %d 件で %.2f ms・拒む検査 1 回 %.3f ms（Mac）\n", sets,
           (double)(t1 - t0) * 1000.0 / CLOCKS_PER_SEC, (double)(t2 - t1) * 1000.0 / CLOCKS_PER_SEC / reps);
    CHECK((double)(t2 - t1) / CLOCKS_PER_SEC / reps < 0.05);
}
