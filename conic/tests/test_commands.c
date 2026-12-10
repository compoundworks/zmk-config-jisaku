/* 全部の命令の正常と異常 */
#include "test.h"

TEST(hello_answers_versions) {
    conic_sim *s = t_sim();
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.len, 30);
    /* 機器ごとの番号: 生の "CONICSIM" を FNV-1a 64 で混ぜた物（生の番号は出さない） */
    uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 0; i < 8; i++) {
        h ^= (uint8_t)"CONICSIM"[i];
        h *= 0x100000001B3ull;
    }
    for (int i = 0; i < 8; i++) CHECK_EQ(r.data[22 + i], (uint8_t)(h >> (8 * i)));
    CHECK(memcmp(r.data + 22, "CONICSIM", 8) != 0);
    t_resp r2;
    t_request(s, CONIC_OP_HELLO, NULL, 0, &r2);
    CHECK(!memcmp(r.data + 22, r2.data + 22, 8)); /* 毎回同じ */
    CHECK_EQ(conic_get_u16(r.data), CONIC_PROTOCOL_VERSION);
    CHECK_EQ(conic_get_u32(r.data + 2), CONIC_SCHEMA_HASH);
    uint32_t caps = conic_get_u32(r.data + 9);
    CHECK(caps & CONIC_CAP_KEYMAP);
    CHECK(caps & CONIC_CAP_LAYER_EDIT);
    CHECK(caps & CONIC_CAP_SIMULATOR);
    CHECK(caps & CONIC_CAP_BLUETOOTH);
    CHECK_EQ(conic_get_u16(r.data + 13), CONIC_PARAM_COUNT);
    CHECK_EQ(r.data[15], CONIC_TABLE_COUNT);
    CHECK_EQ(r.data[16], 62);
    CHECK_EQ(r.data[17], 12);
    CHECK_EQ(conic_get_u16(r.data + 18), CONIC_SIM_BEHAVIOR_COUNT);
    CHECK_EQ(conic_get_u16(r.data + 20), 256);
}

TEST(status_reports_fake_keyboard) {
    conic_sim *s = t_sim();
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.len, 16);
    CHECK_EQ(r.data[0] & 1, 0);        /* 保存していない変更なし */
    CHECK(r.data[0] & 2);              /* USB */
    CHECK(r.data[0] & 8);              /* 左手 */
    CHECK(r.data[0] & 16);             /* 練習の相手 */
    CHECK_EQ(r.data[1], 0);
    CHECK_EQ(conic_get_u32(r.data + 2), 1);
    CHECK_EQ(r.data[8], 80);
    CHECK_EQ(r.data[9], 65);
    conic_sim_layer(s, 6, true);
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r);
    CHECK_EQ(r.data[1], 6);
    CHECK_EQ(conic_get_u32(r.data + 2), 0x41);
}

TEST(unknown_op_and_wrong_kind) {
    conic_sim *s = t_sim();
    t_resp r;
    CHECK_EQ(t_request(s, 0xEE, NULL, 0, &r), CONIC_ST_UNKNOWN_OP);
    /* 返事（kind 2）として送られた物には答えない */
    uint8_t frame[64];
    size_t n = conic_packet_build(CONIC_KIND_RESPONSE, 3, CONIC_OP_HELLO, 0, NULL, 0, frame, sizeof(frame));
    conic_sim_rx(s, frame, n);
    CHECK_EQ(s->tx_len, 0);
}

TEST(every_op_rejects_garbage_payload) {
    static const uint8_t ops[] = {
        CONIC_OP_PARAM_DESC, CONIC_OP_PARAM_GET, CONIC_OP_PARAM_GET_RANGE, CONIC_OP_PARAM_SET, CONIC_OP_PARAM_RESET,
        CONIC_OP_SAVE, CONIC_OP_DISCARD, CONIC_OP_FACTORY_RESET, CONIC_OP_KM_BEHAVIORS, CONIC_OP_KM_GET, CONIC_OP_KM_SET,
        CONIC_OP_KM_LAYER_INFO, CONIC_OP_KM_LAYER_SET_NAME, CONIC_OP_KM_LAYER_MOVE, CONIC_OP_KM_LAYER_ADD,
        CONIC_OP_KM_LAYER_REMOVE, CONIC_OP_TABLE_INFO, CONIC_OP_TABLE_GET, CONIC_OP_TABLE_SET, CONIC_OP_TABLE_CLEAR,
        CONIC_OP_TELEMETRY_SET, CONIC_OP_REBOOT, CONIC_OP_BT_SELECT, CONIC_OP_BT_CLEAR, CONIC_OP_BT_INFO,
        CONIC_OP_OUTPUT_SELECT};
    conic_sim *s = t_sim();
    uint8_t junk[251];
    memset(junk, 0xFF, sizeof(junk));
    for (size_t i = 0; i < sizeof(ops); i++) {
        t_resp r;
        int st = t_request(s, ops[i], junk, sizeof(junk), &r);
        CHECK(st > 0);
        if (st <= 0) fprintf(stderr, "    op 0x%02X\n", ops[i]);
    }
    /* その後も普通に動く */
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 8);
}

