/* ポインティング・スティック・エンコーダー・オートマウスレイヤー */
#include "test.h"

int32_t conic_pow_permille(int32_t n, int32_t e); /* 芯の中の関数（固定小数点の累乗） */

static uint32_t rng = 777;
static int rnd(int lo, int hi) {
    rng = rng * 1103515245u + 12345u;
    return lo + (int)((rng >> 8) % (uint32_t)(hi - lo + 1));
}

static conic_pointing_out ball(conic_sim *s, int dx, int dy, uint32_t dt) {
    s->now += dt;
    conic_sim_ball(s, (int16_t)dx, (int16_t)dy);
    return s->last_out[0];
}

/* ZMK v0.3 の input_processor_scaler の計算（track-remainders あり）をそのまま写した物 */
static int16_t zmk_scale(int16_t value, int16_t mul, int16_t div, int16_t *rem) {
    int16_t value_mul = (int16_t)(value * mul);
    value_mul = (int16_t)(value_mul + *rem);
    int16_t scaled = (int16_t)(value_mul / div);
    *rem = (int16_t)(value_mul - scaled * div);
    return scaled;
}

TEST(trackball_default_is_one_to_one) {
    conic_sim *s = t_sim();
    s->core.am[0].active = false;
    for (int i = 0; i < 2000; i++) {
        int dx = rnd(-127, 127), dy = rnd(-127, 127);
        conic_pointing_out o = ball(s, dx, dy, (uint32_t)rnd(1, 30));
        CHECK_EQ(o.mode, CONIC_POINTER_MODE_CURSOR);
        CHECK_EQ(o.dx, dx);
        CHECK_EQ(o.dy, dy);
        CHECK_EQ(o.wheel, 0);
    }
}

TEST(trackball_layer6_scroll_matches_zmk_scaler) {
    conic_sim *s = t_sim();
    conic_sim_layer(s, 6, true);
    int16_t rx = 0, ry = 0;
    for (int i = 0; i < 3000; i++) {
        int dx = rnd(-40, 40), dy = rnd(-40, 40);
        conic_pointing_out o = ball(s, dx, dy, 8);
        int16_t zx = zmk_scale((int16_t)dx, 1, 8, &rx);
        int16_t zy = zmk_scale((int16_t)dy, 1, 8, &ry);
        CHECK_EQ(o.mode, CONIC_POINTER_MODE_SCROLL);
        CHECK_EQ(o.wheel, zy); /* ZMK の xy_to_scroll: REL_Y → WHEEL、REL_X → HWHEEL（同じ向き） */
        CHECK_EQ(o.hwheel, zx);
        CHECK_EQ(o.dx, 0);
    }
    /* レイヤー6ではオートマウスレイヤーに入らない（ZMK でも上書きの処理に入れていない） */
    CHECK(!conic_automouse_active(&s->core, 0));
}

TEST(axis_swap_invert_rotate) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_SWAP_XY, 1);
    conic_pointing_out o = ball(s, 10, 3, 8);
    CHECK_EQ(o.dx, 3);
    CHECK_EQ(o.dy, 10);
    t_param_set(s, CONIC_PID_TRACKBALL_SWAP_XY, 0);
    t_param_set(s, CONIC_PID_TRACKBALL_INVERT_X, 1);
    o = ball(s, 10, 3, 8);
    CHECK_EQ(o.dx, -10);
    CHECK_EQ(o.dy, 3);
    t_param_set(s, CONIC_PID_TRACKBALL_INVERT_X, 0);
    t_param_set(s, CONIC_PID_TRACKBALL_INVERT_Y, 1);
    o = ball(s, 10, 3, 8);
    CHECK_EQ(o.dy, -3);
    t_param_set(s, CONIC_PID_TRACKBALL_INVERT_Y, 0);
    t_param_set(s, CONIC_PID_TRACKBALL_ROTATION_DEG, 90);
    o = ball(s, 100, 0, 8);
    CHECK_EQ(o.dx, 0);
    CHECK_EQ(o.dy, 100);
    t_param_set(s, CONIC_PID_TRACKBALL_ROTATION_DEG, 30);
    /* 30 度: (100,0) → (86.6, 50)。余りを持ち越すので 10 回で 866・500 */
    int sx = 0, sy = 0;
    for (int i = 0; i < 10; i++) {
        o = ball(s, 100, 0, 8);
        sx += o.dx;
        sy += o.dy;
    }
    CHECK(sx >= 865 && sx <= 867);
    CHECK(sy >= 499 && sy <= 501);
}

