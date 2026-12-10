/* 知らせと間引き */
#include "test.h"

static void telem(conic_sim *s, uint32_t mask, uint16_t interval) {
    uint8_t b[6];
    t_put32(b, mask);
    t_put16(b + 4, interval);
    t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL);
    t_clear_events();
}

TEST(no_events_unless_asked) {
    conic_sim *s = t_sim();
    for (int i = 0; i < 50; i++) {
        s->now += 5;
        conic_sim_ball(s, 3, 3);
        conic_sim_key(s, 5, i & 1);
        conic_sim_stick(s, 500, 0);
        conic_sim_encoder(s, 0, 1);
    }
    conic_sim_advance(s, 1000);
    t_drain(s);
    CHECK_EQ(t_event_count, 0);
}

TEST(ev_key_every_press_and_release) {
    conic_sim *s = t_sim();
    telem(s, CONIC_TELEM_KEY, 0);
    conic_sim_key(s, 25, true);
    conic_sim_key(s, 25, false);
    conic_sim_key(s, 20, true);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_KEY), 3);
    CHECK_EQ(t_events[0].len, 7);
    CHECK_EQ(t_events[0].data[4], 25);
    CHECK_EQ(t_events[0].data[5], 1);
    CHECK_EQ(t_events[0].data[6], CONIC_KEY_CLASS_MODIFIER);
    CHECK_EQ(t_events[1].data[5], 0);
}

TEST(ev_input_is_thinned_and_keeps_sums) {
    conic_sim *s = t_sim();
    telem(s, CONIC_TELEM_INPUT, 16);
    int sent_x = 0;
    for (int i = 0; i < 125; i++) { /* 1秒に 125 回（8ms ごと） */
        s->now += 8;
        conic_sim_ball(s, 2, -1);
        sent_x += 2;
        conic_sim_advance(s, 0);
    }
    conic_sim_advance(s, 100);
    t_drain(s);
    int n = t_count_events(CONIC_OP_EV_INPUT);
    CHECK(n >= 55 && n <= 65); /* 毎秒 60 件ほど */
    int raw = 0, cur = 0, samples = 0;
    for (int i = 0; i < t_event_count; i++) {
        if (t_events[i].op != CONIC_OP_EV_INPUT) continue;
        CHECK_EQ(t_events[i].len, 21);
        CHECK_EQ(t_events[i].data[0], CONIC_DEV_TRACKBALL);
        samples += t_events[i].data[5];
        raw += (int16_t)conic_get_u16(t_events[i].data + 6);
        cur += (int16_t)conic_get_u16(t_events[i].data + 10);
    }
    CHECK_EQ(samples, 125);
    CHECK_EQ(raw, sent_x);
    CHECK_EQ(cur, sent_x);
    /* 間を 100ms にすると減る */
    telem(s, CONIC_TELEM_INPUT, 100);
    for (int i = 0; i < 125; i++) {
        s->now += 8;
        conic_sim_ball(s, 1, 0);
    }
    conic_sim_advance(s, 200);
    t_drain(s);
    n = t_count_events(CONIC_OP_EV_INPUT);
    CHECK(n >= 9 && n <= 12);
}

TEST(ev_stick_and_encoder) {
    conic_sim *s = t_sim();
    telem(s, CONIC_TELEM_STICK | CONIC_TELEM_ENCODER, 16);
    s->now += 50;
    conic_sim_stick(s, 920, -300);
    s->now += 5;
    conic_sim_stick(s, 1720, -300); /* 間引かれ、後で最後の値が出る */
    conic_sim_advance(s, 30);
    conic_sim_encoder(s, 1, -1);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STICK), 2);
    const t_event *e = &t_events[0];
    CHECK_EQ((int16_t)conic_get_u16(e->data + 4), 920);
    CHECK_EQ((int16_t)conic_get_u16(e->data + 8), 500); /* (920-120)/1600 */
    e = &t_events[1];
    CHECK_EQ((int16_t)conic_get_u16(e->data + 4), 1720);
    CHECK_EQ((int16_t)conic_get_u16(e->data + 8), 1000);
    CHECK_EQ(t_count_events(CONIC_OP_EV_ENCODER), 1);
    for (int i = 0; i < t_event_count; i++) {
        if (t_events[i].op == CONIC_OP_EV_ENCODER) {
            CHECK_EQ(t_events[i].data[4], 1);
            CHECK_EQ((int8_t)t_events[i].data[6], -1);
            CHECK_EQ(t_events[i].data[7], 1);
        }
    }
}

TEST(ev_status_on_change_only) {
    conic_sim *s = t_sim();
    uint8_t b[6];
    t_put32(b, CONIC_TELEM_STATUS);
    t_put16(b + 4, 0);
    t_clear_events();
    t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL);
    conic_sim_advance(s, 100);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 1); /* 選んだ時に1回 */
    conic_sim_advance(s, 500);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 1); /* 変わらなければ出ない */
    conic_sim_layer(s, 3, true);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 2);
    CHECK_EQ(t_events[t_event_count - 1].data[1], 3);
    t_param_set(s, CONIC_PID_TRACKBALL_CPI, 1000); /* 保存していない変更ができた */
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 3);
    CHECK_EQ(t_events[t_event_count - 1].data[0] & 1, 1);
    s->dev.battery_left = 64; /* 命令の外で変わる物は tick で 1 秒ごとに見る */
    conic_sim_advance(s, CONIC_STATUS_POLL_MS);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 4);
}

TEST(ev_log_text) {
    conic_sim *s = t_sim();
    conic_log(&s->core, CONIC_LOG_LEVEL_INFO, "nothing");
    telem(s, CONIC_TELEM_LOG, 0);
    conic_log(&s->core, CONIC_LOG_LEVEL_WARN, "hello");
    char big[400];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    conic_log(&s->core, CONIC_LOG_LEVEL_ERROR, big);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_LOG), 2);
    CHECK_EQ(t_events[0].data[4], CONIC_LOG_LEVEL_WARN);
    CHECK_EQ(t_events[0].len, 10);
    CHECK(!memcmp(t_events[0].data + 5, "hello", 5));
    CHECK_EQ(t_events[1].len, CONIC_MAX_PAYLOAD);
}