TEST(param_desc_pages_through_all) {
    conic_sim *s = t_sim();
    uint16_t start = 0, seen = 0, last_id = 0;
    for (int guard = 0; guard < 20 && start < CONIC_PARAM_COUNT; guard++) {
        uint8_t b[2];
        t_resp r;
        t_put16(b, start);
        CHECK_EQ(t_request(s, CONIC_OP_PARAM_DESC, b, 2, &r), CONIC_ST_OK);
        CHECK_EQ(conic_get_u16(r.data), CONIC_PARAM_COUNT);
        uint8_t n = r.data[2];
        CHECK(n > 0);
        CHECK_EQ(r.len, 3u + 16u * n);
        for (int i = 0; i < n; i++) {
            const uint8_t *d = r.data + 3 + 16 * i;
            uint16_t id = conic_get_u16(d);
            CHECK(id > last_id || seen == 0);
            last_id = id;
            int32_t mn = (int32_t)conic_get_u32(d + 4), mx = (int32_t)conic_get_u32(d + 8), def = (int32_t)conic_get_u32(d + 12);
            CHECK(mn <= def && def <= mx);
        }
        seen += n;
        start += n;
    }
    CHECK_EQ(seen, CONIC_PARAM_COUNT);
    uint8_t b[2];
    t_put16(b, CONIC_PARAM_COUNT + 1);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_DESC, b, 2, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(param_get_known_and_unknown) {
    conic_sim *s = t_sim();
    uint8_t b[1 + 2 * 3];
    b[0] = 3;
    t_put16(b + 1, CONIC_PID_TRACKBALL_CPI);
    t_put16(b + 3, 0x7777);
    t_put16(b + 5, CONIC_PID_TRACKBALL_AM_TIMEOUT_MS);
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET, b, sizeof(b), &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 3);
    CHECK_EQ(conic_get_u32(r.data + 1 + 3), 800);
    CHECK_EQ(r.data[1 + 7 + 2], CONIC_ST_NOT_FOUND);
    CHECK_EQ(conic_get_u32(r.data + 1 + 14 + 3), 700);
    uint8_t many[1 + 2 * 40] = {40};
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET, many, sizeof(many), NULL), CONIC_ST_BAD_ARGS);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET, b, 4, NULL), CONIC_ST_BAD_ARGS);
}

TEST(param_get_range_pages) {
    conic_sim *s = t_sim();
    uint16_t first = 0, total = 0;
    for (int guard = 0; guard < 10; guard++) {
        uint8_t b[4];
        t_resp r;
        t_put16(b, first);
        t_put16(b + 2, 0xFFFF);
        CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET_RANGE, b, 4, &r), CONIC_ST_OK);
        uint16_t next = conic_get_u16(r.data);
        total += r.data[2];
        if (next == 0xFFFF) break;
        first = next;
    }
    CHECK_EQ(total, CONIC_PARAM_COUNT);
    /* まとまり1つだけ */
    uint8_t b[4];
    t_resp r;
    t_put16(b, 0x1200);
    t_put16(b + 2, 0x12FF);
    t_request(s, CONIC_OP_PARAM_GET_RANGE, b, 4, &r);
    CHECK_EQ(conic_get_u16(r.data), 0xFFFF);
    CHECK_EQ(r.data[2], 27 + 12);
    t_put16(b, 5);
    t_put16(b + 2, 1);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET_RANGE, b, 4, NULL), CONIC_ST_BAD_ARGS);
}

TEST(param_set_range_step_unknown) {
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1600), CONIC_ST_OK);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1600);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1700), CONIC_ST_OUT_OF_RANGE); /* 200 刻み */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 3400), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 0), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1600);
    CHECK_EQ(t_param_set(s, 0x7777, 1), CONIC_ST_NOT_FOUND);
    CHECK_EQ(t_param_set(s, CONIC_PID_STICK_KEY_DIRECTIONS, 6), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_param_set(s, CONIC_PID_STICK_KEY_DIRECTIONS, 8), CONIC_ST_OK);
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_ROTATION_DEG, -180), CONIC_ST_OK);
    /* 2件のうち1件が範囲の外: 全体の status は最初の失敗・良い方は入る */
    uint8_t b[13];
    t_resp r;
    b[0] = 2;
    t_put16(b + 1, CONIC_PID_TRACKBALL_SCROLL_COUNTS);
    t_put32(b + 3, 4);
    t_put16(b + 7, CONIC_PID_TRACKBALL_SMOOTHING);
    t_put32(b + 9, 9);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_SET, b, sizeof(b), &r), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(r.data[0], 2);
    CHECK_EQ(r.data[1 + 2], CONIC_ST_OK);
    CHECK_EQ(r.data[8 + 2], CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_SCROLL_COUNTS), 4);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_SET, b, 12, NULL), CONIC_ST_BAD_ARGS);
}

TEST(param_reset_some_and_all) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1200);
    t_param_set(s, CONIC_PID_STICK_CURVE, 2000);
    uint8_t b[3] = {1};
    t_resp r;
    t_put16(b + 1, CONIC_PID_TRACKBALL_CPI);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, b, 3, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 1);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 800);
    CHECK_EQ(t_param_get(s, CONIC_PID_STICK_CURVE), 2000);
    uint8_t all[1] = {0};
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, all, 1, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 1);
    CHECK_EQ(t_param_get(s, CONIC_PID_STICK_CURVE), 1000);
    t_put16(b + 1, 0x7777);
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_RESET, b, 3, NULL), CONIC_ST_NOT_FOUND);
}

TEST(km_behaviors_pages_with_names) {
    conic_sim *s = t_sim();
    uint16_t start = 0, seen = 0;
    bool saw_kp = false, saw_macro = false;
    for (int guard = 0; guard < 10 && start < CONIC_SIM_BEHAVIOR_COUNT; guard++) {
        uint8_t b[2];
        t_resp r;
        t_put16(b, start);
        CHECK_EQ(t_request(s, CONIC_OP_KM_BEHAVIORS, b, 2, &r), CONIC_ST_OK);
        CHECK_EQ(conic_get_u16(r.data), CONIC_SIM_BEHAVIOR_COUNT);
        size_t pos = 3;
        for (int i = 0; i < r.data[2]; i++) {
            uint8_t len = r.data[pos + 3];
            if (len == 9 && !memcmp(r.data + pos + 4, "key_press", 9)) {
                saw_kp = true;
                CHECK_EQ(conic_get_u16(r.data + pos), CONIC_SIM_BEH_KP);
            }
            if (len == 11 && !memcmp(r.data + pos + 4, "conic_macro", 11)) saw_macro = true;
            pos += 4u + len;
        }
        CHECK_EQ(pos, r.len);
        seen += r.data[2];
        start += r.data[2];
    }
    CHECK_EQ(seen, CONIC_SIM_BEHAVIOR_COUNT);
    CHECK(saw_kp && saw_macro);
}