TEST(scale_and_speed_carry_remainder) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_SCALE_X, 500);
    t_param_set(s, CONIC_PID_TRACKBALL_CURSOR_SPEED, 1500);
    int sx = 0, sy = 0;
    for (int i = 0; i < 100; i++) {
        conic_pointing_out o = ball(s, 1, 1, 8);
        CHECK(o.dx >= 0 && o.dx <= 1);
        sx += o.dx;
        sy += o.dy;
    }
    CHECK(sx >= 74 && sx <= 75); /* 1 × 0.5 × 1.5 × 100 */
    CHECK(sy >= 149 && sy <= 150);
}

TEST(acceleration_curve_speeds_up_fast_motion) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_ENABLED, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_0, 500);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_3, 1000);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_7, 3000);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_1, 625);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_2, 750);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_4, 1500);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_5, 2000);
    t_param_set(s, CONIC_PID_TRACKBALL_ACCEL_6, 2500);
    /* ゆっくり: 1 カウント / 10ms = 100 カウント/秒 → 0.5〜0.625 倍 */
    int slow = 0;
    for (int i = 0; i < 100; i++) slow += ball(s, 1, 0, 10).dx;
    CHECK(slow >= 50 && slow <= 63);
    /* 速い: 100 カウント / 5ms = 20000 カウント/秒 → 3 倍 */
    int fast = 0;
    for (int i = 0; i < 10; i++) fast += ball(s, 100, 0, 5).dx;
    CHECK(fast >= 2990 && fast <= 3000);
    /* 1000 カウント/秒ちょうど → 1 倍 */
    int mid = 0;
    for (int i = 0; i < 10; i++) mid += ball(s, 10, 0, 10).dx;
    CHECK(mid >= 99 && mid <= 100);
}

TEST(axis_lock_scroll_and_inverted_scroll) {
    conic_sim *s = t_sim();
    conic_sim_layer(s, 6, true);
    t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_COUNTS, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_AXIS_LOCK, 1);
    conic_pointing_out o = ball(s, 5, 2, 8);
    CHECK_EQ(o.hwheel, 5);
    CHECK_EQ(o.wheel, 0);
    o = ball(s, 1, -7, 8);
    CHECK_EQ(o.hwheel, 0);
    CHECK_EQ(o.wheel, -7);
    t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_INVERT_V, 1);
    o = ball(s, 0, 4, 8);
    CHECK_EQ(o.wheel, -4);
    t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_INVERT_H, 1);
    o = ball(s, 4, 0, 8);
    CHECK_EQ(o.hwheel, -4);
}

TEST(inertia_scroll_glides_and_stops) {
    conic_sim *s = t_sim();
    conic_sim_layer(s, 6, true);
    t_param_set(s, CONIC_PID_TRACKBALL_INERTIA, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_COUNTS, 1);
    int during = 0;
    for (int i = 0; i < 10; i++) during += ball(s, 0, 20, 10).wheel; /* 2000 カウント/秒 */
    CHECK_EQ(during, 200);
    /* 止めた後も少し続き、だんだん遅くなって止まる */
    int total = 0, first = 0, last = 0;
    for (int k = 0; k < 300; k++) {
        conic_sim_advance(s, 10);
        int w = s->last_tick.dev[0].wheel;
        if (w && !first) first = w;
        if (w) last = w;
        total += w;
    }
    CHECK(total > 50);
    CHECK(first > last);
    CHECK(!s->core.ptr[0].inertia_active);
    CHECK_EQ(conic_next_tick_ms(&s->core), 0);
    /* 滑る長さ 2 は 0 より長い */
    int lengths[2];
    for (int g = 0; g < 2; g++) {
        s = t_sim();
        conic_sim_layer(s, 6, true);
        t_param_set(s, CONIC_PID_TRACKBALL_INERTIA, 1);
        t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_COUNTS, 1);
        t_param_set(s, CONIC_PID_TRACKBALL_INERTIA_GLIDE, g * 2);
        for (int i = 0; i < 10; i++) ball(s, 0, 20, 10);
        lengths[g] = 0;
        for (int k = 0; k < 300; k++) {
            conic_sim_advance(s, 10);
            lengths[g] += s->last_tick.dev[0].wheel;
        }
    }
    CHECK(lengths[1] > lengths[0] * 2);
    /* キーを押すと止まる */
    s = t_sim();
    conic_sim_layer(s, 6, true);
    t_param_set(s, CONIC_PID_TRACKBALL_INERTIA, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_SCROLL_COUNTS, 1);
    for (int i = 0; i < 10; i++) ball(s, 0, 20, 10);
    conic_sim_advance(s, 80);
    CHECK(s->core.ptr[0].inertia_active);
    conic_sim_key(s, 13, true);
    CHECK(!s->core.ptr[0].inertia_active);
}

