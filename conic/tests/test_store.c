/* パラメーターの保存・捨てる・出荷時に戻す／表の検査 */
#include "test.h"

static int listener_calls;
static uint16_t listener_id;
static void listener(void *ctx, uint16_t id, int32_t v) {
    (void)ctx;
    (void)v;
    listener_calls++;
    listener_id = id;
}

static int slots_used(conic_sim *s, uint32_t kind) {
    int n = 0;
    for (int i = 0; i < CONIC_SIM_SLOTS; i++) n += s->slots[i].used && CONIC_STORAGE_KEY_KIND(s->slots[i].key) == kind;
    return n;
}

TEST(defaults_match_current_firmware) {
    conic_sim *s = t_sim();
    conic_core *c = &s->core;
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_CPI), 800);
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_AM_ENABLED), 1);
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_AM_LAYER), 7);
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_AM_TIMEOUT_MS), 700);
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_SCROLL_COUNTS), 8);
    CHECK_EQ(conic_param(c, CONIC_PID_TRACKBALL_MODE), CONIC_POINTER_MODE_CURSOR);
    CHECK_EQ(conic_param(c, CONIC_PID_STICK_MODE), CONIC_POINTER_MODE_SCROLL);
    CHECK_EQ(conic_param(c, CONIC_PID_STICK_INVERT_X), 1);
    CHECK_EQ(conic_param(c, CONIC_PID_STICK_RANGE_UP_MV), 1600);
    CHECK_EQ(conic_param(c, CONIC_PID_SYSTEM_SLEEP_TIMEOUT_MIN), 30);
    const uint8_t *e;
    CHECK(conic_table_get(c, CONIC_TABLE_DEVICE_LAYER, 6, &e) > 0);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_SCROLL);
    CHECK(conic_table_get(c, CONIC_TABLE_DEVICE_LAYER, 2 * 12 + 6, &e) > 0);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_CURSOR);
    CHECK(conic_table_get(c, CONIC_TABLE_HOLD_TAP, 0, &e) > 0);
    CHECK_EQ(e[CONIC_T_HOLD_TAP_FLAVOR_OFF], CONIC_HOLD_TAP_FLAVOR_BALANCED);
    CHECK_EQ(conic_get_u16(e + CONIC_T_HOLD_TAP_QUICK_TAP_MS_OFF), 150);
    CHECK_EQ(conic_table_get(c, CONIC_TABLE_MACRO, 0, &e), 5 + 3 * 11);
    CHECK_EQ(conic_table_get(c, CONIC_TABLE_MACRO, 5, &e), 5);
    CHECK(!conic_has_unsaved(c));
}

TEST(save_writes_only_changed_params_one_key_each) {
    conic_sim *s = t_sim();
    CHECK_EQ(slots_used(s, 1), 0);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    t_param_set(s, CONIC_PID_STICK_CURVE, 1500);
    CHECK(conic_has_unsaved(&s->core));
    CHECK_EQ(conic_unsaved_count(&s->core), 2);
    t_resp r;
    uint32_t w0 = s->storage_writes;
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 2);
    CHECK_EQ(s->storage_writes - w0, 3); /* 2件と、初めての SAVE で保存の形の版 */
    CHECK_EQ(slots_used(s, 1), 2);
    CHECK(!conic_has_unsaved(&s->core));
    /* 何も変えずにもう一度保存しても書かない */
    w0 = s->storage_writes;
    t_request(s, CONIC_OP_SAVE, NULL, 0, &r);
    CHECK_EQ(conic_get_u16(r.data), 0);
    CHECK_EQ(s->storage_writes, w0);
}

TEST(discard_restores_saved_values) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    t_request(s, CONIC_OP_SAVE, NULL, 0, NULL);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 2400);
    uint8_t b[3 + CONIC_TABLE_HOLD_TAP_ENTRY_MAX] = {CONIC_TABLE_HOLD_TAP, 0, 0, 2, 0x2C, 0x01, 0, 0, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL), CONIC_ST_OK);
    uint8_t km[13] = {0, 0, 1};
    conic_binding nb = {CONIC_SIM_BEH_NONE, 0, 0};
    conic_write_binding(km + 3, &nb);
    t_request(s, CONIC_OP_KM_SET, km, 13, NULL);
    CHECK_EQ(conic_unsaved_count(&s->core), 3);
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 3);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1200);
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_HOLD_TAP, 0, &e);
    CHECK_EQ(e[0], CONIC_HOLD_TAP_FLAVOR_BALANCED); /* 既定へ（保存は無かった） */
    CHECK_EQ(s->km.km[0][0].behavior, CONIC_SIM_BEH_KP);
    CHECK(!conic_has_unsaved(&s->core));
}

