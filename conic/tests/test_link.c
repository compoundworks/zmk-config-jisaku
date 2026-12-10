/* 通信路 2 本（USB と Bluetooth）・ロックを外すキーが無い時の印・予約のパラメーター・スティックの真ん中の取り直し */
#include "test.h"
#include "../core/src/conic_internal.h"

/* ---------------------------------------------------------------- 2本の通信路を持つ HAL（練習の相手の HAL に tx_link を足した物） */

typedef struct {
    int responses, events;
    uint8_t last_status, last_op;
    uint8_t last_payload[CONIC_MAX_PAYLOAD];
    size_t last_len;
    uint8_t ev_ops[64];
} link_rx;

static conic_hal two_hal;
static link_rx got[CONIC_LINK_COUNT];
static conic_frame_reader got_rd[CONIC_LINK_COUNT];

static void tx_link(void *ctx, uint8_t link, const uint8_t *data, size_t len) {
    (void)ctx;
    conic_packet p;
    for (size_t i = 0; i < len; i++) {
        if (!conic_frame_reader_push(&got_rd[link], data[i], &p)) continue;
        link_rx *g = &got[link];
        if (p.kind == CONIC_KIND_RESPONSE) {
            g->responses++;
            g->last_status = p.status;
            g->last_op = p.op;
            g->last_len = p.len;
            memcpy(g->last_payload, p.payload, p.len);
        } else {
            if (g->events < 64) g->ev_ops[g->events] = p.op;
            g->events++;
        }
    }
}

static conic_sim *two_links(void) {
    conic_sim *s = t_sim(); /* USB で HELLO 済み・ロックは外れている */
    two_hal = *s->core.hal;
    two_hal.tx_link = tx_link;
    s->core.hal = &two_hal;
    memset(got, 0, sizeof(got));
    for (int i = 0; i < CONIC_LINK_COUNT; i++) conic_frame_reader_init(&got_rd[i]);
    return s;
}

static size_t frame(uint8_t seq, uint8_t op, const uint8_t *payload, size_t len, uint8_t *out) {
    return conic_packet_build(CONIC_KIND_REQUEST, seq, op, 0, payload, len, out, CONIC_FRAME_MAX);
}

static void send_on(conic_sim *s, uint8_t link, uint8_t seq, uint8_t op, const uint8_t *payload, size_t len) {
    uint8_t f[CONIC_FRAME_MAX];
    size_t n = frame(seq, op, payload, len, f);
    conic_rx_from(&s->core, link, f, n);
}

static int count_ev(int link, uint8_t op) {
    int n = 0;
    for (int i = 0; i < got[link].events && i < 64; i++) n += got[link].ev_ops[i] == op;
    return n;
}

static void telem_key_on(conic_sim *s, uint8_t link) {
    uint8_t b[6];
    t_put32(b, CONIC_TELEM_KEY | CONIC_TELEM_STATUS);
    t_put16(b + 4, 0);
    send_on(s, link, 0, CONIC_OP_TELEMETRY_SET, b, 6);
}

TEST(link_answers_on_the_link_it_came_from) {
    conic_sim *s = two_links();
    send_on(s, CONIC_LINK_BLE, 5, CONIC_OP_STATUS_GET, NULL, 0);
    CHECK_EQ(got[CONIC_LINK_BLE].responses, 1);
    CHECK_EQ(got[CONIC_LINK_BLE].last_status, CONIC_ST_OK);
    CHECK_EQ(got[CONIC_LINK_USB].responses, 0);
    send_on(s, CONIC_LINK_USB, 5, CONIC_OP_STATUS_GET, NULL, 0);
    CHECK_EQ(got[CONIC_LINK_USB].responses, 1);
    CHECK_EQ(got[CONIC_LINK_BLE].responses, 1);
    /* 知らない通信路の番号は捨てる */
    send_on(s, 7, 6, CONIC_OP_STATUS_GET, NULL, 0);
    CHECK_EQ(got[0].responses + got[1].responses, 2);
}