TEST(km_get_matches_keymap_and_set_works) {
    conic_sim *s = t_sim();
    uint8_t b[3] = {0, 0, 24};
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, b, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[2], 24);
    conic_binding q = conic_read_binding(r.data + 3);
    CHECK_EQ(q.behavior, CONIC_SIM_BEH_KP);
    CHECK_EQ(q.param1, 0x70014); /* Q */
    conic_binding lt = conic_read_binding(r.data + 3 + 10);
    CHECK_EQ(lt.behavior, CONIC_SIM_BEH_CONIC_LAYER_TAP);
    CHECK_EQ(lt.param1, 1);
    /* 最後まで: 50 から 24 個頼むと 12 個 */
    b[1] = 50;
    t_request(s, CONIC_OP_KM_GET, b, 3, &r);
    CHECK_EQ(r.data[2], 12);
    /* 書く */
    uint8_t w[3 + 10];
    w[0] = 2;
    w[1] = 5;
    w[2] = 1;
    conic_binding nb = {CONIC_SIM_BEH_KP, 0x7001D, 0};
    conic_write_binding(w + 3, &nb);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, sizeof(w), NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.km[2][5].param1, 0x7001D);
    CHECK(s->km_dirty);
    /* 異常 */
    b[0] = 9; /* id 9 のレイヤーは無い */
    b[1] = 0;
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, b, 3, NULL), CONIC_ST_NOT_FOUND);
    b[0] = 0;
    b[2] = 25;
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, b, 3, NULL), CONIC_ST_BAD_ARGS);
    nb.behavior = 200;
    conic_write_binding(w + 3, &nb);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, sizeof(w), NULL), CONIC_ST_OUT_OF_RANGE);
    w[1] = 61;
    w[2] = 2;
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, sizeof(w), NULL), CONIC_ST_BAD_ARGS);
}

TEST(layers_info_name_move_add_remove) {
    conic_sim *s = t_sim();
    uint8_t b[64];
    t_resp r;
    b[0] = 7;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_INFO, b, 1, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 8);
    CHECK_EQ(r.data[1], 12);
    CHECK_EQ(r.data[3], 7);
    CHECK(r.data[4] > 0); /* 「マウス」 */
    CHECK(!memcmp(r.data + 5, "\xe3\x83\x9e\xe3\x82\xa6\xe3\x82\xb9", 9));
    b[0] = 8;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_INFO, b, 1, NULL), CONIC_ST_OUT_OF_RANGE);
    /* 名前 */
    b[0] = 3; /* id 3 */
    b[1] = 4;
    memcpy(b + 2, "test", 4);
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_SET_NAME, b, 6, NULL), CONIC_ST_OK);
    CHECK(!memcmp(s->km.names[3], "test", 5));
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_SET_NAME, b, 5, NULL), CONIC_ST_BAD_ARGS);
    b[1] = 60;
    memset(b + 2, 'a', 60);
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_SET_NAME, b, 62, NULL), CONIC_ST_NO_SPACE);
    /* 足す（4枚まで） */
    for (int i = 0; i < 4; i++) {
        CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_ADD, NULL, 0, &r), CONIC_ST_OK);
        CHECK_EQ(r.data[0], 8 + i);
    }
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_ADD, NULL, 0, NULL), CONIC_ST_NO_SPACE);
    CHECK_EQ(s->km.km[11][0].behavior, CONIC_SIM_BEH_TRANS);
    /* 並びを変える: 1 → 3 */
    conic_binding l1 = s->km.km[1][1];
    b[0] = 1;
    b[1] = 3;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_MOVE, b, 2, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.km[1][1].param1, l1.param1); /* 割り当ては id で持つので動かない */
    CHECK_EQ(s->km.order[3], 1);
    CHECK_EQ(s->km.order[1], 2);
    b[0] = 3;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_INFO, b, 1, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[2], 3);
    CHECK_EQ(r.data[3], 1); /* index 3 = id 1 */
    b[1] = 20;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_MOVE, b, 2, NULL), CONIC_ST_OUT_OF_RANGE);
    /* 消す */
    b[0] = 11;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_REMOVE, b, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 11);
    b[0] = 11;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_REMOVE, b, 1, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(table_info_lists_all_tables) {
    conic_sim *s = t_sim();
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_INFO, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 9);
    CHECK_EQ(r.len, 1 + 7 * 9);
    CHECK_EQ(r.data[1], CONIC_TABLE_COMBO);
    CHECK_EQ(conic_get_u16(r.data + 2), 32);
    /* 2 番目（マクロ）は長さが変わる */
    CHECK_EQ(conic_get_u16(r.data + 8 + 3), CONIC_TABLE_MACRO_ENTRY_MIN);
    CHECK_EQ(conic_get_u16(r.data + 8 + 5), CONIC_TABLE_MACRO_ENTRY_MAX);
    CHECK(CONIC_TABLE_MACRO_ENTRY_MAX + 3 <= CONIC_MAX_PAYLOAD);
}