TEST(smoothing_keeps_total_distance) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_SMOOTHING, 3);
    int sx = 0, first = 0;
    for (int i = 0; i < 20; i++) {
        int dx = ball(s, i == 0 ? 40 : 0, 0, 8).dx;
        if (i == 0) first = dx;
        sx += dx;
    }
    CHECK_EQ(first, 10); /* 1/4 ずつ */
    conic_sim_advance(s, 50);
    sx += s->last_tick.dev[0].dx;
    CHECK_EQ(sx, 40);
}

TEST(aim_and_boost_keys) {
    conic_sim *s = t_sim();
    conic_pointing_set_modifiers(&s->core, true, false);
    int sx = 0;
    for (int i = 0; i < 8; i++) sx += ball(s, 10, 0, 8).dx;
    CHECK_EQ(sx, 20); /* 0.25 倍 */
    conic_pointing_set_modifiers(&s->core, false, true);
    CHECK_EQ(ball(s, 10, 0, 8).dx, 20);
    conic_pointing_set_modifiers(&s->core, false, false);
    CHECK_EQ(ball(s, 10, 0, 8).dx, 10);
}

TEST(ball_key_mode_and_off_and_layer_speed) {
    conic_sim *s = t_sim();
    uint8_t b[6] = {CONIC_TABLE_DEVICE_LAYER, 2, 0, CONIC_LAYER_MODE_KEYS, 0, 0};
    t_request(s, CONIC_OP_TABLE_SET, b, 6, NULL);
    conic_sim_layer(s, 2, true);
    conic_pointing_out o = ball(s, 20, 0, 8); /* 8 カウントで1回 → 2回 */
    CHECK_EQ(o.mode, CONIC_POINTER_MODE_KEYS);
    CHECK_EQ(o.key_count, 4);
    CHECK_EQ(o.keys[0].dir, 2);
    CHECK(o.keys[0].pressed);
    CHECK(!o.keys[1].pressed);
    o = ball(s, 0, -4, 8);
    CHECK_EQ(o.key_count, 0);
    o = ball(s, 0, -4, 8);
    CHECK_EQ(o.key_count, 2);
    CHECK_EQ(o.keys[0].dir, 0);
    /* 切 */
    b[3] = CONIC_LAYER_MODE_OFF;
    t_request(s, CONIC_OP_TABLE_SET, b, 6, NULL);
    o = ball(s, 50, 50, 8);
    CHECK_EQ(o.mode, CONIC_POINTER_MODE_OFF);
    CHECK_EQ(o.dx, 0);
    /* 普段と同じ使い道で、速さだけ 2 倍 */
    b[3] = CONIC_LAYER_MODE_INHERIT;
    t_put16(b + 4, 2000);
    t_request(s, CONIC_OP_TABLE_SET, b, 6, NULL);
    o = ball(s, 7, 0, 8);
    CHECK_EQ(o.mode, CONIC_POINTER_MODE_CURSOR);
    CHECK_EQ(o.dx, 14);
    /* 機器ごと切 */
    t_param_set(s, CONIC_PID_TRACKBALL_ENABLED, 0);
    o = ball(s, 7, 0, 8);
    CHECK_EQ(o.dx, 0);
}

TEST(trackpad_typing_block_and_two_finger_scroll) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKPAD_TYPING_BLOCK_MS, 300);
    conic_sim_key(s, 13, true); /* E（文字） */
    conic_sim_key(s, 13, false);
    s->now += 100;
    conic_sim_pad(s, 10, 0);
    CHECK_EQ(s->last_out[1].dx, 0);
    s->now += 250;
    conic_sim_pad(s, 10, 0);
    CHECK_EQ(s->last_out[1].dx, 10);
    t_param_set(s, CONIC_PID_TRACKPAD_TWO_FINGER_SCROLL, 500);
    conic_pointing_out o;
    int v = 0;
    for (int i = 0; i < 10; i++) {
        conic_pointing_scroll_input(&s->core, CONIC_DEV_TRACKPAD, 3, 0, s->now, &o);
        v += o.wheel;
    }
    CHECK_EQ(v, 15);
}

