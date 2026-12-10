/* 枠: CRC・COBS・読み手 */
#include "test.h"

static uint32_t rng = 12345;
static uint32_t rnd(void) {
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

TEST(crc16_check_value) {
    CHECK_EQ(conic_crc16((const uint8_t *)"123456789", 9), 0x29B1);
    CHECK_EQ(conic_crc16(NULL, 0), 0xFFFF);
}

TEST(cobs_roundtrip_many_lengths) {
    uint8_t src[600], enc[700], dec[700];
    for (size_t len = 0; len < 600; len += (len < 300 ? 1 : 37)) {
        for (size_t i = 0; i < len; i++) src[i] = (rnd() % 4 == 0) ? 0 : (uint8_t)rnd();
        size_t n = conic_cobs_encode(src, len, enc, sizeof(enc));
        CHECK(n >= len + 1);
        CHECK(n <= len + len / 254 + 2);
        for (size_t i = 0; i < n; i++) CHECK(enc[i] != 0);
        bool ok;
        size_t m = conic_cobs_decode(enc, n, dec, sizeof(dec), &ok);
        CHECK(ok);
        CHECK_EQ(m, len);
        CHECK(memcmp(src, dec, len) == 0);
    }
    /* 0 の無い 254 バイトちょうど・0 だけ */
    memset(src, 0x55, 254);
    size_t n = conic_cobs_encode(src, 254, enc, sizeof(enc));
    bool ok;
    CHECK_EQ(conic_cobs_decode(enc, n, dec, sizeof(dec), &ok), 254);
    CHECK(ok);
    memset(src, 0, 10);
    n = conic_cobs_encode(src, 10, enc, sizeof(enc));
    CHECK_EQ(n, 11);
}

TEST(cobs_decode_rejects_broken) {
    uint8_t dec[16];
    bool ok;
    const uint8_t bad1[] = {0x05, 1, 2};      /* 長さが足りない */
    const uint8_t bad2[] = {0x03, 1, 0, 2};   /* 中に 0 */
    const uint8_t bad3[] = {0x00};
    conic_cobs_decode(bad1, sizeof(bad1), dec, sizeof(dec), &ok);
    CHECK(!ok);
    conic_cobs_decode(bad2, sizeof(bad2), dec, sizeof(dec), &ok);
    CHECK(!ok);
    conic_cobs_decode(bad3, sizeof(bad3), dec, sizeof(dec), &ok);
    CHECK(!ok);
    const uint8_t big[] = {0x0A, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    conic_cobs_decode(big, sizeof(big), dec, 4, &ok); /* 置き場が足りない */
    CHECK(!ok);
}

TEST(packet_roundtrip_through_reader) {
    uint8_t payload[CONIC_MAX_PAYLOAD], frame[CONIC_FRAME_MAX];
    conic_frame_reader r;
    conic_frame_reader_init(&r);
    for (size_t len = 0; len <= CONIC_MAX_PAYLOAD; len += 17) {
        for (size_t i = 0; i < len; i++) payload[i] = (uint8_t)(i * 7);
        size_t n = conic_packet_build(CONIC_KIND_RESPONSE, 9, 0x41, 3, payload, len, frame, sizeof(frame));
        CHECK(n > 0);
        CHECK_EQ(frame[n - 1], 0);
        conic_packet p;
        int got = 0;
        for (size_t i = 0; i < n; i++) got += conic_frame_reader_push(&r, frame[i], &p);
        CHECK_EQ(got, 1);
        CHECK_EQ(p.kind, CONIC_KIND_RESPONSE);
        CHECK_EQ(p.seq, 9);
        CHECK_EQ(p.op, 0x41);
        CHECK_EQ(p.status, 3);
        CHECK_EQ(p.len, len);
        CHECK(memcmp(p.payload, payload, len) == 0);
    }
    /* 大きすぎる payload は組み立てない */
    CHECK_EQ(conic_packet_build(1, 1, 1, 0, payload, CONIC_MAX_PAYLOAD + 1, frame, sizeof(frame)), 0);
    /* 枠の置き場が足りない */
    CHECK_EQ(conic_packet_build(1, 1, 1, 0, payload, 100, frame, 50), 0);
}

TEST(reader_drops_bad_crc_and_recovers) {
    uint8_t frame[CONIC_FRAME_MAX];
    conic_frame_reader r;
    conic_frame_reader_init(&r);
    const uint8_t pl[] = {1, 2, 3};
    size_t n = conic_packet_build(1, 5, 2, 0, pl, 3, frame, sizeof(frame));
    frame[2] ^= 0x40; /* 中身を壊す（0 にならないように） */
    if (frame[2] == 0) frame[2] = 1;
    conic_packet p;
    int got = 0;
    for (size_t i = 0; i < n; i++) got += conic_frame_reader_push(&r, frame[i], &p);
    CHECK_EQ(got, 0);
    CHECK_EQ(r.frames_bad, 1);
    n = conic_packet_build(1, 6, 2, 0, pl, 3, frame, sizeof(frame));
    for (size_t i = 0; i < n; i++) got += conic_frame_reader_push(&r, frame[i], &p);
    CHECK_EQ(got, 1);
    CHECK_EQ(p.seq, 6);
}

TEST(reader_drops_too_long_and_short) {
    conic_frame_reader r;
    conic_frame_reader_init(&r);
    conic_packet p;
    int got = 0;
    for (int i = 0; i < 2000; i++) got += conic_frame_reader_push(&r, 0x11, &p);
    got += conic_frame_reader_push(&r, 0, &p);
    CHECK_EQ(got, 0);
    CHECK_EQ(r.frames_long, 1);
    /* 短すぎる枠（COBS としては正しいが 6 バイトに足りない） */
    const uint8_t tiny[] = {0x03, 1, 2, 0};
    for (size_t i = 0; i < sizeof(tiny); i++) got += conic_frame_reader_push(&r, tiny[i], &p);
    CHECK_EQ(got, 0);
    CHECK_EQ(r.frames_bad, 1);
    /* 0x00 が続くだけなら何も起きない */
    for (int i = 0; i < 5; i++) got += conic_frame_reader_push(&r, 0, &p);
    CHECK_EQ(got, 0);
    CHECK_EQ(r.frames_bad, 1);
    /* その後の正しい枠は読める */
    uint8_t frame[CONIC_FRAME_MAX];
    size_t n = conic_packet_build(1, 1, 1, 0, NULL, 0, frame, sizeof(frame));
    for (size_t i = 0; i < n; i++) got += conic_frame_reader_push(&r, frame[i], &p);
    CHECK_EQ(got, 1);
}

TEST(reader_random_garbage_never_crashes) {
    conic_frame_reader r;
    conic_frame_reader_init(&r);
    conic_packet p;
    int got = 0;
    for (int i = 0; i < 200000; i++) got += conic_frame_reader_push(&r, (uint8_t)(rnd() % 7 == 0 ? 0 : rnd()), &p);
    CHECK(got < 5); /* CRC があるので、偶然通る事はほぼ無い */
    CHECK(r.frames_bad > 1000);
}

TEST(sim_ignores_garbage_and_answers_after) {
    conic_sim *s = t_sim();
    uint8_t junk[3000];
    for (size_t i = 0; i < sizeof(junk); i++) junk[i] = (uint8_t)rnd();
    conic_sim_rx(s, junk, sizeof(junk));
    const uint8_t z = 0;
    conic_sim_rx(s, &z, 1);
    s->tx_len = 0;
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
}