TEST(saved_values_survive_restart_and_export) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_ROTATION_DEG, -30);
    uint8_t b[3 + 3] = {CONIC_TABLE_DEVICE_LAYER, 3, 0, CONIC_LAYER_MODE_KEYS, 0, 0};
    t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL);
    uint8_t name[6] = {2, 4, 'n', 'a', 'v', '!'};
    t_request(s, CONIC_OP_KM_LAYER_SET_NAME, name, 6, NULL);
    t_request(s, CONIC_OP_SAVE, NULL, 0, NULL);
    /* 表は1件ごとに鍵が1つ */
    CHECK_EQ(slots_used(s, 2), 1);
    static uint8_t blob[400000];
    size_t n = conic_sim_storage_export(s, blob, sizeof(blob));
    CHECK(n > 6);
    conic_sim_restart(s);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_ROTATION_DEG), -30);
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 3, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_KEYS);
    CHECK(!memcmp(s->km.names[2], "nav!", 4));
    /* 全く新しい相手に入れても同じ */
    s = t_sim();
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_ROTATION_DEG), 0);
    CHECK(conic_sim_storage_import(s, blob, n));
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_ROTATION_DEG), -30);
    CHECK(!memcmp(s->km.names[2], "nav!", 4));
    CHECK(!conic_sim_storage_import(s, blob, 5));
    blob[0] = 'X';
    CHECK(!conic_sim_storage_import(s, blob, n));
}

TEST(storage_with_bad_values_is_ignored) {
    conic_sim *s = t_sim();
    uint8_t v[4];
    conic_put_u32(v, 99999); /* 範囲の外 */
    s->hal.storage_write(s, CONIC_STORAGE_KEY_PARAM(CONIC_PID_TRACKBALL_CPI), v, 4);
    uint8_t bad_combo[CONIC_TABLE_COMBO_ENTRY_MAX];
    memset(bad_combo, 0, sizeof(bad_combo));
    bad_combo[0] = 1;
    bad_combo[1] = 2;
    bad_combo[2] = 99; /* キーの位置が範囲の外 */
    s->hal.storage_write(s, CONIC_STORAGE_KEY_TABLE(CONIC_TABLE_COMBO, 0), bad_combo, sizeof(bad_combo));
    conic_sim_restart(s);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 0, &e);
    CHECK_EQ(e[2], 20);
}

TEST(factory_reset_scopes) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    uint8_t b[3 + 3] = {CONIC_TABLE_DEVICE_LAYER, 0, 0, CONIC_LAYER_MODE_OFF, 0, 0};
    t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL);
    uint8_t name[3] = {0, 1, 'x'};
    t_request(s, CONIC_OP_KM_LAYER_SET_NAME, name, 3, NULL);
    t_request(s, CONIC_OP_SAVE, NULL, 0, NULL);
    uint8_t scope[4];
    t_put32(scope, CONIC_FACTORY_SCOPE_PARAMS);
    CHECK_EQ(t_request(s, CONIC_OP_FACTORY_RESET, scope, 4, NULL), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
    CHECK_EQ(slots_used(s, 1), 0);
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 0, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_OFF);
    t_put32(scope, CONIC_FACTORY_SCOPE_TABLES | CONIC_FACTORY_SCOPE_KEYMAP | CONIC_FACTORY_SCOPE_BLUETOOTH);
    CHECK_EQ(t_request(s, CONIC_OP_FACTORY_RESET, scope, 4, NULL), CONIC_ST_OK);
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 0, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_INHERIT);
    CHECK_EQ(slots_used(s, 2), 0);
    CHECK_EQ(slots_used(s, 3), 0);
    CHECK(s->km.names[0][0] != 'x');
    CHECK(!s->bt_bonded[0]);
    conic_sim_restart(s);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
    t_put32(scope, 0);
    CHECK_EQ(t_request(s, CONIC_OP_FACTORY_RESET, scope, 4, NULL), CONIC_ST_OUT_OF_RANGE);
    t_put32(scope, 0x10);
    CHECK_EQ(t_request(s, CONIC_OP_FACTORY_RESET, scope, 4, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(listeners_and_hal_hear_changes) {
    conic_sim *s = t_sim();
    listener_calls = 0;
    CHECK(conic_subscribe(&s->core, listener, NULL));
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 400);
    CHECK_EQ(listener_calls, 1);
    CHECK_EQ(listener_id, CONIC_PID_TRACKBALL_CPI);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 400); /* 同じ値なら知らせない */
    CHECK_EQ(listener_calls, 1);
    t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL);
    CHECK_EQ(listener_calls, 2);
    for (int i = 0; i < CONIC_MAX_LISTENERS - 1; i++) CHECK(conic_subscribe(&s->core, listener, NULL));
    CHECK(!conic_subscribe(&s->core, listener, NULL));
}