TEST(table_get_set_clear) {
    conic_sim *s = t_sim();
    uint8_t b[3 + CONIC_TABLE_COMBO_ENTRY_MAX];
    t_resp r;
    b[0] = CONIC_TABLE_COMBO;
    t_put16(b + 1, 0);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, b, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.len, 3 + CONIC_TABLE_COMBO_ENTRY_MAX);
    const uint8_t *e = r.data + 3;
    CHECK_EQ(e[CONIC_T_COMBO_FLAGS_OFF], 1);
    CHECK_EQ(e[CONIC_T_COMBO_KEY_COUNT_OFF], 2);
    CHECK_EQ(e[CONIC_T_COMBO_KEYS_OFF], 20);
    CHECK_EQ(e[CONIC_T_COMBO_KEYS_OFF + 1], 21);
    CHECK_EQ(conic_read_binding(e + CONIC_T_COMBO_BINDING_OFF).param1, 0x70029); /* ESC */
    CHECK_EQ(conic_get_u16(e + CONIC_T_COMBO_TIMEOUT_MS_OFF), 50);
    /* 書いて読み戻す */
    memcpy(b + 3, e, CONIC_TABLE_COMBO_ENTRY_MAX);
    t_put16(b + 1, 10);
    b[3 + CONIC_T_COMBO_KEYS_OFF] = 30;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, b, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3 + CONIC_T_COMBO_KEYS_OFF], 30);
    CHECK(conic_has_unsaved(&s->core));
    /* 空にする */
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, b, 3, NULL), CONIC_ST_OK);
    t_request(s, CONIC_OP_TABLE_GET, b, 3, &r);
    CHECK_EQ(r.data[3 + CONIC_T_COMBO_FLAGS_OFF], 0);
    CHECK_EQ(r.data[3 + CONIC_T_COMBO_KEYS_OFF], 0xFF);
    CHECK_EQ(conic_read_binding(r.data + 3 + CONIC_T_COMBO_BINDING_OFF).behavior, CONIC_BEHAVIOR_NONE);
    t_put16(b + 1, 0xFFFF);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, b, 3, NULL), CONIC_ST_OK);
    t_put16(b + 1, 0);
    t_request(s, CONIC_OP_TABLE_GET, b, 3, &r);
    CHECK_EQ(r.data[3 + CONIC_T_COMBO_FLAGS_OFF], 0);
    /* 異常 */
    b[0] = 99;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, b, 3, NULL), CONIC_ST_NOT_FOUND);
    b[0] = CONIC_TABLE_COMBO;
    t_put16(b + 1, 32);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, b, 3, NULL), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, b, 3, NULL), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, b, 2, NULL), CONIC_ST_BAD_ARGS);
}

TEST(telemetry_set_validates) {
    conic_sim *s = t_sim();
    uint8_t b[6];
    t_resp r;
    t_put32(b, CONIC_TELEM_KEY | CONIC_TELEM_INPUT);
    t_put16(b + 4, 5);
    CHECK_EQ(t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u32(r.data), CONIC_TELEM_KEY | CONIC_TELEM_INPUT);
    CHECK_EQ(conic_get_u16(r.data + 4), 16);
    t_put32(b, 0x100);
    CHECK_EQ(t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL), CONIC_ST_OUT_OF_RANGE);
    CHECK_EQ(t_request(s, CONIC_OP_TELEMETRY_SET, b, 4, NULL), CONIC_ST_BAD_ARGS);
}

TEST(reboot_drops_unsaved_keeps_saved) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1000);
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 2000);
    uint8_t b[2] = {CONIC_REBOOT_TARGET_RIGHT, CONIC_REBOOT_MODE_NORMAL};
    CHECK_EQ(t_request(s, CONIC_OP_REBOOT, b, 2, NULL), CONIC_ST_OK);
    conic_sim_advance(s, 200);
    CHECK_EQ(s->reboots, 1);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_CPI), 1000);
    b[0] = 3;
    CHECK_EQ(t_request(s, CONIC_OP_REBOOT, b, 2, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(bluetooth_and_output) {
    conic_sim *s = t_sim();
    uint8_t b[1] = {2};
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_BT_SELECT, b, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->dev.bt_profile, 2);
    CHECK_EQ(t_request(s, CONIC_OP_BT_INFO, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 2);
    CHECK_EQ(r.data[1], 5);
    CHECK_EQ(r.data[2 + 1], 1); /* 0 番は覚えている */
    b[0] = 5;
    CHECK_EQ(t_request(s, CONIC_OP_BT_SELECT, b, 1, NULL), CONIC_ST_OUT_OF_RANGE);
    b[0] = 0xFF;
    CHECK_EQ(t_request(s, CONIC_OP_BT_CLEAR, b, 1, NULL), CONIC_ST_OK);
    t_request(s, CONIC_OP_BT_INFO, NULL, 0, &r);
    CHECK_EQ(r.data[2 + 1], 0);
    b[0] = CONIC_OUTPUT_BLE;
    CHECK_EQ(t_request(s, CONIC_OP_OUTPUT_SELECT, b, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->dev.output, CONIC_OUTPUT_BLE);
    b[0] = 2;
    CHECK_EQ(t_request(s, CONIC_OP_OUTPUT_SELECT, b, 1, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(missing_hal_functions_say_unsupported) {
    conic_sim *s = t_sim();
    s->hal.km_get = NULL;
    s->hal.bt_info = NULL;
    s->hal.reboot = NULL;
    s->hal.layer_add = NULL;
    uint8_t b[3] = {0, 0, 1};
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, b, 3, NULL), CONIC_ST_UNSUPPORTED);
    CHECK_EQ(t_request(s, CONIC_OP_BT_INFO, NULL, 0, NULL), CONIC_ST_UNSUPPORTED);
    CHECK_EQ(t_request(s, CONIC_OP_REBOOT, b, 2, NULL), CONIC_ST_UNSUPPORTED);
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_ADD, NULL, 0, NULL), CONIC_ST_UNSUPPORTED);
    t_resp r;
    t_request(s, CONIC_OP_HELLO, NULL, 0, &r);
    CHECK_EQ(conic_get_u32(r.data + 9) & (CONIC_CAP_KEYMAP | CONIC_CAP_LAYER_EDIT), 0);
}

/* ---------------------------------------------------------------- レイヤーの id と並び順 */

static int t_table_set(conic_sim *s, uint8_t table, uint16_t index, const uint8_t *data, size_t len) {
    uint8_t b[CONIC_MAX_PAYLOAD];
    b[0] = table;
    t_put16(b + 1, index);
    memcpy(b + 3, data, len);
    return t_request(s, CONIC_OP_TABLE_SET, b, 3 + len, NULL);
}

static uint8_t ball_mode(conic_sim *s) {
    conic_sim_ball(s, 3, 0);
    return s->last_out[0].mode;
}

static int layer_move(conic_sim *s, uint8_t from, uint8_t to) {
    uint8_t b[2] = {from, to};
    return t_request(s, CONIC_OP_KM_LAYER_MOVE, b, 2, NULL);
}

static uint8_t status_top(conic_sim *s) {
    t_resp r;
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r);
    return r.data[1];
}

TEST(layer_reorder_keeps_tables_on_ids_and_changes_winner) {
    conic_sim *s = t_sim();
    /* トラックボール × id 2 = キー入力（id 6 は既定でスクロール） */
    uint8_t dl[CONIC_TABLE_DEVICE_LAYER_ENTRY_MAX] = {CONIC_LAYER_MODE_KEYS, 0, 0};
    CHECK_EQ(t_table_set(s, CONIC_TABLE_DEVICE_LAYER, 2, dl, sizeof(dl)), CONIC_ST_OK);
    /* エンコーダー0 × id 2 と id 6 に別の割り当て */
    uint8_t el[CONIC_TABLE_ENCODER_LAYER_ENTRY_MAX];
    conic_binding e2 = {CONIC_SIM_BEH_KP, 0x70052, 0}, e6 = {CONIC_SIM_BEH_KP, 0x70051, 0};
    conic_write_binding(el, &e2);
    conic_write_binding(el + 10, &e2);
    CHECK_EQ(t_table_set(s, CONIC_TABLE_ENCODER_LAYER, 2, el, sizeof(el)), CONIC_ST_OK);
    conic_write_binding(el, &e6);
    conic_write_binding(el + 10, &e6);
    CHECK_EQ(t_table_set(s, CONIC_TABLE_ENCODER_LAYER, 6, el, sizeof(el)), CONIC_ST_OK);
    /* キー 30 に id 2 と id 6 で別の割り当てを KM_SET で書く（layer = id） */
    int pos = 30;
    conic_binding k2 = {CONIC_SIM_BEH_KP, 0x7001F, 0}, k6 = {CONIC_SIM_BEH_KP, 0x70020, 0};
    uint8_t w[13] = {2, (uint8_t)pos, 1};
    conic_write_binding(w + 3, &k2);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, 13, NULL), CONIC_ST_OK);
    w[0] = 6;
    conic_write_binding(w + 3, &k6);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, 13, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.km[6][pos].param1, k6.param1);

    conic_sim_layer(s, 2, true);
    conic_sim_layer(s, 6, true);
    CHECK_EQ(status_top(s), 6);
    CHECK_EQ(ball_mode(s), CONIC_POINTER_MODE_SCROLL);
    conic_binding out;
    CHECK(conic_encoder_binding(&s->core, 0, s->layer_state | 1u, 1, &out));
    CHECK_EQ(out.param1, e6.param1);
    CHECK_EQ(conic_sim_resolve(s, (uint8_t)pos).param1, k6.param1);

    /* id 2（index 2）を一番上（index 7）へ */
    CHECK_EQ(layer_move(s, 2, 7), CONIC_ST_OK);
    CHECK_EQ(s->core.layer_order[7], 2);
    CHECK_EQ(s->core.layer_order[2], 3);
    CHECK_EQ(status_top(s), 2);
    CHECK_EQ(ball_mode(s), CONIC_POINTER_MODE_KEYS);
    CHECK(conic_encoder_binding(&s->core, 0, s->layer_state | 1u, 1, &out));
    CHECK_EQ(out.param1, e2.param1);
    CHECK_EQ(conic_sim_resolve(s, (uint8_t)pos).param1, k2.param1);
    /* 表の中身は id に付いたまま */
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 2, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_KEYS);
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 6, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_SCROLL);
    /* KM_GET は id で読む */
    uint8_t q[3] = {2, (uint8_t)pos, 1};
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, q, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 2);
    CHECK_EQ(conic_read_binding(r.data + 3).param1, k2.param1);
    /* 既定のレイヤー（id 0）より下に並べたレイヤーは見ない（ZMK と同じ） */
    CHECK_EQ(layer_move(s, 7, 0), CONIC_ST_OK); /* id 2 を一番下へ */
    CHECK_EQ(s->core.layer_order[0], 2);
    CHECK_EQ(status_top(s), 6);
    CHECK_EQ(ball_mode(s), CONIC_POINTER_MODE_SCROLL);
    /* 捨てると並びも戻る */
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(s->core.layer_order[0], 0);
    CHECK_EQ(s->core.layer_order[2], 2);
}