TEST(link_events_go_only_to_the_peer_and_move_with_hello) {
    conic_sim *s = two_links();
    CHECK_EQ(conic_peer_link(&s->core), CONIC_LINK_USB);
    telem_key_on(s, CONIC_LINK_USB);
    conic_sim_key(s, 25, true);
    CHECK_EQ(count_ev(CONIC_LINK_USB, CONIC_OP_EV_KEY), 1);
    CHECK_EQ(count_ev(CONIC_LINK_BLE, CONIC_OP_EV_KEY), 0);
    /* 別の通信路の HELLO: 今の相手が移り、テレメトリーの印は 0 に戻る */
    send_on(s, CONIC_LINK_BLE, 1, CONIC_OP_HELLO, NULL, 0);
    CHECK_EQ(conic_peer_link(&s->core), CONIC_LINK_BLE);
    CHECK_EQ(s->core.telem_mask, 0);
    CHECK_EQ(got[CONIC_LINK_BLE].last_op, CONIC_OP_HELLO);
    CHECK(conic_get_u32(got[CONIC_LINK_BLE].last_payload + 9) & CONIC_CAP_LINK_BLE);
    conic_sim_set_locked(s, false);
    conic_sim_key(s, 25, false);
    CHECK_EQ(count_ev(CONIC_LINK_BLE, CONIC_OP_EV_KEY) + count_ev(CONIC_LINK_USB, CONIC_OP_EV_KEY), 1); /* 印が 0 */
    /* USB から選んでも、知らせは今の相手（BLE）へ */
    telem_key_on(s, CONIC_LINK_USB);
    int usb_ev = got[CONIC_LINK_USB].events;
    conic_sim_key(s, 25, true);
    CHECK_EQ(count_ev(CONIC_LINK_BLE, CONIC_OP_EV_KEY), 1);
    CHECK_EQ(got[CONIC_LINK_USB].events, usb_ev);
}

TEST(link_closing_the_peer_stops_events_other_link_does_not) {
    conic_sim *s = two_links();
    telem_key_on(s, CONIC_LINK_USB);
    conic_link_closed_on(&s->core, CONIC_LINK_BLE); /* 今の相手ではない通信路: 何も止めない */
    CHECK_EQ(conic_peer_link(&s->core), CONIC_LINK_USB);
    CHECK(s->core.telem_mask & CONIC_TELEM_KEY);
    conic_link_closed_on(&s->core, CONIC_LINK_USB);
    CHECK_EQ(conic_peer_link(&s->core), CONIC_LINK_NONE);
    CHECK_EQ(s->core.telem_mask, 0);
    int ev = got[0].events + got[1].events;
    s->core.telem_mask = CONIC_TELEM_KEY; /* 印が残っていても、今の相手が無ければ出さない */
    conic_sim_key(s, 25, true);
    conic_log(&s->core, CONIC_LOG_LEVEL_WARN, "x");
    CHECK_EQ(got[0].events + got[1].events, ev);
    /* 返事は今の相手が無くても返る */
    send_on(s, CONIC_LINK_BLE, 3, CONIC_OP_STATUS_GET, NULL, 0);
    CHECK_EQ(got[CONIC_LINK_BLE].responses, 1);
}

TEST(link_half_frames_do_not_mix) {
    conic_sim *s = two_links();
    uint8_t fu[CONIC_FRAME_MAX], fb[CONIC_FRAME_MAX];
    uint8_t name[3] = {0, 0, 0};
    size_t nu = frame(11, CONIC_OP_STATUS_GET, NULL, 0, fu);
    size_t nb = frame(12, CONIC_OP_PARAM_GET, name, 1, fb);
    conic_rx_from(&s->core, CONIC_LINK_USB, fu, nu / 2);       /* USB の枠の前半 */
    conic_rx_from(&s->core, CONIC_LINK_BLE, fb, nb);           /* BLE の枠を丸ごと */
    CHECK_EQ(got[CONIC_LINK_BLE].responses, 1);
    CHECK_EQ(got[CONIC_LINK_BLE].last_op, CONIC_OP_PARAM_GET);
    CHECK_EQ(got[CONIC_LINK_USB].responses, 0);
    conic_rx_from(&s->core, CONIC_LINK_USB, fu + nu / 2, nu - nu / 2); /* USB の枠の後半 */
    CHECK_EQ(got[CONIC_LINK_USB].responses, 1);
    CHECK_EQ(got[CONIC_LINK_USB].last_op, CONIC_OP_STATUS_GET);
    CHECK_EQ(got[CONIC_LINK_USB].last_status, CONIC_ST_OK);
    CHECK_EQ(s->core.readers[CONIC_LINK_USB].frames_bad + s->core.readers[CONIC_LINK_BLE].frames_bad, 0);
    /* 片方が閉じると、その通信路の読みかけだけ捨てる */
    conic_rx_from(&s->core, CONIC_LINK_USB, fu, nu / 2);
    conic_rx_from(&s->core, CONIC_LINK_BLE, fb, nb / 2);
    conic_link_closed_on(&s->core, CONIC_LINK_USB);
    CHECK_EQ(s->core.readers[CONIC_LINK_USB].len, 0);
    CHECK(s->core.readers[CONIC_LINK_BLE].len > 0);
    conic_rx_from(&s->core, CONIC_LINK_BLE, fb + nb / 2, nb - nb / 2);
    CHECK_EQ(got[CONIC_LINK_BLE].responses, 2);
}