TEST(storage_failure_reports_status_10) {
    conic_sim *s = t_sim();
    /* 保存の置き場をいっぱいにする */
    uint8_t v[1] = {0};
    for (uint32_t i = 0; i < CONIC_SIM_SLOTS; i++) s->hal.storage_write(s, 0x7F000000u + i, v, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_STORAGE);
    CHECK(conic_has_unsaved(&s->core));
}

/* ---------------------------------------------------------------- 表の検査 */

static int set_entry(conic_sim *s, uint8_t table, uint16_t index, const uint8_t *data, size_t len) {
    uint8_t b[CONIC_MAX_PAYLOAD];
    b[0] = table;
    t_put16(b + 1, index);
    memcpy(b + 3, data, len);
    return t_request(s, CONIC_OP_TABLE_SET, b, 3 + len, NULL);
}

TEST(combo_validation) {
    conic_sim *s = t_sim();
    uint8_t e[CONIC_TABLE_COMBO_ENTRY_MAX];
    memset(e, 0, sizeof(e));
    memset(e + CONIC_T_COMBO_KEYS_OFF, 0xFF, 8);
    conic_binding b = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(e + CONIC_T_COMBO_BINDING_OFF, &b);
    e[0] = 1;
    e[1] = 3;
    e[2] = 1;
    e[3] = 2;
    e[4] = 61;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OK);
    e[4] = 62;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE);
    e[4] = 2;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_BAD_ARGS); /* 同じキー */
    e[1] = 1;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_BAD_ARGS); /* 1キー */
    e[1] = 9;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE);
    e[1] = 2;
    e[0] = 4;
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE); /* 印の外 */
    e[0] = 1;
    b.behavior = CONIC_SIM_BEH_KP + 1; /* 間の、無い id */
    conic_write_binding(e + CONIC_T_COMBO_BINDING_OFF, &b);
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e) - 1), CONIC_ST_BAD_ARGS);
    t_put16(e + CONIC_T_COMBO_TIMEOUT_MS_OFF, 1001);
    b.behavior = CONIC_SIM_BEH_KP;
    conic_write_binding(e + CONIC_T_COMBO_BINDING_OFF, &b);
    CHECK_EQ(set_entry(s, CONIC_TABLE_COMBO, 4, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE);
}

TEST(macro_length_follows_step_count) {
    conic_sim *s = t_sim();
    uint8_t e[CONIC_TABLE_MACRO_ENTRY_MAX];
    memset(e, 0, sizeof(e));
    t_put16(e, 15);
    t_put16(e + 2, 30);
    e[4] = 20;
    for (int i = 0; i < 20; i++) {
        uint8_t *st = e + 5 + 11 * i;
        st[0] = (uint8_t)(i % 4);
        conic_binding b = {i % 4 == 3 ? CONIC_BEHAVIOR_NONE : CONIC_SIM_BEH_KP, i % 4 == 3 ? 100u : 0x70004u + (uint32_t)i, 0};
        conic_write_binding(st + 1, &b);
    }
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, sizeof(e)), CONIC_ST_OK);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, sizeof(e) - 11), CONIC_ST_BAD_ARGS);
    e[4] = 19;
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, sizeof(e) - 11), CONIC_ST_OK);
    e[4] = 21;
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, sizeof(e)), CONIC_ST_OUT_OF_RANGE);
    e[4] = 0;
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, 5), CONIC_ST_OK);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, 4), CONIC_ST_BAD_ARGS);
    e[4] = 1;
    e[5] = 5; /* 手順の種類の外（4 = 別のマクロを呼ぶ） */
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 31, e, 16), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 32, e, 5), CONIC_ST_OUT_OF_RANGE);
}