TEST(layer_remove_clears_tables_of_that_id_and_add_reuses_it) {
    conic_sim *s = t_sim();
    /* コンボ: 5 = id 6 だけ・6 = id 6 と id 2 */
    uint8_t cb[CONIC_TABLE_COMBO_ENTRY_MAX];
    memset(cb, 0, sizeof(cb));
    memset(cb + CONIC_T_COMBO_KEYS_OFF, 0xFF, 8);
    conic_binding kb = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(cb + CONIC_T_COMBO_BINDING_OFF, &kb);
    cb[0] = 1;
    cb[1] = 2;
    cb[2] = 10;
    cb[3] = 11;
    t_put32(cb + CONIC_T_COMBO_LAYERS_OFF, 1u << 6);
    CHECK_EQ(t_table_set(s, CONIC_TABLE_COMBO, 5, cb, sizeof(cb)), CONIC_ST_OK);
    t_put32(cb + CONIC_T_COMBO_LAYERS_OFF, (1u << 6) | (1u << 2));
    CHECK_EQ(t_table_set(s, CONIC_TABLE_COMBO, 6, cb, sizeof(cb)), CONIC_ST_OK);
    /* スティックのキー入力 × id 6 */
    uint8_t sk[CONIC_TABLE_STICK_KEYS_ENTRY_MAX];
    memset(sk, 0xFF, sizeof(sk));
    conic_write_binding(sk, &kb);
    CHECK_EQ(t_table_set(s, CONIC_TABLE_STICK_KEYS, 6, sk, sizeof(sk)), CONIC_ST_OK);
    conic_binding out;
    CHECK(conic_stick_key_binding(&s->core, 6, 0, &out));

    /* id 6（index 6）を消す */
    uint8_t b[1] = {6};
    conic_sim_layer(s, 6, true);
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_REMOVE, b, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 7);
    CHECK(!conic_layer_exists(&s->core, 6));
    CHECK(!(s->layer_state & (1u << 6)));
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 6, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_INHERIT);
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 2 * CONIC_LAYER_CAPACITY + 6, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_INHERIT);
    CHECK(!conic_stick_key_binding(&s->core, 6, 0, &out));
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 5, &e);
    CHECK_EQ(conic_get_u32(e + CONIC_T_COMBO_LAYERS_OFF), 0);
    CHECK_EQ(e[0] & CONIC_T_COMBO_FLAGS_ENABLED, 0); /* そのレイヤーだけのコンボは切 */
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 6, &e);
    CHECK_EQ(conic_get_u32(e + CONIC_T_COMBO_LAYERS_OFF), 1u << 2);
    CHECK_EQ(e[0] & CONIC_T_COMBO_FLAGS_ENABLED, 1);
    /* 消した id は読めない */
    uint8_t q[3] = {6, 0, 1};
    CHECK_EQ(t_request(s, CONIC_OP_KM_GET, q, 3, NULL), CONIC_ST_NOT_FOUND);
    /* 足すと id 6 が使い回され、前の設定は付いていない */
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_ADD, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(r.len, 2);
    CHECK_EQ(r.data[0], 7);
    CHECK_EQ(r.data[1], 6);
    conic_sim_layer(s, 6, true);
    CHECK_EQ(ball_mode(s), CONIC_POINTER_MODE_CURSOR);
    /* 既定のレイヤー（id 0）は消せない */
    b[0] = 0;
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_REMOVE, b, 1, NULL), CONIC_ST_BUSY);
    /* 捨てると表も戻る */
    CHECK_EQ(t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL), CONIC_ST_OK);
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 6, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_SCROLL);
}