TEST(link_lock_is_shared) {
    conic_sim *s = two_links();
    send_on(s, CONIC_LINK_BLE, 1, CONIC_OP_HELLO, NULL, 0); /* BLE の HELLO でも閉じる */
    CHECK(conic_is_locked(&s->core));
    uint8_t b[3] = {CONIC_TABLE_MACRO, 0, 0};
    send_on(s, CONIC_LINK_USB, 2, CONIC_OP_TABLE_RESET, b, 3);
    CHECK_EQ(got[CONIC_LINK_USB].last_status, CONIC_ST_LOCKED);
    conic_sim_set_locked(s, false);
    send_on(s, CONIC_LINK_BLE, 3, CONIC_OP_TABLE_RESET, b, 3);
    CHECK_EQ(got[CONIC_LINK_BLE].last_status, CONIC_ST_OK);
    send_on(s, CONIC_LINK_USB, 4, CONIC_OP_TABLE_RESET, b, 3);
    CHECK_EQ(got[CONIC_LINK_USB].last_status, CONIC_ST_OK);
}

TEST(link_resend_memory_is_per_link) {
    conic_sim *s = two_links();
    /* 同じ seq でも、別の通信路の頼みは送り直しではない（両方実行する） */
    uint8_t cnt0 = s->km.count;
    send_on(s, CONIC_LINK_USB, 9, CONIC_OP_KM_LAYER_ADD, NULL, 0);
    send_on(s, CONIC_LINK_BLE, 9, CONIC_OP_KM_LAYER_ADD, NULL, 0);
    CHECK_EQ(s->km.count, cnt0 + 2);
    size_t first_len = got[CONIC_LINK_BLE].last_len;
    uint8_t first[CONIC_MAX_PAYLOAD];
    memcpy(first, got[CONIC_LINK_BLE].last_payload, first_len);
    CHECK(first_len > 0);
    /* 同じ通信路の送り直しは実行しない */
    send_on(s, CONIC_LINK_BLE, 9, CONIC_OP_KM_LAYER_ADD, NULL, 0);
    CHECK_EQ(s->km.count, cnt0 + 2);
    CHECK_EQ(got[CONIC_LINK_BLE].last_status, CONIC_ST_OK);
    CHECK_EQ(got[CONIC_LINK_BLE].last_len, first_len); /* 前の返事をそのまま送り直す */
    CHECK(!memcmp(got[CONIC_LINK_BLE].last_payload, first, first_len));
    /* USB の送り直しは、返事の置き場が BLE の頼みで上書きされている: 実行し直さず BUSY */
    send_on(s, CONIC_LINK_USB, 9, CONIC_OP_KM_LAYER_ADD, NULL, 0);
    CHECK_EQ(s->km.count, cnt0 + 2);
    CHECK_EQ(got[CONIC_LINK_USB].last_status, CONIC_ST_BUSY);
}

TEST(link_plain_hal_has_no_ble) {
    conic_sim *s = t_sim(); /* 練習の相手は 1 本（tx だけ） */
    t_resp r;
    CHECK_EQ(t_request(s, CONIC_OP_HELLO, NULL, 0, &r), CONIC_ST_OK);
    CHECK_EQ(conic_get_u32(r.data + 9) & CONIC_CAP_LINK_BLE, 0);
    /* BLE から来た頼みの返事は、tx_link が無いので捨てる（USB へは送らない） */
    uint8_t f[CONIC_FRAME_MAX];
    size_t n = frame(3, CONIC_OP_STATUS_GET, NULL, 0, f);
    s->tx_len = 0;
    conic_rx_from(&s->core, CONIC_LINK_BLE, f, n);
    CHECK_EQ(s->tx_len, 0);
}

/* ---------------------------------------------------------------- ロックを外すキーが無い時の印 */

TEST(lock_unavailable_flag_and_event) {
    conic_sim *s = t_sim();
    uint8_t b[6];
    t_put32(b, CONIC_TELEM_STATUS);
    t_put16(b + 4, 0);
    t_request(s, CONIC_OP_TELEMETRY_SET, b, 6, NULL);
    t_drain(s);
    t_clear_events();
    t_resp r;
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r);
    CHECK_EQ(r.data[0] & 128, 0);
    conic_set_lock_unavailable(&s->core, true);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 1);
    CHECK_EQ(t_events[t_event_count - 1].data[0] & 128, 128);
    conic_set_lock_unavailable(&s->core, true); /* 同じなら出さない */
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 1);
    t_request(s, CONIC_OP_STATUS_GET, NULL, 0, &r);
    CHECK_EQ(r.data[0] & 128, 128);
    conic_set_lock_unavailable(&s->core, false);
    t_drain(s);
    CHECK_EQ(t_count_events(CONIC_OP_EV_STATUS), 2);
    CHECK_EQ(t_events[t_event_count - 1].data[0] & 128, 0);
}