TEST(other_tables_validate_fields) {
    conic_sim *s = t_sim();
    uint8_t ht[7] = {3, 0x10, 0x00, 0, 0, 0, 0}; /* 長押しになるまで 16ms は短すぎ */
    CHECK_EQ(set_entry(s, CONIC_TABLE_HOLD_TAP, 2, ht, 7), CONIC_ST_OUT_OF_RANGE);
    ht[1] = 0xFA;
    CHECK_EQ(set_entry(s, CONIC_TABLE_HOLD_TAP, 2, ht, 7), CONIC_ST_OK);
    ht[0] = 4;
    CHECK_EQ(set_entry(s, CONIC_TABLE_HOLD_TAP, 2, ht, 7), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(set_entry(s, CONIC_TABLE_HOLD_TAP, 8, ht, 7), CONIC_ST_OUT_OF_RANGE);
    uint8_t kt[2] = {0x2C, 0x01};
    CHECK_EQ(set_entry(s, CONIC_TABLE_KEY_TIMING, 61, kt, 2), CONIC_ST_OK);
    CHECK_EQ(set_entry(s, CONIC_TABLE_KEY_TIMING, 62, kt, 2), CONIC_ST_OUT_OF_RANGE);
    uint8_t dl[3] = {5, 0, 0};
    CHECK_EQ(set_entry(s, CONIC_TABLE_DEVICE_LAYER, 35, dl, 3), CONIC_ST_OUT_OF_RANGE);
    dl[0] = 4;
    CHECK_EQ(set_entry(s, CONIC_TABLE_DEVICE_LAYER, 35, dl, 3), CONIC_ST_OK);
    CHECK_EQ(set_entry(s, CONIC_TABLE_DEVICE_LAYER, 36, dl, 3), CONIC_ST_OUT_OF_RANGE);
    uint8_t mm[CONIC_TABLE_MOD_MORPH_ENTRY_MAX];
    memset(mm, 0xFF, sizeof(mm));
    mm[0] = 1;
    mm[1] = 0; /* 修飾キーが無い */
    CHECK_EQ(set_entry(s, CONIC_TABLE_MOD_MORPH, 0, mm, sizeof(mm)), CONIC_ST_BAD_ARGS);
    mm[1] = 2;
    CHECK_EQ(set_entry(s, CONIC_TABLE_MOD_MORPH, 0, mm, sizeof(mm)), CONIC_ST_OK);
    uint8_t sk[CONIC_TABLE_STICK_KEYS_ENTRY_MAX];
    memset(sk, 0xFF, sizeof(sk));
    CHECK_EQ(set_entry(s, CONIC_TABLE_STICK_KEYS, 11, sk, sizeof(sk)), CONIC_ST_OK);
    CHECK_EQ(set_entry(s, CONIC_TABLE_STICK_KEYS, 12, sk, sizeof(sk)), CONIC_ST_OUT_OF_RANGE);
    uint8_t td[CONIC_TABLE_TAP_DANCE_ENTRY_MAX];
    memset(td, 0xFF, sizeof(td));
    CHECK_EQ(set_entry(s, CONIC_TABLE_TAP_DANCE, 15, td, sizeof(td)), CONIC_ST_OUT_OF_RANGE); /* 間 65535ms */
    td[30] = 0;
    td[31] = 0;
    CHECK_EQ(set_entry(s, CONIC_TABLE_TAP_DANCE, 15, td, sizeof(td)), CONIC_ST_OK);
}

TEST(encoder_and_stick_key_bindings_lookup) {
    conic_sim *s = t_sim();
    conic_binding b;
    CHECK(conic_encoder_binding(&s->core, 0, 0x41, 1, &b)); /* 空のレイヤーは下へたどる */
    CHECK_EQ(b.behavior, CONIC_SIM_BEH_MSC);                /* mouse_scroll */
    CHECK(conic_encoder_binding(&s->core, 1, 1, -1, &b));
    CHECK(!conic_stick_key_binding(&s->core, 0, 0, &b));
    uint8_t sk[CONIC_TABLE_STICK_KEYS_ENTRY_MAX];
    memset(sk, 0xFF, sizeof(sk));
    conic_binding up = {CONIC_SIM_BEH_KP, 0x70052, 0};
    conic_write_binding(sk + 0, &up);
    CHECK_EQ(set_entry(s, CONIC_TABLE_STICK_KEYS, 0, sk, sizeof(sk)), CONIC_ST_OK);
    CHECK(conic_stick_key_binding(&s->core, 0, 0, &b));
    CHECK_EQ(b.param1, 0x70052);
}

/* ---------------------------------------------------------------- マクロから別のマクロを呼ぶ */

static int set_macro_calls(conic_sim *s, uint16_t index, const int *calls, int n) {
    uint8_t e[CONIC_TABLE_MACRO_ENTRY_MAX];
    memset(e, 0, sizeof(e));
    t_put16(e, 15);
    t_put16(e + 2, 30);
    e[4] = (uint8_t)(n + 1);
    conic_binding kb = {CONIC_SIM_BEH_KP, 0x70004, 0};
    e[5] = CONIC_MACRO_STEP_TAP;
    conic_write_binding(e + 6, &kb);
    for (int i = 0; i < n; i++) {
        uint8_t *st = e + 5 + 11 * (i + 1);
        st[0] = CONIC_MACRO_STEP_CALL;
        conic_binding cb = {CONIC_BEHAVIOR_NONE, (uint32_t)calls[i], 0};
        conic_write_binding(st + 1, &cb);
    }
    return set_entry(s, CONIC_TABLE_MACRO, index, e, 5u + 11u * (unsigned)(n + 1));
}

TEST(macro_call_depth_and_loops) {
    conic_sim *s = t_sim();
    int c;
    /* 10 → 11 → 12（2段）は入る */
    c = 12;
    CHECK_EQ(set_macro_calls(s, 11, &c, 1), CONIC_ST_OK);
    c = 11;
    CHECK_EQ(set_macro_calls(s, 10, &c, 1), CONIC_ST_OK);
    /* 12 → 13 にすると 10 から3段になる: 拒む */
    c = 13;
    CHECK_EQ(set_macro_calls(s, 12, &c, 1), CONIC_ST_BAD_ARGS);
    /* 9 → 10 も 3段: 拒む */
    c = 10;
    CHECK_EQ(set_macro_calls(s, 9, &c, 1), CONIC_ST_BAD_ARGS);
    /* 自分を呼ぶ・輪 */
    c = 20;
    CHECK_EQ(set_macro_calls(s, 20, &c, 1), CONIC_ST_BAD_ARGS);
    c = 21;
    CHECK_EQ(set_macro_calls(s, 20, &c, 1), CONIC_ST_OK);
    c = 20;
    CHECK_EQ(set_macro_calls(s, 21, &c, 1), CONIC_ST_BAD_ARGS);
    /* 番号の外 */
    c = 32;
    CHECK_EQ(set_macro_calls(s, 22, &c, 1), CONIC_ST_OUT_OF_RANGE);
    /* 1つのマクロから2つを呼ぶ（どちらも1段）は入る */
    int two[2] = {11, 21};
    CHECK_EQ(set_macro_calls(s, 23, two, 2), CONIC_ST_OK);
    /* 段の数え方は変わった後の形で見る: 11 を空にすると 10 は1段になり、9 → 10 が入る */
    uint8_t empty[5] = {15, 0, 30, 0, 0};
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 11, empty, 5), CONIC_ST_OK);
    c = 10;
    CHECK_EQ(set_macro_calls(s, 9, &c, 1), CONIC_ST_OK);
    /* 種類の外 */
    uint8_t bad[16] = {15, 0, 30, 0, 1, 5};
    memset(bad + 6, 0xFF, 10);
    CHECK_EQ(set_entry(s, CONIC_TABLE_MACRO, 24, bad, 16), CONIC_ST_OUT_OF_RANGE);
    /* 保存して読み直しても入る */
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    conic_sim_restart(s);
    const uint8_t *e;
    CHECK_EQ(conic_table_get(&s->core, CONIC_TABLE_MACRO, 9, &e), 27);
    CHECK_EQ(e[5 + 11], CONIC_MACRO_STEP_CALL);
}
