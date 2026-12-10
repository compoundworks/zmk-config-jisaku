/* テストの入口と、練習の相手を相手にする道具 */
#include <stdlib.h>

#include "test.h"

#define MAX_TESTS 256
static struct {
    const char *name;
    t_fn fn;
} tests[MAX_TESTS];
static int test_count;
int t_failures, t_checks;
static const char *current;

t_event t_events[T_MAX_EVENTS];
int t_event_count;

void t_register(const char *name, t_fn fn) {
    if (test_count < MAX_TESTS) {
        tests[test_count].name = name;
        tests[test_count].fn = fn;
        test_count++;
    }
}

void t_fail_at(const char *file, int line, const char *expr, long long a, long long b) {
    t_failures++;
    fprintf(stderr, "  失敗 %s (%s:%d): %s", current, file, line, expr);
    if (a || b) fprintf(stderr, "  [%lld と %lld]", a, b);
    fprintf(stderr, "\n");
}

static conic_sim the_sim;

conic_sim *t_sim(void) {
    conic_sim_init(&the_sim);
    /* アプリと同じく HELLO で始める（知らせの行き先 = 今の相手が決まる）。HELLO で閉じたロックは、
     * 人がキーボードの上で外した事にする（ロックのテストは自分で閉じる） */
    t_request(&the_sim, CONIC_OP_HELLO, NULL, 0, NULL);
    conic_sim_set_locked(&the_sim, false);
    t_clear_events();
    return &the_sim;
}

void t_clear_events(void) { t_event_count = 0; }

int t_count_events(uint8_t op) {
    int n = 0;
    for (int i = 0; i < t_event_count; i++) n += t_events[i].op == op;
    return n;
}

static uint8_t seq_counter;
int t_resp_count; /* 直前の t_request で届いた返事の数 */
static t_resp *pending_resp;
static uint8_t pending_seq;

static void parse_tx(conic_sim *s) {
    static uint8_t buf[CONIC_SIM_TX_CAP];
    static conic_frame_reader rd;
    size_t n = conic_sim_tx_take(s, buf, sizeof(buf));
    conic_packet p;
    for (size_t i = 0; i < n; i++) {
        if (!conic_frame_reader_push(&rd, buf[i], &p)) continue;
        if (p.kind == CONIC_KIND_EVENT) {
            if (t_event_count < T_MAX_EVENTS) {
                t_event *e = &t_events[t_event_count++];
                e->op = p.op;
                e->len = p.len;
                memcpy(e->data, p.payload, p.len);
            }
        } else if (p.kind == CONIC_KIND_RESPONSE && pending_resp && p.seq == pending_seq) {
            t_resp_count++;
            pending_resp->status = p.status;
            pending_resp->len = p.len;
            memcpy(pending_resp->data, p.payload, p.len);
        }
    }
}

void t_drain(conic_sim *s) { parse_tx(s); }

int t_request(conic_sim *s, uint8_t op, const uint8_t *payload, size_t len, t_resp *r) {
    seq_counter = (uint8_t)(seq_counter % 255 + 1);
    return t_request_seq(s, seq_counter, op, payload, len, r);
}

int t_request_seq(conic_sim *s, uint8_t seq, uint8_t op, const uint8_t *payload, size_t len, t_resp *r) {
    static t_resp scratch;
    if (!r) r = &scratch;
    t_resp_count = 0;
    uint8_t frame[CONIC_FRAME_MAX];
    size_t n = conic_packet_build(CONIC_KIND_REQUEST, seq, op, 0, payload, len, frame, sizeof(frame));
    memset(r, 0, sizeof(*r));
    r->status = -1;
    pending_resp = r;
    pending_seq = seq;
    conic_sim_rx(s, frame, n);
    parse_tx(s);
    pending_resp = NULL;
    return r->status;
}

int t_param_set(conic_sim *s, uint16_t id, int32_t v) {
    uint8_t b[7];
    t_resp r;
    b[0] = 1;
    t_put16(b + 1, id);
    t_put32(b + 3, (uint32_t)v);
    t_request(s, CONIC_OP_PARAM_SET, b, sizeof(b), &r);
    return r.len >= 4 ? r.data[3] : r.status;
}

int32_t t_param_get(conic_sim *s, uint16_t id) {
    uint8_t b[3] = {1, 0, 0};
    t_resp r;
    t_put16(b + 1, id);
    t_request(s, CONIC_OP_PARAM_GET, b, sizeof(b), &r);
    return (int32_t)conic_get_u32(r.data + 4);
}

int main(int argc, char **argv) {
    int ran = 0, failed_tests = 0;
    for (int i = 0; i < test_count; i++) {
        if (argc > 1 && !strstr(tests[i].name, argv[1])) continue;
        current = tests[i].name;
        int before = t_failures;
        tests[i].fn();
        ran++;
        if (t_failures != before) {
            failed_tests++;
            fprintf(stderr, "NG %s\n", tests[i].name);
        }
    }
    printf("テスト %d 本・確かめ %d 回・失敗したテスト %d 本\n", ran, t_checks, failed_tests);
    return failed_tests ? 1 : 0;
}
