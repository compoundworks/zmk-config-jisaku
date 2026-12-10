/*
 * Conic Link の枠: CRC-16/CCITT-FALSE・COBS・流れてくるバイトから packet を取り出す読み手・packet の組み立て。
 * ZMK にも Zephyr にも頼らない（C11・stdint/stdbool/stddef/string だけ）。
 */
#ifndef CONIC_FRAME_H
#define CONIC_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "conic_schema.h"

#define CONIC_PACKET_HEADER 4
#define CONIC_PACKET_MAX (CONIC_PACKET_HEADER + CONIC_MAX_PAYLOAD + 2)
/* COBS は 254 バイトごとに 1 バイト増える。最後の 0x00 を足して枠の最大。 */
#define CONIC_FRAME_MAX (CONIC_PACKET_MAX + (CONIC_PACKET_MAX / 254) + 2)

typedef struct {
    uint8_t kind;
    uint8_t seq;
    uint8_t op;
    uint8_t status;
    uint16_t len;
    const uint8_t *payload; /* 読み手の中を指す。次に push するまで有効 */
} conic_packet;

uint16_t conic_crc16(const uint8_t *data, size_t len);

/* src を COBS にして dst へ（最後の 0x00 は付けない）。書いた長さを返す。dst が足りなければ 0。 */
size_t conic_cobs_encode(const uint8_t *src, size_t len, uint8_t *dst, size_t cap);
/* COBS を戻す。壊れていれば 0 を返し、ok を false にする。 */
size_t conic_cobs_decode(const uint8_t *src, size_t len, uint8_t *dst, size_t cap, bool *ok);

/* packet を組み立てて枠（COBS + 0x00）にする。書いた長さ（0 = 入り切らない）。 */
size_t conic_packet_build(uint8_t kind, uint8_t seq, uint8_t op, uint8_t status,
                          const uint8_t *payload, size_t len, uint8_t *frame, size_t cap);

/* 流れてくるバイトから packet を取り出す読み手 */
typedef struct {
    uint8_t enc[CONIC_FRAME_MAX];
    uint8_t raw[CONIC_PACKET_MAX];
    uint16_t len;
    bool overflow;
    uint32_t frames_ok;
    uint32_t frames_bad; /* COBS の誤り・CRC の誤り・短すぎ */
    uint32_t frames_long; /* 長すぎて捨てた */
} conic_frame_reader;

void conic_frame_reader_init(conic_frame_reader *r);
/* 1 バイト入れる。packet が1つ揃えば true を返し out に入れる。 */
bool conic_frame_reader_push(conic_frame_reader *r, uint8_t byte, conic_packet *out);

/* リトルエンディアンの読み書き */
static inline void conic_put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void conic_put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline uint16_t conic_get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t conic_get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#endif /* CONIC_FRAME_H */
