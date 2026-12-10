/*
 * conic-sim（Mac 用の練習の相手）
 *   conic-sim                    標準入力から枠を読み、標準出力へ枠を書く（時刻は実時間で進む）
 *   conic-sim --script FILE      時刻つきの偽の入力を流し込み、出た物を文字で書く
 *
 * 台本の1行: <時刻 ms> <命令> <引数...>（# から後は書き込み）
 *   ball dx dy / pad dx dy / stick x y / enc 0|1 steps / key pos down|up / layer n on|off
 *   param 0xID value / tick（時刻を進めるだけ）
 */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "sim_board.h"

static conic_sim sim;

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void flush_tx(void) {
    static uint8_t buf[CONIC_SIM_TX_CAP];
    size_t n = conic_sim_tx_take(&sim, buf, sizeof(buf));
    if (n) {
        fwrite(buf, 1, n, stdout);
        fflush(stdout);
    }
}

static int run_frames(void) {
    uint64_t last = mono_ms();
    uint8_t buf[512];
    for (;;) {
        struct pollfd p = {0, POLLIN, 0};
        int r = poll(&p, 1, 10);
        uint64_t now = mono_ms();
        if (now > last) {
            conic_sim_advance(&sim, (uint32_t)(now - last));
            last = now;
        }
        if (r > 0) {
            ssize_t n = read(0, buf, sizeof(buf));
            if (n == 0) break;
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            conic_sim_rx(&sim, buf, (size_t)n);
        }
        flush_tx();
    }
    flush_tx();
    return 0;
}

static void print_out(uint32_t t, const char *what, const conic_pointing_out *o) {
    static const char *modes[] = {"cursor", "scroll", "keys", "off"};
    printf("%6u %-5s mode=%s", t, what, o->mode < 4 ? modes[o->mode] : "?");
    if (o->dx || o->dy) printf(" cursor=(%d,%d)", o->dx, o->dy);
    if (o->wheel || o->hwheel) printf(" scroll=(v%d,h%d)", o->wheel, o->hwheel);
    for (int i = 0; i < o->key_count; i++) printf(" dir%u:%s", o->keys[i].dir, o->keys[i].pressed ? "down" : "up");
    printf("\n");
}

static int run_script(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "台本が開けない: %s\n", path);
        return 2;
    }
    char line[256];
    uint32_t start = sim.now;
    uint32_t layers = sim.layer_state;
    int lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char cmd[32] = {0};
        long t, a = 0, b = 0;
        char word[16] = {0};
        int n = sscanf(line, "%ld %31s %li %li", &t, cmd, &a, &b);
        if (n < 2) continue;
        uint32_t at = start + (uint32_t)t;
        if (at > sim.now) {
            conic_sim_advance(&sim, at - sim.now);
            for (int d = 0; d < CONIC_POINTER_DEVICES; d++) {
                conic_pointing_out *o = &sim.last_tick.dev[d];
                if (o->dx || o->dy || o->wheel || o->hwheel) {
                    o->mode = sim.core.ptr[d].mode;
                    print_out((uint32_t)t, d == 0 ? "tick0" : d == 1 ? "tick1" : "tick2", o);
                }
            }
        }
        uint32_t rel = sim.now - start;
        if (!strcmp(cmd, "ball")) {
            conic_sim_ball(&sim, (int16_t)a, (int16_t)b);
            print_out(rel, "ball", &sim.last_out[0]);
        } else if (!strcmp(cmd, "pad")) {
            conic_sim_pad(&sim, (int16_t)a, (int16_t)b);
            print_out(rel, "pad", &sim.last_out[1]);
        } else if (!strcmp(cmd, "stick")) {
            conic_sim_stick(&sim, (int16_t)a, (int16_t)b);
            print_out(rel, "stick", &sim.last_out[2]);
        } else if (!strcmp(cmd, "enc")) {
            conic_encoder_out o = conic_sim_encoder(&sim, (uint8_t)a, (int8_t)b);
            printf("%6u enc%ld  dir=%d count=%u\n", rel, a, o.direction, o.count);
        } else if (!strcmp(cmd, "key")) {
            sscanf(line, "%ld %31s %li %15s", &t, cmd, &a, word);
            conic_sim_key(&sim, (uint8_t)a, !strcmp(word, "down"));
            printf("%6u key   %ld %s\n", rel, a, word);
        } else if (!strcmp(cmd, "layer")) {
            sscanf(line, "%ld %31s %li %15s", &t, cmd, &a, word);
            conic_sim_layer(&sim, (uint8_t)a, !strcmp(word, "on"));
        } else if (!strcmp(cmd, "param")) {
            int st = conic_param_set(&sim.core, (uint16_t)a, (int32_t)b);
            printf("%6u param 0x%04lX = %ld (status %d)\n", rel, a, b, st);
        } else if (strcmp(cmd, "tick") != 0) {
            fprintf(stderr, "%s:%d 知らない命令 %s\n", path, lineno, cmd);
            fclose(f);
            return 2;
        }
        if (sim.layer_state != layers) {
            printf("%6u layers 0x%03X\n", sim.now - start, sim.layer_state);
            layers = sim.layer_state;
        }
    }
    fclose(f);
    sim.tx_len = 0;
    return 0;
}

int main(int argc, char **argv) {
    conic_sim_init(&sim);
    if (argc == 3 && !strcmp(argv[1], "--script")) return run_script(argv[2]);
    if (argc == 1) return run_frames();
    fprintf(stderr, "使い方: conic-sim [--script FILE]\n");
    return 2;
}