/* ---------------------------------------------------------------- スティック */

static void norm(conic_sim *s, int x, int y, int32_t *nx, int32_t *ny) { conic_stick_normalize(&s->core, x, y, nx, ny); }

TEST(stick_normalize_matches_old_driver) {
    conic_sim *s = t_sim();
    /* 今の左手のドライバー: v = mv - mid → 遊び 120 を引く → ±1600 で止める。正規化は v'/1600 */
    for (int raw = -2500; raw <= 2500; raw += 7) {
        int32_t nx, ny;
        norm(s, raw, 0, &nx, &ny);
        int v = raw < 0 ? -raw : raw;
        int drv = v < 120 ? 0 : v - 120;
        if (drv > 1600) drv = 1600;
        int expect = drv * 1000 / 1600;
        CHECK_EQ(nx < 0 ? -nx : nx, expect);
        CHECK_EQ(ny, 0);
        if (raw > 120) CHECK(nx > 0); /* 正規化は生の軸のまま（反転は後の「軸」で掛ける） */
    }
}

TEST(stick_ranges_center_deadzones_curve) {
    conic_sim *s = t_sim();
    int32_t nx, ny;
    norm(s, 100, -119, &nx, &ny);
    CHECK_EQ(nx, 0);
    CHECK_EQ(ny, 0);
    norm(s, 3000, -3000, &nx, &ny);
    CHECK_EQ(nx, 1000);
    CHECK_EQ(ny, -1000);
    /* 真ん中のずれ */
    t_param_set(s, CONIC_PID_STICK_CENTER_X_MV, 200);
    norm(s, 200, 0, &nx, &ny);
    CHECK_EQ(nx, 0);
    t_param_set(s, CONIC_PID_STICK_CENTER_X_MV, 0);
    /* 左右で違う範囲: 反転が入なので、生の x がマイナス = 右 */
    t_param_set(s, CONIC_PID_STICK_RANGE_RIGHT_MV, 800);
    t_param_set(s, CONIC_PID_STICK_INNER_DEADZONE, 0);
    norm(s, -400, 0, &nx, &ny);
    CHECK_EQ(nx, -500);
    norm(s, 400, 0, &nx, &ny);
    CHECK_EQ(nx, 250);
    /* 外側の遊び: 範囲の 20% 手前でいっぱい */
    t_param_set(s, CONIC_PID_STICK_OUTER_DEADZONE, 200);
    norm(s, -640, 0, &nx, &ny);
    CHECK_EQ(nx, -1000);
    t_param_set(s, CONIC_PID_STICK_OUTER_DEADZONE, 0);
    /* 曲線: 指数 2 で半分 → 1/4 */
    t_param_set(s, CONIC_PID_STICK_CURVE, 2000);
    norm(s, -400, 0, &nx, &ny);
    CHECK(nx <= -249 && nx >= -251);
    t_param_set(s, CONIC_PID_STICK_CURVE, 500);
    norm(s, -200, 0, &nx, &ny); /* 0.25^0.5 = 0.5 */
    CHECK(nx <= -499 && nx >= -501);
    norm(s, -800, 0, &nx, &ny);
    CHECK_EQ(nx, -1000);
    /* pow の精度 */
    for (int n = 1; n <= 1000; n += 37) {
        int32_t p = conic_pow_permille(n, 1000);
        CHECK_EQ(p, n);
    }
}

TEST(stick_default_scroll_rate_matches_old_driver) {
    conic_sim *s = t_sim();
    /* いっぱいに倒す（遊びを越えて 1720mV 以上）: 50ms ごとに 1600/300 = 5.33 */
    int total = 0;
    for (int i = 0; i < 30; i++) {
        s->now += 50;
        conic_sim_stick(s, 0, -2000);
        total += s->last_out[2].wheel;
        CHECK_EQ(s->last_out[2].mode, CONIC_POINTER_MODE_SCROLL);
    }
    CHECK(total >= 159 && total <= 160); /* 5.33 × 30 */
    /* レイヤー6ではカーソル */
    conic_sim_layer(s, 6, true);
    s->now += 50;
    conic_sim_stick(s, 2000, 0);
    CHECK_EQ(s->last_out[2].mode, CONIC_POINTER_MODE_CURSOR);
    CHECK(s->last_out[2].dx <= -5);
}

