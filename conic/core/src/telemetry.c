/* 知らせ（EV_*）と間引き */
#include <string.h>

#include "conic_internal.h"

static int16_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

static void flush_input(conic_core *c, uint8_t dev, uint32_t t) {
    conic_telem_agg *a = &c->telem_in[dev];
    if (!a->samples) return;
    uint8_t b[21];
    b[0] = dev;
    conic_put_u32(b + 1, t);
    b[5] = a->samples;
    conic_put_u16(b + 6, (uint16_t)sat16(a->raw_x));
    conic_put_u16(b + 8, (uint16_t)sat16(a->raw_y));
    conic_put_u16(b + 10, (uint16_t)sat16(a->cur_x));
    conic_put_u16(b + 12, (uint16_t)sat16(a->cur_y));
    conic_put_u16(b + 14, (uint16_t)sat16(a->wheel));
    conic_put_u16(b + 16, (uint16_t)sat16(a->hwheel));
    b[18] = a->mode;
    conic_put_u16(b + 19, (uint16_t)(a->speed > 65535 ? 65535 : a->speed));
    conic_send_event(c, CONIC_OP_EV_INPUT, b, sizeof(b));
    uint32_t last = t;
    memset(a, 0, sizeof(*a));
    a->last_emit = last;
    a->emitted_once = true;
}

void conic_telem_input(conic_core *c, uint8_t dev, int16_t raw_x, int16_t raw_y, const conic_pointing_out *out,
                       uint32_t speed, uint32_t t) {
    if (!(c->telem_mask & CONIC_TELEM_INPUT) || dev >= CONIC_POINTER_DEVICES) return;
    conic_telem_agg *a = &c->telem_in[dev];
    /* スティックは生の値（位置）なので足さずに最後の値を送る */
    if (dev == CONIC_DEV_STICK) {
        a->raw_x = raw_x;
        a->raw_y = raw_y;
    } else {
        a->raw_x += raw_x;
        a->raw_y += raw_y;
    }
    a->cur_x += out->dx;
    a->cur_y += out->dy;
    a->wheel += out->wheel;
    a->hwheel += out->hwheel;
    if (a->samples < 255) a->samples++;
    a->mode = out->mode;
    a->speed = speed;
    if (!a->emitted_once || t - a->last_emit >= c->telem_interval) flush_input(c, dev, t);
}

static void flush_stick(conic_core *c, uint32_t t) {
    if (!c->telem_stick.pending) return;
    uint8_t b[12];
    conic_put_u32(b, c->telem_stick.t);
    conic_put_u16(b + 4, (uint16_t)c->telem_stick.raw_x);
    conic_put_u16(b + 6, (uint16_t)c->telem_stick.raw_y);
    conic_put_u16(b + 8, (uint16_t)c->telem_stick.nx);
    conic_put_u16(b + 10, (uint16_t)c->telem_stick.ny);
    conic_send_event(c, CONIC_OP_EV_STICK, b, sizeof(b));
    c->telem_stick.pending = false;
    c->telem_stick.last_emit = t;
    c->telem_stick.emitted_once = true;
}

void conic_telem_stick(conic_core *c, int16_t raw_x, int16_t raw_y, int16_t nx, int16_t ny, uint32_t t) {
    if (!(c->telem_mask & CONIC_TELEM_STICK)) return;
    c->telem_stick.raw_x = raw_x;
    c->telem_stick.raw_y = raw_y;
    c->telem_stick.nx = nx;
    c->telem_stick.ny = ny;
    c->telem_stick.t = t;
    c->telem_stick.pending = true;
    if (!c->telem_stick.emitted_once || t - c->telem_stick.last_emit >= c->telem_interval) flush_stick(c, t);
}

void conic_telem_key(conic_core *c, uint8_t position, bool pressed, uint8_t key_class, uint32_t t) {
    if (!(c->telem_mask & CONIC_TELEM_KEY)) return;
    uint8_t b[7];
    conic_put_u32(b, t);
    b[4] = position;
    b[5] = pressed ? 1 : 0;
    b[6] = key_class;
    conic_send_event(c, CONIC_OP_EV_KEY, b, sizeof(b));
}

void conic_telem_encoder(conic_core *c, uint8_t enc, int8_t raw, int8_t dir, uint8_t count, uint32_t t) {
    if (!(c->telem_mask & CONIC_TELEM_ENCODER)) return;
    uint8_t b[8];
    conic_put_u32(b, t);
    b[4] = enc;
    b[5] = (uint8_t)raw;
    b[6] = (uint8_t)dir;
    b[7] = count;
    conic_send_event(c, CONIC_OP_EV_ENCODER, b, sizeof(b));
}

void conic_log(conic_core *c, uint8_t level, const char *text) {
    if (!(c->telem_mask & CONIC_TELEM_LOG)) return;
    uint8_t b[CONIC_MAX_PAYLOAD];
    size_t n = text ? strlen(text) : 0;
    if (n > CONIC_MAX_PAYLOAD - 5) n = CONIC_MAX_PAYLOAD - 5;
    conic_put_u32(b, c->hal && c->hal->now_ms ? c->hal->now_ms(c->hal->ctx) : c->now); /* HAL の時刻 */
    b[4] = level;
    if (n) memcpy(b + 5, text, n);
    conic_send_event(c, CONIC_OP_EV_LOG, b, 5 + n);
}

void conic_telem_tick(conic_core *c, uint32_t t) {
    /* 期限: TELEMETRY_SET を受けてから CONIC_TELEMETRY_LEASE_MS たったら止める（アプリは 20 秒ごとに送り直す） */
    if (c->telem_mask && t - c->telem_set_t >= CONIC_TELEMETRY_LEASE_MS) {
        c->telem_mask = 0;
        return;
    }
    for (uint8_t d = 0; d < CONIC_POINTER_DEVICES; d++) {
        conic_telem_agg *a = &c->telem_in[d];
        if (a->samples && t - a->last_emit >= c->telem_interval) flush_input(c, d, t);
    }
    if (c->telem_stick.pending && t - c->telem_stick.last_emit >= c->telem_interval) flush_stick(c, t);
}

void conic_status_poll(conic_core *c) {
    if (!(c->telem_mask & CONIC_TELEM_STATUS)) return;
    uint8_t b[16];
    conic_status_encode(c, b);
    /* 最後の 4 バイト（起動からの時間）は比べない */
    if (c->status_valid && memcmp(b, c->last_status, 12) == 0) return;
    memcpy(c->last_status, b, sizeof(b));
    c->status_valid = true;
    conic_send_event(c, CONIC_OP_EV_STATUS, b, sizeof(b));
}
