/* 枠: CRC・COBS・読み手・packet の組み立て */
#include <string.h>

#include "conic/frame.h"

uint16_t conic_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)(data[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

size_t conic_cobs_encode(const uint8_t *src, size_t len, uint8_t *dst, size_t cap) {
    if (cap == 0) return 0;
    size_t code_idx = 0, o = 1;
    uint8_t code = 1;
    for (size_t i = 0; i < len; i++) {
        if (src[i] == 0) {
            dst[code_idx] = code;
            if (o >= cap) return 0;
            code_idx = o++;
            code = 1;
        } else {
            if (o >= cap) return 0;
            dst[o++] = src[i];
            code++;
            if (code == 0xFF) {
                dst[code_idx] = code;
                if (o >= cap) return 0;
                code_idx = o++;
                code = 1;
            }
        }
    }
    dst[code_idx] = code;
    return o;
}

size_t conic_cobs_decode(const uint8_t *src, size_t len, uint8_t *dst, size_t cap, bool *ok) {
    size_t i = 0, o = 0;
    *ok = false;
    while (i < len) {
        uint8_t code = src[i];
        if (code == 0 || i + code > len) return 0;
        i++;
        for (uint8_t k = 1; k < code; k++) {
            if (o >= cap || src[i] == 0) return 0;
            dst[o++] = src[i++];
        }
        if (code != 0xFF && i < len) {
            if (o >= cap) return 0;
            dst[o++] = 0;
        }
    }
    *ok = true;
    return o;
}

size_t conic_packet_build(uint8_t kind, uint8_t seq, uint8_t op, uint8_t status, const uint8_t *payload,
                          size_t len, uint8_t *frame, size_t cap) {
    uint8_t raw[CONIC_PACKET_MAX];
    if (len > CONIC_MAX_PAYLOAD) return 0;
    raw[0] = kind;
    raw[1] = seq;
    raw[2] = op;
    raw[3] = status;
    if (len) memcpy(raw + CONIC_PACKET_HEADER, payload, len);
    uint16_t crc = conic_crc16(raw, CONIC_PACKET_HEADER + len);
    conic_put_u16(raw + CONIC_PACKET_HEADER + len, crc);
    if (cap < 1) return 0;
    size_t n = conic_cobs_encode(raw, CONIC_PACKET_HEADER + len + 2, frame, cap - 1);
    if (n == 0) return 0;
    frame[n] = 0;
    return n + 1;
}

void conic_frame_reader_init(conic_frame_reader *r) { memset(r, 0, sizeof(*r)); }

bool conic_frame_reader_push(conic_frame_reader *r, uint8_t byte, conic_packet *out) {
    if (byte != 0) {
        if (r->overflow) return false;
        if (r->len >= sizeof(r->enc)) {
            r->overflow = true;
            return false;
        }
        r->enc[r->len++] = byte;
        return false;
    }
    /* 枠の終わり */
    if (r->overflow) {
        r->overflow = false;
        r->len = 0;
        r->frames_long++;
        return false;
    }
    if (r->len == 0) return false; /* 0x00 が続いただけ */
    bool ok;
    size_t n = conic_cobs_decode(r->enc, r->len, r->raw, sizeof(r->raw), &ok);
    r->len = 0;
    if (!ok || n < CONIC_PACKET_HEADER + 2) {
        r->frames_bad++;
        return false;
    }
    uint16_t crc = conic_get_u16(r->raw + n - 2);
    if (conic_crc16(r->raw, n - 2) != crc) {
        r->frames_bad++;
        return false;
    }
    out->kind = r->raw[0];
    out->seq = r->raw[1];
    out->op = r->raw[2];
    out->status = r->raw[3];
    out->len = (uint16_t)(n - CONIC_PACKET_HEADER - 2);
    out->payload = r->raw + CONIC_PACKET_HEADER;
    r->frames_ok++;
    return true;
}