TEST(layer_remove_turns_off_automouse_pointing_at_it) {
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_LAYER), 7);
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_ENABLED), 1);
    conic_sim_ball(s, 20, 0);
    CHECK(s->layer_state & (1u << 7));
    uint8_t b[1] = {7};
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_REMOVE, b, 1, NULL), CONIC_ST_OK);
    CHECK(!conic_automouse_active(&s->core, 0));
    CHECK_EQ(t_param_get(s, CONIC_PID_TRACKBALL_AM_ENABLED), 0);
    CHECK(conic_has_unsaved(&s->core));
    /* 入にし直しても、無いレイヤーには入らない */
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_AM_ENABLED, 1), CONIC_ST_OK);
    conic_sim_advance(s, 1000);
    conic_sim_ball(s, 20, 0);
    CHECK(!conic_automouse_active(&s->core, 0));
    CHECK(!(s->layer_state & (1u << 7)));
}

/* ---------------------------------------------------------------- 3回目の足し分 */

TEST(hello_device_uid_zero_without_hal) {
    conic_sim *s = t_sim();
    s->hal.device_uid = NULL;
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
    static const uint8_t zero[8];
    CHECK(!memcmp(r.data + 22, zero, 8));
}

TEST(layer_set_name_uses_id) {
    conic_sim *s = t_sim();
    CHECK_EQ(layer_move(s, 1, 5), CONIC_ST_OK); /* id 1 を index 5 へ */
    uint8_t b[8] = {1, 3, 'a', 'b', 'c'};
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_SET_NAME, b, 5, NULL), CONIC_ST_OK);
    CHECK(!memcmp(s->km.names[1], "abc", 4));
    t_resp r;
    uint8_t q[1] = {5};
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_INFO, q, 1, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3], 1);
    CHECK(!memcmp(r.data + 5, "abc", 3));
    b[0] = 9; /* 無い id */
    CHECK_EQ(t_request(s, CONIC_OP_KM_LAYER_SET_NAME, b, 5, NULL), CONIC_ST_NOT_FOUND);
}