static conic_pointing_out stick(conic_sim *s, int x, int y) {
    s->now += 50;
    conic_sim_stick(s, (int16_t)x, (int16_t)y);
    return s->last_out[2];
}

TEST(stick_key_mode_4_and_8_directions_with_hysteresis) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_STICK_MODE, CONIC_POINTER_MODE_KEYS);
    t_param_set(s, CONIC_PID_STICK_INVERT_X, 0);
    t_param_set(s, CONIC_PID_STICK_INVERT_Y, 0);
    t_param_set(s, CONIC_PID_STICK_INNER_DEADZONE, 0);
    conic_pointing_out o = stick(s, 0, -700); /* 上へ 437‰（しきい値 500 の下） */
    CHECK_EQ(o.key_count, 0);
    o = stick(s, 0, -900); /* 562‰ */
    CHECK_EQ(o.key_count, 1);
    CHECK_EQ(o.keys[0].dir, 0);
    CHECK(o.keys[0].pressed);
    o = stick(s, 0, -720); /* 450‰: 戻りの幅（400）の上なので押したまま */
    CHECK_EQ(o.key_count, 0);
    o = stick(s, 0, -600); /* 375‰: 離す */
    CHECK_EQ(o.key_count, 1);
    CHECK(!o.keys[0].pressed);
    /* 右へ。斜め 40 度（右寄り）では、4方向なので右のまま */
    o = stick(s, 1200, 0);
    CHECK_EQ(o.keys[0].dir, 2);
    o = stick(s, 1200, -1000); /* 上へ 40 度ほど: 右の幅 45+8 の中 */
    CHECK_EQ(o.key_count, 0);
    o = stick(s, 300, -1400); /* ほぼ上: 上に変わる */
    CHECK_EQ(o.key_count, 2);
    CHECK(!o.keys[0].pressed);
    CHECK_EQ(o.keys[1].dir, 0);
    stick(s, 0, 0);
    /* 8方向 */
    t_param_set(s, CONIC_PID_STICK_KEY_DIRECTIONS, 8);
    o = stick(s, 1000, 1000); /* 右下 */
    CHECK_EQ(o.keys[0].dir, 3);
    o = stick(s, -1000, 1000); /* 左下 */
    CHECK_EQ(o.keys[1].dir, 5);
    /* 境目（22.5 度）の近くで揺れても、ばたつかない */
    stick(s, 0, 0);
    o = stick(s, 1000, -380); /* 右（約 21 度上） */
    CHECK_EQ(o.keys[0].dir, 2);
    int changes = 0;
    for (int i = 0; i < 20; i++) changes += stick(s, 1000, i % 2 ? -380 : -460).key_count; /* 21〜25 度 */
    CHECK_EQ(changes, 0);
    /* 使い道をスクロールに戻すと離す */
    t_param_set(s, CONIC_PID_STICK_MODE, CONIC_POINTER_MODE_SCROLL);
    o = stick(s, 1000, -380);
    CHECK_EQ(o.key_count, 1);
    CHECK(!o.keys[0].pressed);
}

/* ---------------------------------------------------------------- エンコーダー */

static conic_encoder_out enc(conic_sim *s, int e, int steps, uint32_t dt) {
    s->now += dt;
    return conic_sim_encoder(s, (uint8_t)e, (int8_t)steps);
}

