/* 外部ライブラリ無しの小さなテストの枠組み */
#ifndef CONIC_TEST_H
#define CONIC_TEST_H

#include <stdio.h>
#include <string.h>

#include "sim_board.h"

typedef void (*t_fn)(void);
void t_register(const char *name, t_fn fn);
extern int t_failures;
extern int t_checks;
void t_fail_at(const char *file, int line, const char *expr, long long a, long long b);

#define TEST(name)                                                         \
    static void name(void);                                                \
    __attribute__((constructor)) static void reg_##name(void) { t_register(#name, name); } \
    static void name(void)

#define CHECK(c)                                                           \
    do {                                                                   \
        t_checks++;                                                        \
        if (!(c)) t_fail_at(__FILE__, __LINE__, #c, 0, 0);                 \
    } while (0)

#define CHECK_EQ(a, b)                                                     \
    do {                                                                   \
        long long _a = (long long)(a), _b = (long long)(b);                \
        t_checks++;                                                        \
        if (_a != _b) t_fail_at(__FILE__, __LINE__, #a " == " #b, _a, _b); \
    } while (0)

/* 練習の相手を相手にした頼みと返事 */
typedef struct {
    int status; /* -1 = 返事が無い */
    uint8_t data[CONIC_MAX_PAYLOAD];
    size_t len;
} t_resp;

typedef struct {
    uint8_t op;
    uint8_t data[CONIC_MAX_PAYLOAD];
    size_t len;
} t_event;

#define T_MAX_EVENTS 4096
extern t_event t_events[T_MAX_EVENTS];
extern int t_event_count;

conic_sim *t_sim(void); /* 初めの状態の練習の相手（毎回作り直す） */
int t_request(conic_sim *s, uint8_t op, const uint8_t *payload, size_t len, t_resp *r);
/* seq を決めて頼む（送り直しのテスト） */
int t_request_seq(conic_sim *s, uint8_t seq, uint8_t op, const uint8_t *payload, size_t len, t_resp *r);
extern int t_resp_count;
void t_drain(conic_sim *s);           /* 送り出された知らせを t_events に溜める */
void t_clear_events(void);
int t_count_events(uint8_t op);
int t_param_set(conic_sim *s, uint16_t id, int32_t v); /* PARAM_SET 1件の status */
int32_t t_param_get(conic_sim *s, uint16_t id);

static inline void t_put16(uint8_t *p, uint16_t v) { conic_put_u16(p, v); }
static inline void t_put32(uint8_t *p, uint32_t v) { conic_put_u32(p, v); }

#endif