TEST(same_seq_resends_previous_answer_without_running_again) {
    conic_sim *s = t_sim();
    t_resp r1, r2;
    CHECK_EQ(t_request_seq(s, 40, CONIC_OP_KM_LAYER_ADD, NULL, 0, &r1), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 9);
    CHECK_EQ(t_request_seq(s, 40, CONIC_OP_KM_LAYER_ADD, NULL, 0, &r2), CONIC_ST_OK);
    CHECK_EQ(t_resp_count, 1);
    CHECK_EQ(s->km.count, 9); /* 2回目は実行しない */
    CHECK_EQ(r2.len, r1.len);
    CHECK(!memcmp(r1.data, r2.data, r1.len));
    /* 失敗の返事も同じ status で送り直す */
    uint8_t rm[1] = {0};
    CHECK_EQ(t_request_seq(s, 41, CONIC_OP_KM_LAYER_REMOVE, rm, 1, NULL), CONIC_ST_BUSY);
    CHECK_EQ(t_request_seq(s, 41, CONIC_OP_KM_LAYER_REMOVE, rm, 1, NULL), CONIC_ST_BUSY);
    /* seq が違えば実行する */
    CHECK_EQ(t_request_seq(s, 42, CONIC_OP_KM_LAYER_ADD, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 10);
    /* 同じ seq でも中身が違えば実行する */
    uint8_t mv[2] = {1, 2};
    CHECK_EQ(t_request_seq(s, 43, CONIC_OP_KM_LAYER_MOVE, mv, 2, NULL), CONIC_ST_OK);
    mv[1] = 3;
    CHECK_EQ(t_request_seq(s, 43, CONIC_OP_KM_LAYER_MOVE, mv, 2, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.order[3], 2);
    /* seq 0 は見ない */
    CHECK_EQ(t_request_seq(s, 0, CONIC_OP_KM_LAYER_ADD, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request_seq(s, 0, CONIC_OP_KM_LAYER_ADD, NULL, 0, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 12);
    /* HELLO で覚えを消す（つなぎ直した後に前と同じ seq が来ても実行する） */
    uint8_t rm2[1] = {11};
    CHECK_EQ(t_request_seq(s, 7, CONIC_OP_KM_LAYER_REMOVE, rm2, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request_seq(s, 1, CONIC_OP_HELLO, NULL, 0, NULL), CONIC_ST_OK);
    CHECK(s->locked);                /* HELLO でロックが閉じる */
    conic_sim_set_locked(s, false);  /* 人がキーボードの上で外した */
    rm2[0] = 10;
    CHECK_EQ(t_request_seq(s, 7, CONIC_OP_KM_LAYER_REMOVE, rm2, 1, NULL), CONIC_ST_OK);
    CHECK_EQ(s->km.count, 10);
    conic_forget_last_request(&s->core);
    CHECK(!s->core.last_req.valid);
}

TEST(saved_values_and_unsaved_list) {
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1600), CONIC_ST_OK);
    CHECK_EQ(t_param_set(s, CONIC_PID_STICK_CURVE, 2000), CONIC_ST_OK);
    uint8_t q[5] = {2};
    t_put16(q + 1, CONIC_PID_TRACKBALL_CPI);
    t_put16(q + 3, 0x7777);
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET_SAVED, q, 5, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], 2);
    CHECK_EQ(conic_get_u32(r.data + 4), 800);
    CHECK_EQ(r.data[10], CONIC_ST_NOT_FOUND);
    CHECK_EQ(conic_param_saved(&s->core, CONIC_PID_TRACKBALL_CPI), 800);
    /* 表の1件 */
    uint8_t kt[2] = {44, 1}; /* 300ms */
    uint8_t b[8] = {CONIC_TABLE_KEY_TIMING, 5, 0, 44, 1};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, 5, NULL), CONIC_ST_OK);
    /* 割り当て */
    uint8_t w[13] = {0, 0, 1};
    conic_binding kb = {CONIC_SIM_BEH_KP, 0x70004, 0};
    conic_write_binding(w + 3, &kb);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, 13, NULL), CONIC_ST_OK);
    uint8_t st[2] = {0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_UNSAVED_LIST, st, 2, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u16(r.data), 4);
    CHECK_EQ(conic_get_u16(r.data + 2), 0xFFFF);
    CHECK_EQ(r.data[4], 4);
    CHECK_EQ(r.data[5], CONIC_UNSAVED_KIND_PARAM);
    CHECK_EQ(conic_get_u16(r.data + 7), CONIC_PID_TRACKBALL_CPI);
    CHECK_EQ(r.data[9], CONIC_UNSAVED_KIND_PARAM);
    CHECK_EQ(conic_get_u16(r.data + 11), CONIC_PID_STICK_CURVE);
    CHECK_EQ(r.data[13], CONIC_UNSAVED_KIND_TABLE);
    CHECK_EQ(r.data[14], CONIC_TABLE_KEY_TIMING);
    CHECK_EQ(conic_get_u16(r.data + 15), 5);
    CHECK_EQ(r.data[17], CONIC_UNSAVED_KIND_KEYMAP);
    t_put16(st, 3);
    CHECK_EQ(t_request(s, CONIC_OP_UNSAVED_LIST, st, 2, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[4], 1);
    CHECK_EQ(r.data[5], CONIC_UNSAVED_KIND_KEYMAP);
    t_put16(st, 5);
    CHECK_EQ(t_request(s, CONIC_OP_UNSAVED_LIST, st, 2, NULL), CONIC_ST_OUT_OF_RANGE);
    /* 表の保存してある値: 保存が無ければ板の既定（0） */
    uint8_t g[3] = {CONIC_TABLE_KEY_TIMING, 5, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_SAVED, g, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.len, 5);
    CHECK_EQ(conic_get_u16(r.data + 3), 0);
    /* 保存した後に書き換えると、保存してある値は保存から読む */
    CHECK_EQ(t_request(s, CONIC_OP_SAVE, NULL, 0, NULL), CONIC_ST_OK);
    q[0] = 1;
    CHECK_EQ(t_request(s, CONIC_OP_PARAM_GET_SAVED, q, 3, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u32(r.data + 4), 1600);
    b[3] = 88;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, 5, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_SAVED, g, 3, &r), CONIC_ST_OK);
    CHECK(!memcmp(r.data + 3, kt, 2));
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET, g, 3, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3], 88);
    /* 同じ値を書いても保存と違う事にはならない */
    t_request(s, CONIC_OP_DISCARD, NULL, 0, NULL);
    CHECK(!conic_has_unsaved(&s->core));
    b[3] = 44;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, 5, NULL), CONIC_ST_OK);
    CHECK(!conic_has_unsaved(&s->core));
    g[0] = 99;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_SAVED, g, 3, NULL), CONIC_ST_NOT_FOUND);
}

TEST(table_get_range_pages_and_shortens_empty_entries) {
    conic_sim *s = t_sim();
    uint8_t q[5] = {CONIC_TABLE_COMBO, 0, 0, 0, 0};
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q, 5, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[0], CONIC_TABLE_COMBO);
    /* 板の既定のコンボ 3 件は 28 バイト、残り 29 件は長さ 0: 4 + 3×31 + 29×3 = 184 */
    CHECK_EQ(conic_get_u16(r.data + 1), 0xFFFF);
    CHECK_EQ(r.data[3], 32);
    CHECK_EQ(r.len, 184);
    CHECK_EQ(conic_get_u16(r.data + 4), 0);
    CHECK_EQ(r.data[6], 28);
    const uint8_t *e;
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 0, &e);
    CHECK(!memcmp(r.data + 7, e, 28));
    CHECK_EQ(conic_get_u16(r.data + 4 + 3 * 31), 3);
    CHECK_EQ(r.data[4 + 3 * 31 + 2], 0);
    /* 件数を決める */
    q[3] = 2;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q, 5, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3], 2);
    CHECK_EQ(conic_get_u16(r.data + 1), 2);
    /* 大きい1件（マクロ 225 バイト）は1回に1件ずつ */
    uint8_t m[CONIC_TABLE_MACRO_ENTRY_MAX];
    memset(m, 0, sizeof(m));
    m[4] = 20;
    for (int i = 0; i < 20; i++) {
        conic_binding kb = {CONIC_SIM_BEH_KP, 0x70004u + (uint32_t)i, 0};
        conic_write_binding(m + 6 + 11 * i, &kb);
    }
    uint8_t b[3 + CONIC_TABLE_MACRO_ENTRY_MAX] = {CONIC_TABLE_MACRO, 10, 0};
    memcpy(b + 3, m, sizeof(m));
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL), CONIC_ST_OK);
    b[1] = 11;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, b, sizeof(b), NULL), CONIC_ST_OK);
    uint8_t q2[5] = {CONIC_TABLE_MACRO, 10, 0, 0, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q2, 5, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3], 1);
    CHECK_EQ(conic_get_u16(r.data + 1), 11);
    CHECK(r.len <= CONIC_MAX_PAYLOAD);
    /* 異常 */
    q2[1] = 33;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q2, 5, NULL), CONIC_ST_OUT_OF_RANGE);
    q2[0] = 99;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q2, 5, NULL), CONIC_ST_NOT_FOUND);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q2, 4, NULL), CONIC_ST_BAD_ARGS);
    /* 終わりの位置から読むと空 */
    q2[0] = CONIC_TABLE_MACRO;
    q2[1] = 32;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_GET_RANGE, q2, 5, &r), CONIC_ST_OK);
    CHECK_EQ(r.data[3], 0);
    CHECK_EQ(conic_get_u16(r.data + 1), 0xFFFF);
}

