/*
 * ポインティングの計算（トラックボール・トラックパッド・スティック）・エンコーダー・オートマウスレイヤー。
 * 中の値は Q8（1 カウント = 256）で持ち、出す時に余りを持ち越して整数にする。
 */
#include <string.h>

#include "conic_internal.h"

#define P(dev, item) conic_param(c, CONIC_DEV_PID(dev, item))
#define PE(enc, item) conic_param(c, CONIC_ENC_PID(enc, item))
#define Q8 256

static const int32_t accel_speeds[8] = {0, 250, 500, 1000, 2000, 4000, 8000, 16000}; /* カウント/秒 */

static int64_t iabs64(int64_t v) { return v < 0 ? -v : v; }
static int16_t clamp16(int64_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

void conic_pointing_reset(conic_core *c, uint8_t dev) {
    if (dev >= CONIC_POINTER_DEVICES) return;
    conic_ptr_state *s = &c->ptr[dev];
    uint8_t dir = s->stick_dir;
    memset(s, 0, sizeof(*s));
    /* スティックの押している向きは残す（次の入力で離す） */
    s->stick_dir = dev == CONIC_DEV_STICK ? dir : CONIC_DIR_NONE;
    s->lspeed = 1000;
    s->mode = CONIC_POINTER_MODE_OFF;
}

void conic_pointing_set_modifiers(conic_core *c, bool aim, bool boost) {
    c->mod_aim = aim;
    c->mod_boost = boost;
}

/* 表7: 並び順で一番上の効いているレイヤーから見て、上書きのある物を使う（表の位置はレイヤーの id） */
static uint8_t resolve_mode(const conic_core *c, uint8_t dev, uint32_t ls, int32_t *speed) {
    uint8_t mode = (uint8_t)P(dev, CONIC_PITEM_POINTER_MODE);
    *speed = 1000;
    uint8_t ids[CONIC_LAYER_CAPACITY];
    uint8_t nl = conic_layers_top_down(c, ls, ids);
    for (uint8_t li = 0; li < nl; li++) {
        uint8_t layer = ids[li];
        const uint8_t *e;
        if (conic_table_get(c, CONIC_TABLE_DEVICE_LAYER, (uint16_t)(dev * CONIC_LAYER_CAPACITY + layer), &e) < 0) break;
        uint8_t m = e[CONIC_T_DEVICE_LAYER_MODE_OFF];
        uint16_t sp = conic_get_u16(e + CONIC_T_DEVICE_LAYER_SPEED_OFF);
        if (m == CONIC_LAYER_MODE_INHERIT && sp == 0) continue;
        if (m != CONIC_LAYER_MODE_INHERIT) mode = (uint8_t)(m - 1);
        if (sp) *speed = sp;
        break;
    }
    return mode;
}

/* 軸（入れ替え・反転・回転）と左右上下の倍率 */
static void transform(const conic_core *c, uint8_t dev, int64_t *x, int64_t *y) {
    if (P(dev, CONIC_PITEM_POINTER_SWAP_XY)) {
        int64_t t = *x;
        *x = *y;
        *y = t;
    }
    if (P(dev, CONIC_PITEM_POINTER_INVERT_X)) *x = -*x;
    if (P(dev, CONIC_PITEM_POINTER_INVERT_Y)) *y = -*y;
    int32_t r = P(dev, CONIC_PITEM_POINTER_ROTATION_DEG);
    if (r) {
        int64_t cs = conic_cos_q14(r), sn = conic_sin_q14(r);
        int64_t nx = (*x * cs - *y * sn) / 16384;
        int64_t ny = (*x * sn + *y * cs) / 16384;
        *x = nx;
        *y = ny;
    }
    *x = *x * P(dev, CONIC_PITEM_POINTER_SCALE_X) / 1000;
    *y = *y * P(dev, CONIC_PITEM_POINTER_SCALE_Y) / 1000;
}

/* なめらかさ: 溜めた分の 1/(段+1) ずつ出す（合計は変わらない。残りは tick で出す） */
static void smooth(const conic_core *c, uint8_t dev, conic_ptr_state *s, int64_t *x, int64_t *y) {
    int32_t level = P(dev, CONIC_PITEM_POINTER_SMOOTHING);
    if (!level) return;
    s->smooth_x += *x;
    s->smooth_y += *y;
    *x = s->smooth_x / (level + 1);
    *y = s->smooth_y / (level + 1);
    s->smooth_x -= *x;
    s->smooth_y -= *y;
}

static int32_t accel_multiplier(const conic_core *c, uint8_t dev, uint32_t speed) {
    int32_t m[8];
    for (int i = 0; i < 8; i++) m[i] = P(dev, CONIC_PITEM_POINTER_ACCEL_0 + i);
    if ((int32_t)speed >= accel_speeds[7]) return m[7];
    for (int i = 1; i < 8; i++) {
        if ((int32_t)speed < accel_speeds[i]) {
            int64_t span = accel_speeds[i] - accel_speeds[i - 1];
            int64_t f = (int64_t)speed - accel_speeds[i - 1];
            return (int32_t)(m[i - 1] + (m[i] - m[i - 1]) * f / span);
        }
    }
    return m[7];
}

/* 速さ（カウント/秒）を測り、加速が入なら掛ける */
static uint32_t accel(const conic_core *c, uint8_t dev, int64_t *x, int64_t *y, uint32_t dt) {
    uint64_t mag = conic_isqrt64((uint64_t)(*x * *x) + (uint64_t)(*y * *y));
    uint32_t speed = (uint32_t)(mag * 1000 / ((uint64_t)dt * Q8));
    if (P(dev, CONIC_PITEM_POINTER_ACCEL_ENABLED)) {
        int32_t mul = accel_multiplier(c, dev, speed);
        *x = *x * mul / 1000;
        *y = *y * mul / 1000;
    }
    return speed;
}

static void push_key(conic_pointing_out *out, uint8_t dir, bool pressed) {
    if (out->key_count >= CONIC_OUT_MAX_KEYS) return;
    out->keys[out->key_count].dir = dir;
    out->keys[out->key_count].pressed = pressed;
    out->key_count++;
}

static void emit_scroll(const conic_core *c, uint8_t dev, conic_ptr_state *s, int64_t x, int64_t y,
                        conic_pointing_out *out) {
    int64_t n = (int64_t)P(dev, CONIC_PITEM_POINTER_SCROLL_COUNTS) * Q8;
    s->scr_x += x;
    s->scr_y += y;
    int64_t tx = s->scr_x / n, ty = s->scr_y / n;
    s->scr_x -= tx * n;
    s->scr_y -= ty * n;
    if (P(dev, CONIC_PITEM_POINTER_SCROLL_INVERT_V)) ty = -ty;
    if (P(dev, CONIC_PITEM_POINTER_SCROLL_INVERT_H)) tx = -tx;
    out->wheel = clamp16(out->wheel + ty);
    out->hwheel = clamp16(out->hwheel + tx);
}

/* 使い道に応じて出す。x,y は Q8 */
static void process_vec(conic_core *c, uint8_t dev, conic_ptr_state *s, int64_t x, int64_t y, uint8_t mode,
                        int32_t lspeed, uint32_t dt, conic_pointing_out *out) {
    int64_t factor = lspeed;
    if (c->mod_aim) factor = factor * P(dev, CONIC_PITEM_POINTER_AIM_SPEED) / 1000;
    if (c->mod_boost) factor = factor * P(dev, CONIC_PITEM_POINTER_BOOST_SPEED) / 1000;
    out->mode = mode;
    s->mode = mode;
    s->lspeed = lspeed;
    switch (mode) {
    case CONIC_POINTER_MODE_CURSOR: {
        factor = factor * P(dev, CONIC_PITEM_POINTER_CURSOR_SPEED) / 1000;
        s->cur_x += x * factor / 1000;
        s->cur_y += y * factor / 1000;
        int64_t ox = s->cur_x / Q8, oy = s->cur_y / Q8;
        s->cur_x -= ox * Q8;
        s->cur_y -= oy * Q8;
        out->dx = clamp16(out->dx + ox);
        out->dy = clamp16(out->dy + oy);
        break;
    }
    case CONIC_POINTER_MODE_SCROLL: {
        x = x * factor / 1000;
        y = y * factor / 1000;
        if (P(dev, CONIC_PITEM_POINTER_AXIS_LOCK)) {
            if (iabs64(x) >= iabs64(y)) y = 0;
            else x = 0;
        }
        /* 慣性のための速さ（Q8 カウント/秒） */
        if (dt) {
            s->vel_x = (s->vel_x + x * 1000 / dt) / 2;
            s->vel_y = (s->vel_y + y * 1000 / dt) / 2;
        }
        emit_scroll(c, dev, s, x, y, out);
        break;
    }
    case CONIC_POINTER_MODE_KEYS: {
        int64_t t = (int64_t)P(dev, CONIC_PITEM_POINTER_SCROLL_COUNTS) * Q8;
        s->key_x += x * factor / 1000;
        s->key_y += y * factor / 1000;
        while (iabs64(s->key_x) >= t && out->key_count + 2 <= CONIC_OUT_MAX_KEYS) {
            uint8_t d = s->key_x > 0 ? 2 : 6;
            push_key(out, d, true);
            push_key(out, d, false);
            s->key_x += s->key_x > 0 ? -t : t;
        }
        while (iabs64(s->key_y) >= t && out->key_count + 2 <= CONIC_OUT_MAX_KEYS) {
            uint8_t d = s->key_y > 0 ? 4 : 0;
            push_key(out, d, true);
            push_key(out, d, false);
            s->key_y += s->key_y > 0 ? -t : t;
        }
        /* 出し切れない分は捨てる（キーが溜まり続けないように） */
        if (iabs64(s->key_x) >= t) s->key_x = 0;
        if (iabs64(s->key_y) >= t) s->key_y = 0;
        break;
    }
    default:
        break;
    }
}

static uint32_t step_dt(conic_ptr_state *s, uint32_t t, uint32_t first) {
    uint32_t dt = s->has_last ? t - s->last_t : first;
    if (dt < 1) dt = 1;
    if (dt > 100) dt = 100;
    return dt;
}

void conic_pointing_input(conic_core *c, uint8_t dev, int16_t dx, int16_t dy, uint32_t t, uint32_t ls,
                          conic_pointing_out *out) {
    memset(out, 0, sizeof(*out));
    out->mode = CONIC_POINTER_MODE_OFF;
    c->now = t;
    if (dev >= CONIC_POINTER_DEVICES) return;
    conic_ptr_state *s = &c->ptr[dev];
    bool blocked = false;
    if (dev == CONIC_DEV_TRACKPAD) {
        int32_t block = conic_param(c, CONIC_PID_TRACKPAD_TYPING_BLOCK_MS);
        if (block && c->has_key && t - c->last_key_t < (uint32_t)block) blocked = true;
    }
    if (!P(dev, CONIC_PITEM_POINTER_ENABLED) || blocked) {
        conic_telem_input(c, dev, dx, dy, out, 0, t);
        return;
    }
    uint32_t dt = step_dt(s, t, 8);
    if (!s->has_last || t - s->last_t > 100) s->vel_x = s->vel_y = 0;
    s->inertia_active = false;
    int64_t x = (int64_t)dx * Q8, y = (int64_t)dy * Q8;
    transform(c, dev, &x, &y);
    smooth(c, dev, s, &x, &y);
    uint32_t speed = accel(c, dev, &x, &y, dt);
    s->speed = speed;
    int32_t lspeed;
    uint8_t mode = resolve_mode(c, dev, ls, &lspeed);
    process_vec(c, dev, s, x, y, mode, lspeed, dt, out);
    s->last_t = t;
    s->has_last = true;
    if (mode == CONIC_POINTER_MODE_CURSOR && dev < 2) {
        uint32_t mag = (uint32_t)((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy));
        conic_automouse_motion(c, dev, mag, t);
    }
    conic_telem_input(c, dev, dx, dy, out, speed, t);
}

void conic_pointing_scroll_input(conic_core *c, uint8_t dev, int16_t wheel, int16_t hwheel, uint32_t t,
                                 conic_pointing_out *out) {
    memset(out, 0, sizeof(*out));
    out->mode = CONIC_POINTER_MODE_SCROLL;
    if (dev >= CONIC_POINTER_DEVICES || !P(dev, CONIC_PITEM_POINTER_ENABLED)) return;
    conic_ptr_state *s = &c->ptr[dev];
    int64_t f = dev == CONIC_DEV_TRACKPAD ? conic_param(c, CONIC_PID_TRACKPAD_TWO_FINGER_SCROLL) : 1000;
    s->two_v += (int64_t)wheel * Q8 * f / 1000;
    s->two_h += (int64_t)hwheel * Q8 * f / 1000;
    int64_t v = s->two_v / Q8, h = s->two_h / Q8;
    s->two_v -= v * Q8;
    s->two_h -= h * Q8;
    if (P(dev, CONIC_PITEM_POINTER_SCROLL_INVERT_V)) v = -v;
    if (P(dev, CONIC_PITEM_POINTER_SCROLL_INVERT_H)) h = -h;
    out->wheel = clamp16(v);
    out->hwheel = clamp16(h);
    conic_telem_input(c, dev, 0, 0, out, 0, t);
}

/* ---------------------------------------------------------------- スティック */

static int32_t norm_axis(int32_t v, int32_t range_neg, int32_t range_pos, int32_t inner, int32_t outer, int32_t curve) {
    int32_t range = v < 0 ? range_neg : range_pos;
    int32_t mag = v < 0 ? -v : v;
    int32_t d = range * inner / 1000;
    int32_t span = range - range * outer / 1000;
    if (span < 1) span = 1;
    if (mag <= d) return 0;
    int32_t n = (int32_t)((int64_t)(mag - d) * 1000 / span);
    if (n > 1000) n = 1000;
    n = conic_pow_permille(n, curve);
    return v < 0 ? -n : n;
}

/* ---------------------------------------------------------------- スティックの真ん中の取り直し */

#define STICK_RECENTER_SPREAD_PERMILLE 50 /* 取り直す間のゆれ（最大 - 最小）が範囲のこの ‰ を越えたら、触っていたと見る */

void conic_stick_center(const conic_core *c, int32_t *cx, int32_t *cy) {
    if (c->stick_rc.have_center && conic_param(c, CONIC_PID_STICK_RECENTER_ON_BOOT)) {
        *cx = c->stick_rc.cx;
        *cy = c->stick_rc.cy;
        return;
    }
    *cx = conic_param(c, CONIC_PID_STICK_CENTER_X_MV);
    *cy = conic_param(c, CONIC_PID_STICK_CENTER_Y_MV);
}

void conic_stick_recenter_arm(conic_core *c, uint32_t t) {
    /* 前に取り直した真ん中（have_center・cx・cy）は、新しく取り直せるまで使い続ける */
    c->stick_rc.sum_x = c->stick_rc.sum_y = 0;
    c->stick_rc.n = 0;
    c->stick_rc.armed = true;
    c->stick_rc.window_open = true;
    c->stick_rc.t0 = t;
}

static int32_t imin32(int32_t a, int32_t b) { return a < b ? a : b; }

static void stick_recenter_finish(conic_core *c) {
    c->stick_rc.armed = c->stick_rc.window_open = false;
    if (c->stick_rc.n < CONIC_STICK_RECENTER_MIN_SAMPLES) return; /* 遊びの中で値が届かなかった: 保存してある真ん中で足りる */
    int32_t ax = c->stick_rc.sum_x / c->stick_rc.n, ay = c->stick_rc.sum_y / c->stick_rc.n;
    int32_t rx = imin32(conic_param(c, CONIC_PID_STICK_RANGE_LEFT_MV), conic_param(c, CONIC_PID_STICK_RANGE_RIGHT_MV));
    int32_t ry = imin32(conic_param(c, CONIC_PID_STICK_RANGE_UP_MV), conic_param(c, CONIC_PID_STICK_RANGE_DOWN_MV));
    int32_t sx = conic_param(c, CONIC_PID_STICK_CENTER_X_MV), sy = conic_param(c, CONIC_PID_STICK_CENTER_Y_MV);
    /* 触っていた（ゆれが大きい）・倒したまま電源を入れた（保存してある真ん中から大きく外れている）: 取り直さない */
    if ((int64_t)(c->stick_rc.max_x - c->stick_rc.min_x) * 1000 > (int64_t)rx * STICK_RECENTER_SPREAD_PERMILLE) return;
    if ((int64_t)(c->stick_rc.max_y - c->stick_rc.min_y) * 1000 > (int64_t)ry * STICK_RECENTER_SPREAD_PERMILLE) return;
    if (iabs64(ax - sx) * 1000 > (int64_t)rx * CONIC_STICK_RECENTER_MAX_PERMILLE) return;
    if (iabs64(ay - sy) * 1000 > (int64_t)ry * CONIC_STICK_RECENTER_MAX_PERMILLE) return;
    c->stick_rc.have_center = true;
    c->stick_rc.cx = (int16_t)ax;
    c->stick_rc.cy = (int16_t)ay;
}

static void stick_recenter_feed(conic_core *c, int16_t x, int16_t y, uint32_t t) {
    if (!c->stick_rc.armed || !conic_param(c, CONIC_PID_STICK_RECENTER_ON_BOOT)) return;
    if (!c->stick_rc.window_open) { /* 起動の後: 最初の値から始める */
        c->stick_rc.window_open = true;
        c->stick_rc.t0 = t;
    }
    if (t - c->stick_rc.t0 >= CONIC_STICK_RECENTER_WINDOW_MS) {
        stick_recenter_finish(c);
        return;
    }
    if (c->stick_rc.n == 0) {
        c->stick_rc.min_x = c->stick_rc.max_x = x;
        c->stick_rc.min_y = c->stick_rc.max_y = y;
    }
    if (x < c->stick_rc.min_x) c->stick_rc.min_x = x;
    if (x > c->stick_rc.max_x) c->stick_rc.max_x = x;
    if (y < c->stick_rc.min_y) c->stick_rc.min_y = y;
    if (y > c->stick_rc.max_y) c->stick_rc.max_y = y;
    if (c->stick_rc.n < 255) {
        c->stick_rc.sum_x += x;
        c->stick_rc.sum_y += y;
        c->stick_rc.n++;
    }
}

void conic_stick_normalize(const conic_core *c, int32_t rx, int32_t ry, int32_t *nx, int32_t *ny) {
    const uint8_t d = CONIC_DEV_STICK;
    int32_t cx, cy;
    conic_stick_center(c, &cx, &cy);
    int32_t x = rx - cx;
    int32_t y = ry - cy;
    int32_t inner = conic_param(c, CONIC_PID_STICK_INNER_DEADZONE);
    int32_t outer = conic_param(c, CONIC_PID_STICK_OUTER_DEADZONE);
    int32_t curve = conic_param(c, CONIC_PID_STICK_CURVE);
    int32_t left = conic_param(c, CONIC_PID_STICK_RANGE_LEFT_MV), right = conic_param(c, CONIC_PID_STICK_RANGE_RIGHT_MV);
    int32_t up = conic_param(c, CONIC_PID_STICK_RANGE_UP_MV), down = conic_param(c, CONIC_PID_STICK_RANGE_DOWN_MV);
    /* 範囲の左右上下は「カーソルがそちらへ動く側」。反転が入なら生の値のマイナスが右（下） */
    bool inv_x = P(d, CONIC_PITEM_POINTER_INVERT_X) != 0, inv_y = P(d, CONIC_PITEM_POINTER_INVERT_Y) != 0;
    *nx = norm_axis(x, inv_x ? right : left, inv_x ? left : right, inner, outer, curve);
    *ny = norm_axis(y, inv_y ? down : up, inv_y ? up : down, inner, outer, curve);
}

static uint8_t stick_dir_of(int64_t x, int64_t y, int32_t ndirs, uint8_t cur) {
    int32_t th = conic_atan2_deg((int32_t)-y, (int32_t)x); /* 右 0・上 90 */
    int32_t a = ((90 - th) % 360 + 360) % 360;              /* 上 0・右 90（時計回り） */
    if (cur != CONIC_DIR_NONE && !(ndirs == 4 && (cur & 1))) {
        int32_t center = cur * 45;
        int32_t diff = a - center;
        diff = ((diff % 360) + 540) % 360 - 180;
        if (diff < 0) diff = -diff;
        int32_t half = ndirs == 8 ? 22 : 45;
        if (diff <= half + 8) return cur; /* 戻りの幅 8 度 */
    }
    if (ndirs == 8) return (uint8_t)(((a * 2 + 45) / 90) % 8);
    return (uint8_t)((((a + 45) / 90) % 4) * 2);
}

static void stick_release(conic_ptr_state *s, conic_pointing_out *out) {
    if (s->stick_dir != CONIC_DIR_NONE) {
        push_key(out, s->stick_dir, false);
        s->stick_dir = CONIC_DIR_NONE;
    }
}

void conic_stick_input(conic_core *c, int16_t rx, int16_t ry, uint32_t t, uint32_t ls, conic_pointing_out *out) {
    const uint8_t dev = CONIC_DEV_STICK;
    memset(out, 0, sizeof(*out));
    out->mode = CONIC_POINTER_MODE_OFF;
    c->now = t;
    conic_ptr_state *s = &c->ptr[dev];
    int32_t nx, ny;
    stick_recenter_feed(c, rx, ry, t);
    conic_stick_normalize(c, rx, ry, &nx, &ny);
    c->stick_norm_x = (int16_t)nx;
    c->stick_norm_y = (int16_t)ny;
    conic_telem_stick(c, rx, ry, (int16_t)nx, (int16_t)ny, t);
    if (!P(dev, CONIC_PITEM_POINTER_ENABLED)) {
        stick_release(s, out);
        conic_telem_input(c, dev, rx, ry, out, 0, t);
        return;
    }
    uint32_t dt = step_dt(s, t, 50);
    int64_t x = nx, y = ny;
    transform(c, dev, &x, &y);
    int32_t lspeed;
    uint8_t mode = resolve_mode(c, dev, ls, &lspeed);
    uint32_t speed = 0;
    if (mode == CONIC_POINTER_MODE_KEYS) {
        out->mode = mode;
        s->mode = mode;
        int64_t m = iabs64(x) > iabs64(y) ? iabs64(x) : iabs64(y);
        int32_t thr = conic_param(c, CONIC_PID_STICK_KEY_THRESHOLD);
        int32_t rel = thr - 100 < 50 ? 50 : thr - 100; /* 戻りの幅 100‰ */
        int32_t ndirs = conic_param(c, CONIC_PID_STICK_KEY_DIRECTIONS);
        if (s->stick_dir == CONIC_DIR_NONE) {
            if (m >= thr) {
                s->stick_dir = stick_dir_of(x, y, ndirs, CONIC_DIR_NONE);
                push_key(out, s->stick_dir, true);
            }
        } else if (m < rel) {
            stick_release(s, out);
        } else {
            uint8_t d = stick_dir_of(x, y, ndirs, s->stick_dir);
            if (d != s->stick_dir) {
                stick_release(s, out);
                s->stick_dir = d;
                push_key(out, d, true);
            }
        }
    } else {
        stick_release(s, out);
        /* 倒し具合 → カウント。いっぱいに倒すと 50ms ごとに 1600/300 カウント（今の左手のドライバーと同じ） */
        x = x * (int64_t)dt * 4096 / 150000;
        y = y * (int64_t)dt * 4096 / 150000;
        smooth(c, dev, s, &x, &y);
        speed = accel(c, dev, &x, &y, dt);
        process_vec(c, dev, s, x, y, mode, lspeed, dt, out);
    }
    s->speed = speed;
    s->last_t = t;
    s->has_last = true;
    conic_telem_input(c, dev, rx, ry, out, speed, t);
}

/* ---------------------------------------------------------------- エンコーダー */

conic_encoder_out conic_encoder_input(conic_core *c, uint8_t e, int8_t steps, uint32_t t) {
    conic_encoder_out out = {0, 0};
    c->now = t;
    if (e >= CONIC_ENCODERS || steps == 0) return out;
    if (!PE(e, CONIC_PITEM_ENCODER_ENABLED)) {
        conic_telem_encoder(c, e, steps, 0, 0, t);
        return out;
    }
    conic_encoder_state *st = &c->enc[e];
    int32_t v = PE(e, CONIC_PITEM_ENCODER_INVERT) ? -steps : steps;
    int8_t dir = v > 0 ? 1 : -1;
    int32_t deb = PE(e, CONIC_PITEM_ENCODER_DEBOUNCE_MS);
    if (deb && st->has_last && dir != st->last_dir && t - st->last_t < (uint32_t)deb) {
        /* 逆向きのばたつき: 捨てる */
        conic_telem_encoder(c, e, steps, 0, 0, t);
        return out;
    }
    if (st->has_last && dir != st->last_dir) st->acc = 0;
    if (st->has_last && dir == st->last_dir && t - st->last_t < 80) {
        if (st->streak < 255) st->streak++;
    } else {
        st->streak = 0;
    }
    st->acc += v;
    int32_t det = PE(e, CONIC_PITEM_ENCODER_DETENTS);
    int32_t cnt = st->acc / det;
    st->acc -= cnt * det;
    if (cnt) {
        int32_t mult = 1;
        if (PE(e, CONIC_PITEM_ENCODER_ACCEL)) {
            mult = 1 + st->streak / 2;
            int32_t mx = PE(e, CONIC_PITEM_ENCODER_ACCEL_MAX);
            if (mult > mx) mult = mx;
        }
        int32_t n = (cnt < 0 ? -cnt : cnt) * mult;
        out.direction = cnt > 0 ? 1 : -1;
        out.count = (uint8_t)(n > 255 ? 255 : n);
    }
    st->last_dir = dir;
    st->last_t = t;
    st->has_last = true;
    conic_telem_encoder(c, e, steps, out.direction, out.count, t);
    return out;
}

/* ---------------------------------------------------------------- オートマウスレイヤー */

static void am_set(conic_core *c, uint8_t dev, bool on) {
    conic_automouse_state *a = &c->am[dev];
    if (a->active == on) return;
    a->active = on;
    if (on) {
        a->layer = (uint8_t)P(dev, CONIC_PITEM_AUTOMOUSE_AM_LAYER);
        if (!conic_layer_exists(c, a->layer)) { /* 指しているレイヤーが無い: 入らない */
            a->active = false;
            return;
        }
        if (c->hal && c->hal->layer_activate) c->hal->layer_activate(c->hal->ctx, a->layer);
    } else {
        if (c->hal && c->hal->layer_deactivate) c->hal->layer_deactivate(c->hal->ctx, a->layer);
    }
}

bool conic_automouse_active(const conic_core *c, uint8_t dev) { return dev < 2 && c->am[dev].active; }

void conic_automouse_motion(conic_core *c, uint8_t dev, uint32_t mag, uint32_t t) {
    if (dev >= 2 || !P(dev, CONIC_PITEM_AUTOMOUSE_AM_ENABLED)) return;
    conic_automouse_state *a = &c->am[dev];
    if (a->active) {
        a->last_motion_t = t;
        return;
    }
    int32_t idle = P(dev, CONIC_PITEM_AUTOMOUSE_AM_PRIOR_IDLE_MS);
    if (idle && c->has_key && t - c->last_key_t < (uint32_t)idle) return;
    if (t - a->acc_t > 200) a->acc = 0; /* 200ms 動かなければ溜まりを捨てる */
    a->acc += mag;
    a->acc_t = t;
    if (a->acc > (uint32_t)P(dev, CONIC_PITEM_AUTOMOUSE_AM_THRESHOLD)) {
        a->acc = 0;
        a->last_motion_t = t;
        am_set(c, dev, true);
    }
}

void conic_automouse_key(conic_core *c, uint8_t key_class, bool pressed, uint32_t t) {
    if (key_class == CONIC_KEY_CLASS_MOUSE) {
        if (pressed) c->mouse_held++;
        else if (c->mouse_held) c->mouse_held--;
    }
    for (uint8_t dev = 0; dev < 2; dev++) {
        conic_automouse_state *a = &c->am[dev];
        if (!a->active) continue;
        if (key_class == CONIC_KEY_CLASS_MOUSE) a->last_motion_t = t; /* クリックの間と離した時から数え直す */
        else if (pressed && key_class == CONIC_KEY_CLASS_OTHER && P(dev, CONIC_PITEM_AUTOMOUSE_AM_EXIT_ON_KEY))
            am_set(c, dev, false);
    }
}

void conic_automouse_tick(conic_core *c, uint32_t t) {
    for (uint8_t dev = 0; dev < 2; dev++) {
        conic_automouse_state *a = &c->am[dev];
        if (!a->active) continue;
        if (c->mouse_held && P(dev, CONIC_PITEM_AUTOMOUSE_AM_ENABLED)) continue;
        if (!P(dev, CONIC_PITEM_AUTOMOUSE_AM_ENABLED) ||
            t - a->last_motion_t >= (uint32_t)P(dev, CONIC_PITEM_AUTOMOUSE_AM_TIMEOUT_MS))
            am_set(c, dev, false);
    }
}

void conic_automouse_layer_state(conic_core *c, uint32_t ls) {
    for (uint8_t dev = 0; dev < 2; dev++) {
        if (c->am[dev].active && !(ls & (1u << c->am[dev].layer))) c->am[dev].active = false;
    }
}

/* 消すレイヤーにオートマウスレイヤーが向いていたら、出てから「切」にする（保存していない変更になる） */
void conic_automouse_layer_removed(conic_core *c, uint8_t id) {
    for (uint8_t dev = 0; dev < 2; dev++) {
        if (c->am[dev].active && c->am[dev].layer == id) am_set(c, dev, false);
        if (P(dev, CONIC_PITEM_AUTOMOUSE_AM_LAYER) == id && P(dev, CONIC_PITEM_AUTOMOUSE_AM_ENABLED))
            conic_param_set(c, CONIC_DEV_PID(dev, CONIC_PITEM_AUTOMOUSE_AM_ENABLED), 0);
    }
}

/* ---------------------------------------------------------------- キー・時刻 */

void conic_on_key(conic_core *c, uint8_t position, bool pressed, uint8_t key_class, uint32_t t) {
    c->now = t;
    conic_automouse_key(c, key_class, pressed, t);
    if (pressed) {
        if (key_class == CONIC_KEY_CLASS_OTHER) {
            c->last_key_t = t;
            c->has_key = true;
        }
        for (int d = 0; d < CONIC_POINTER_DEVICES; d++) c->ptr[d].inertia_active = false;
    }
    conic_telem_key(c, position, pressed, key_class, t);
}

void conic_on_layer_state(conic_core *c, uint32_t ls) {
    conic_automouse_layer_state(c, ls);
    conic_status_poll(c);
}

static const int32_t glide_decay_q16[3] = {55706, 60293, 62915}; /* 10ms ごとに 0.85・0.92・0.96 倍 */

void conic_tick(conic_core *c, uint32_t t, conic_tick_out *out) {
    conic_tick_out dummy;
    if (!out) out = &dummy;
    memset(out, 0, sizeof(*out));
    c->now = t;
    for (uint8_t dev = 0; dev < CONIC_POINTER_DEVICES; dev++) {
        conic_ptr_state *s = &c->ptr[dev];
        conic_pointing_out *o = &out->dev[dev];
        o->mode = s->mode;
        /* なめらかさの残りを出す */
        if ((s->smooth_x || s->smooth_y) && s->has_last && t - s->last_t >= 20) {
            int64_t x = s->smooth_x, y = s->smooth_y;
            s->smooth_x = s->smooth_y = 0;
            process_vec(c, dev, s, x, y, s->mode, s->lspeed, 0, o);
        }
        /* 慣性スクロール */
        int64_t n = (int64_t)P(dev, CONIC_PITEM_POINTER_SCROLL_COUNTS) * Q8;
        if (!P(dev, CONIC_PITEM_POINTER_INERTIA) || s->mode != CONIC_POINTER_MODE_SCROLL) {
            s->inertia_active = false;
            s->vel_x = s->vel_y = 0;
            continue;
        }
        if (!s->inertia_active && s->has_last && t - s->last_t >= 50 && t - s->last_t < 150 &&
            (iabs64(s->vel_x) >= n * 15 || iabs64(s->vel_y) >= n * 15)) {
            s->inertia_active = true;
            s->inertia_t = t;
            if (P(dev, CONIC_PITEM_POINTER_AXIS_LOCK)) {
                if (iabs64(s->vel_x) >= iabs64(s->vel_y)) s->vel_y = 0;
                else s->vel_x = 0;
            }
        }
        if (!s->inertia_active) {
            /* 慣性が始まらなかった（止めてから 150ms 過ぎ）: 速さを捨てる（捨てないと 10ms の tick が止まらない） */
            if (!s->has_last || t - s->last_t >= 150) s->vel_x = s->vel_y = 0;
            continue;
        }
        int32_t glide = P(dev, CONIC_PITEM_POINTER_INERTIA_GLIDE);
        while (t - s->inertia_t >= 10) {
            s->inertia_t += 10;
            s->vel_x = s->vel_x * glide_decay_q16[glide] / 65536;
            s->vel_y = s->vel_y * glide_decay_q16[glide] / 65536;
            emit_scroll(c, dev, s, s->vel_x / 100, s->vel_y / 100, o);
            if (iabs64(s->vel_x) < n * 4 && iabs64(s->vel_y) < n * 4) {
                s->inertia_active = false;
                s->vel_x = s->vel_y = 0;
                break;
            }
        }
        o->mode = CONIC_POINTER_MODE_SCROLL;
        if (o->wheel || o->hwheel) conic_telem_input(c, dev, 0, 0, o, 0, t);
    }
    conic_automouse_tick(c, t);
    conic_telem_tick(c, t);
    /* 状態の知らせ: 命令とレイヤーの変化の後は別に見るので、tick では電池などのために 1 秒ごとだけ */
    if ((c->telem_mask & CONIC_TELEM_STATUS) && t - c->status_poll_t >= CONIC_STATUS_POLL_MS) {
        c->status_poll_t = t;
        conic_status_poll(c);
    }
}

void conic_stick_keys_forget(conic_core *c) { c->ptr[CONIC_DEV_STICK].stick_dir = CONIC_DIR_NONE; }

uint32_t conic_next_tick_ms(const conic_core *c) {
    for (int d = 0; d < CONIC_POINTER_DEVICES; d++) {
        const conic_ptr_state *s = &c->ptr[d];
        if (s->inertia_active || s->smooth_x || s->smooth_y) return 10;
        if (s->mode == CONIC_POINTER_MODE_SCROLL && (s->vel_x || s->vel_y) && conic_param(c, CONIC_DEV_PID(d, CONIC_PITEM_POINTER_INERTIA)))
            return 10;
    }
    if (c->am[0].active || c->am[1].active) return 10;
    if (!c->telem_mask) return 0; /* 何も触っていなければ起こさない */
    /* 知らせ: 溜まっている物がある時だけ間ごとに。ほかは期限の時刻と、状態の知らせの 1 秒ごとだけ */
    uint32_t next = CONIC_TELEMETRY_LEASE_MS - (c->now - c->telem_set_t);
    if (c->now - c->telem_set_t >= CONIC_TELEMETRY_LEASE_MS) next = 1;
    bool pending = c->telem_stick.pending;
    for (int d = 0; d < CONIC_POINTER_DEVICES; d++) pending |= c->telem_in[d].samples != 0;
    if (pending && c->telem_interval < next) next = c->telem_interval;
    if ((c->telem_mask & CONIC_TELEM_STATUS) && CONIC_STATUS_POLL_MS < next) next = CONIC_STATUS_POLL_MS;
    return next ? next : 1;
}