/* ---------------------------------------------------------------- 予約のパラメーター */

TEST(reserved_param_is_marked_and_accepted) {
    int reserved = 0;
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        const conic_param_desc *d = conic_param_desc_at(i);
        bool r = conic_param_is_reserved(d->id);
        reserved += r;
        CHECK_EQ((d->flags & 4) != 0, r);
    }
    CHECK_EQ(reserved, 1);
    CHECK(conic_param_is_reserved(CONIC_PID_SYSTEM_IDLE_TIMEOUT_S));
    CHECK(!conic_param_is_reserved(CONIC_PID_STICK_RECENTER_ON_BOOT));
    conic_sim *s = t_sim();
    CHECK_EQ(t_param_set(s, CONIC_PID_SYSTEM_IDLE_TIMEOUT_S, 600), CONIC_ST_OK); /* 受けて覚えるだけ */
    CHECK_EQ(t_param_get(s, CONIC_PID_SYSTEM_IDLE_TIMEOUT_S), 600);
}

/* ---------------------------------------------------------------- スティックの真ん中の取り直し */

static void stick_samples(conic_sim *s, int16_t x, int16_t y, int count, uint32_t every) {
    for (int i = 0; i < count; i++) {
        conic_sim_stick(s, x, y);
        conic_sim_advance(s, every);
    }
}

TEST(stick_recenter_uses_first_window_average) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    conic_sim_restart(s); /* 電源を入れ直した（保存はしていないので、パラメーターは入れ直す） */
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    int32_t cx, cy;
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 0);
    stick_samples(s, 44, -36, 4, 50); /* 50ms ごと（左手の読み取りは 20 回/秒）・200ms の間 */
    conic_sim_stick(s, 44, -36);      /* 間が過ぎた後の最初の値で決まる */
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 44);
    CHECK_EQ(cy, -36);
    /* 取り直した真ん中では、同じ値が「真ん中」 */
    CHECK_EQ(s->core.stick_norm_x, 0);
    CHECK_EQ(s->core.stick_norm_y, 0);
    /* パラメーターの値は書き換えない・保存しない */
    CHECK_EQ(t_param_get(s, CONIC_PID_STICK_CENTER_X_MV), 0);
    CHECK(!conic_has_unsaved(&s->core) || t_param_get(s, CONIC_PID_STICK_CENTER_X_MV) == 0);
    /* 入切を切ると、保存してある真ん中に戻る */
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 0);
}

TEST(stick_recenter_refuses_held_or_shaky_or_silent) {
    int32_t cx, cy;
    /* 倒したまま電源を入れた: 保存してある真ん中から 15%（1600mV の 240mV）を越える */
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    stick_samples(s, 300, 0, 4, 50);
    conic_sim_stick(s, 300, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 0);
    CHECK(!s->core.stick_rc.armed); /* 1回きり: この後の値では取り直さない */
    /* 15% の内側ならよい */
    s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    stick_samples(s, 230, 0, 4, 50);
    conic_sim_stick(s, 230, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 230);
    /* ゆれが大きい（触っていた） */
    s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    conic_sim_stick(s, 40, 0);
    conic_sim_advance(s, 50);
    conic_sim_stick(s, 160, 0);
    conic_sim_advance(s, 50);
    conic_sim_stick(s, 40, 0);
    conic_sim_advance(s, 120);
    conic_sim_stick(s, 40, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 0);
    /* 値が足りない（遊びの中で届かなかった） */
    s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    conic_stick_recenter_arm(&s->core, s->now);
    conic_sim_advance(s, 300);
    conic_sim_stick(s, 50, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 0);
}

TEST(stick_recenter_rearms_when_left_reconnects) {
    conic_sim *s = t_sim();
    t_param_set(s, CONIC_PID_STICK_RECENTER_ON_BOOT, 1);
    stick_samples(s, 40, 10, 4, 50);
    conic_sim_stick(s, 40, 10);
    int32_t cx, cy;
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 40);
    /* 左手がつながり直した: 取り直す。うまく取れない間は、前に取った真ん中を使い続ける */
    conic_stick_recenter_arm(&s->core, s->now);
    stick_samples(s, 400, 0, 4, 50); /* 倒したまま */
    conic_sim_stick(s, 400, 0);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 40);
    conic_stick_recenter_arm(&s->core, s->now);
    stick_samples(s, 60, 20, 4, 50);
    conic_sim_stick(s, 60, 20);
    conic_stick_center(&s->core, &cx, &cy);
    CHECK_EQ(cx, 60);
    CHECK_EQ(cy, 20);
}