TEST(table_reset_returns_board_default_and_clear_does_not) {
    conic_sim *s = t_sim();
    const uint8_t *e;
    uint8_t before[CONIC_TABLE_COMBO_ENTRY_MAX];
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 1, &e);
    memcpy(before, e, sizeof(before));
    uint8_t b[3] = {CONIC_TABLE_COMBO, 1, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, b, 3, NULL), CONIC_ST_OK);
    int len = conic_table_get(&s->core, CONIC_TABLE_COMBO, 1, &e);
    CHECK(conic_table_is_empty_entry(CONIC_TABLE_COMBO, e, (size_t)len));
    CHECK(conic_has_unsaved(&s->core));
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OK);
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 1, &e);
    CHECK(!memcmp(e, before, sizeof(before)));
    /* 表を全部 */
    uint8_t all[3] = {CONIC_TABLE_COMBO, 0xFF, 0xFF};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, all, 3, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, all, 3, NULL), CONIC_ST_OK);
    conic_table_get(&s->core, CONIC_TABLE_COMBO, 1, &e);
    CHECK(!memcmp(e, before, sizeof(before)));
    /* 表7 の既定（トラックボール × id 6 = スクロール）も戻る */
    uint8_t d[3] = {CONIC_TABLE_DEVICE_LAYER, 6, 0};
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_CLEAR, d, 3, NULL), CONIC_ST_OK);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, d, 3, NULL), CONIC_ST_OK);
    conic_table_get(&s->core, CONIC_TABLE_DEVICE_LAYER, 6, &e);
    CHECK_EQ(e[0], CONIC_LAYER_MODE_SCROLL);
    b[1] = 40;
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_RESET, b, 3, NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(ev_log_uses_hal_time) {
    conic_sim *s = t_sim();
    uint8_t m[6] = {0};
    t_put32(m, CONIC_TELEM_LOG);
    CHECK_EQ(t_request(s, CONIC_OP_TELEMETRY_SET, m, 6, NULL), CONIC_ST_OK);
    s->now = 12345; /* 芯の中の時刻（c->now）は進めない */
    t_clear_events();
    conic_log(&s->core, CONIC_LOG_LEVEL_INFO, "hi");
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_LOG), 1);
    CHECK_EQ(conic_get_u32(t_events[0].data), 12345);
}

/* ---------------------------------------------------------------- behavior の id は続き番号でない */

TEST(behavior_ids_are_checked_by_existence_not_by_count) {
    conic_sim *s = t_sim();
    /* 練習の相手の id は 0x20 から 5 ずつ: 数（31）より大きい id もある・間の id は無い */
    CHECK(CONIC_SIM_BEH_CONIC_LAYER_TAP > CONIC_SIM_BEHAVIOR_COUNT);
    CHECK(conic_behavior_exists(&s->core, CONIC_SIM_BEH_CONIC_LAYER_TAP));
    CHECK(!conic_behavior_exists(&s->core, CONIC_SIM_BEH_KP + 1));
    CHECK(!conic_behavior_exists(&s->core, 0));
    CHECK(s->core.behavior_ids_valid);
    CHECK_EQ(s->core.behavior_id_count, CONIC_SIM_BEHAVIOR_COUNT);
    uint8_t w[13] = {0, 0, 1};
    conic_binding b = {CONIC_SIM_BEH_CONIC_LAYER_TAP, 1, 0x70004};
    conic_write_binding(w + 3, &b);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, 13, NULL), CONIC_ST_OK);
    b.behavior = CONIC_SIM_BEH_KP + 1; /* 数より小さいが、無い id */
    conic_write_binding(w + 3, &b);
    CHECK_EQ(t_request(s, CONIC_OP_KM_SET, w, 13, NULL), CONIC_ST_OUT_OF_RANGE);
    /* 表の中の binding も同じ */
    uint8_t td[CONIC_TABLE_TAP_DANCE_ENTRY_MAX];
    memset(td, 0, sizeof(td));
    conic_binding t1 = {CONIC_SIM_BEH_CONIC_MOD_TAP, 0x700E1, 0x70004};
    conic_write_binding(td, &t1);
    conic_write_binding(td + 10, &t1);
    conic_write_binding(td + 20, &t1);
    uint8_t req[3 + CONIC_TABLE_TAP_DANCE_ENTRY_MAX] = {CONIC_TABLE_TAP_DANCE, 3, 0};
    memcpy(req + 3, td, sizeof(td));
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, req, sizeof(req), NULL), CONIC_ST_OK);
    t1.behavior = 3;
    conic_write_binding(req + 3, &t1);
    CHECK_EQ(t_request(s, CONIC_OP_TABLE_SET, req, sizeof(req), NULL), CONIC_ST_OUT_OF_RANGE);
}

TEST(behavior_check_without_cache_asks_hal) {
    conic_sim *s = t_sim();
    s->core.behavior_ids_valid = false; /* 写しに入り切らなかった時と同じ道 */
    CHECK(conic_behavior_exists(&s->core, CONIC_SIM_BEH_MKP));
    CHECK(!conic_behavior_exists(&s->core, CONIC_SIM_BEH_MKP + 2));
}