TEST(encoder_detents_invert_debounce_accel) {
    conic_sim *s = t_sim();
    conic_encoder_out o = enc(s, 0, 1, 200);
    CHECK_EQ(o.direction, 1);
    CHECK_EQ(o.count, 1);
    o = enc(s, 1, -1, 200);
    CHECK_EQ(o.direction, -1);
    t_param_set(s, CONIC_PID_ROLLER_DETENTS, 3);
    CHECK_EQ(enc(s, 0, 1, 200).count, 0);
    CHECK_EQ(enc(s, 0, 1, 200).count, 0);
    o = enc(s, 0, 1, 200);
    CHECK_EQ(o.count, 1);
    t_param_set(s, CONIC_PID_ROLLER_DETENTS, 1);
    t_param_set(s, CONIC_PID_ROLLER_INVERT, 1);
    CHECK_EQ(enc(s, 0, 1, 200).direction, -1);
    t_param_set(s, CONIC_PID_ROLLER_INVERT, 0);
    /* ばたつき止め: 20ms 以内の逆向きは捨てる */
    t_param_set(s, CONIC_PID_ROLLER_DEBOUNCE_MS, 20);
    enc(s, 0, 1, 200);
    CHECK_EQ(enc(s, 0, -1, 5).count, 0);
    CHECK_EQ(enc(s, 0, 1, 5).count, 1);
    CHECK_EQ(enc(s, 0, -1, 30).count, 1);
    /* 速く回すと増える（上限 4 倍） */
    t_param_set(s, CONIC_PID_ROLLER_DEBOUNCE_MS, 0);
    t_param_set(s, CONIC_PID_ROLLER_ACCEL, 1);
    int maxc = 0;
    enc(s, 0, 1, 500);
    for (int i = 0; i < 20; i++) {
        o = enc(s, 0, 1, 20);
        if (o.count > maxc) maxc = o.count;
    }
    CHECK_EQ(maxc, 4);
    CHECK_EQ(enc(s, 0, 1, 500).count, 1);
    t_param_set(s, CONIC_PID_ROLLER_ENABLED, 0);
    CHECK_EQ(enc(s, 0, 1, 500).count, 0);
}

/* ---------------------------------------------------------------- オートマウスレイヤー */

TEST(automouse_enters_and_leaves_after_700ms) {
    conic_sim *s = t_sim();
    ball(s, 2, 0, 10);
    CHECK(s->layer_state & (1u << 7));
    ball(s, 2, 0, 400);
    conic_sim_advance(s, 650);
    CHECK(s->layer_state & (1u << 7)); /* 最後に動かしてから 650ms */
    conic_sim_advance(s, 60);
    CHECK(!(s->layer_state & (1u << 7)));
    /* マウスのレイヤーではクリックのキー（位置 20 = MB1）が効く */
    ball(s, 1, 0, 10);
    CHECK_EQ(conic_sim_resolve(s, 20).behavior, CONIC_SIM_BEH_MKP);
    conic_sim_key(s, 20, true); /* クリックの間は戻らない */
    conic_sim_advance(s, 500);
    conic_sim_key(s, 20, false);
    conic_sim_advance(s, 500);
    CHECK(s->layer_state & (1u << 7));
    conic_sim_advance(s, 300);
    CHECK(!(s->layer_state & (1u << 7)));
}

TEST(automouse_prior_idle_threshold_exit_on_key) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_AM_PRIOR_IDLE_MS, 300);
    conic_sim_key(s, 13, true); /* 文字 */
    conic_sim_key(s, 13, false);
    ball(s, 5, 0, 100);
    CHECK(!(s->layer_state & (1u << 7)));
    ball(s, 5, 0, 250);
    CHECK(s->layer_state & (1u << 7));
    /* 文字のキーですぐ戻る（修飾キーでは戻らない） */
    t_param_set(s, CONIC_PID_TRACKBALL_AM_EXIT_ON_KEY, 1);
    conic_sim_key(s, 25, true); /* Shift */
    CHECK(s->layer_state & (1u << 7));
    conic_sim_key(s, 25, false);
    conic_sim_key(s, 8, true); /* 文字 */
    CHECK(!(s->layer_state & (1u << 7)));
    conic_sim_key(s, 8, false);
    /* しきい値: 合わせて 30 を越えるまで入らない */
    s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_AM_THRESHOLD, 30);
    for (int i = 0; i < 5; i++) ball(s, 3, 3, 10);
    CHECK(!(s->layer_state & (1u << 7)));
    ball(s, 3, 3, 10);
    CHECK(s->layer_state & (1u << 7));
    /* 切なら入らない・レイヤーの番号を変える */
    s = t_sim();
    t_param_set(s, CONIC_PID_TRACKBALL_AM_ENABLED, 0);
    ball(s, 9, 9, 10);
    CHECK_EQ(s->layer_state, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_AM_ENABLED, 1);
    t_param_set(s, CONIC_PID_TRACKBALL_AM_LAYER, 5);
    ball(s, 9, 9, 10);
    CHECK_EQ(s->layer_state, 0x21);
    /* 外からレイヤーを切られても、状態が合う */
    conic_sim_layer(s, 5, false);
    CHECK(!conic_automouse_active(&s->core, 0));
}
