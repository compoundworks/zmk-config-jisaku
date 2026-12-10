/*
 * Conic: macros from the conic table 2 (macro, 32 entries, up to 20 steps).
 * `&conic_macro N` ("conic,behavior-macro"), N = table index.
 *
 * After ZMK v0.3 (v0.3-branch acfd8e5) app/src/behaviors/behavior_macro.c and
 * app/src/behavior_queue.c. Original: Copyright (c) 2022 The ZMK Contributors,
 * SPDX-License-Identifier: MIT. The timing is the same as a ZMK macro in its default mode
 * running through ZMK's behavior queue:
 *   TAP      press, wait tap_ms, release, wait wait_ms   (ZMK tap mode)
 *   PRESS    press, wait wait_ms                         (ZMK &macro_press)
 *   RELEASE  release, wait wait_ms                       (ZMK &macro_release)
 *   WAIT     wait param1 ms
 *   CALL     run macro param1 with its own wait_ms / tap_ms, then continue (2 levels at most)
 * Everything runs when the key is pressed; releasing the key does nothing (a ZMK macro without
 * &macro_pause_for_release). The first steps run inside the key press, the rest from a delayed
 * work item, like ZMK's queue (behavior_queue_process_next).
 *
 * Why not ZMK's behavior queue: zmk_behavior_queue_add() puts one press or one release at a time
 * into a k_msgq; when it is full the item is dropped, which can drop a release after its press
 * went in (a key stays down). Here the steps are read from the table one at a time while running
 * (no expansion), a whole macro waits in a small FIFO (CONFIG_CONIC_TYPING_MACRO_QUEUE) and is
 * dropped as a whole when the FIFO is full, and every key a macro pressed is remembered until it
 * is released: if the running macro's table entry changes, the macro stops and those keys are
 * released.
 */

#define DT_DRV_COMPAT conic_behavior_macro

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "typing_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#define QUEUE_LEN CONFIG_CONIC_TYPING_MACRO_QUEUE
#define HELD_MAX CONFIG_CONIC_TYPING_MACRO_MAX_HELD
#define FRAMES (CONIC_MACRO_CALL_DEPTH + 1)

struct macro_run {
    uint8_t macro;
    uint32_t position;
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
    uint8_t source;
#endif
};

struct frame {
    uint8_t macro;
    uint8_t step;
    uint16_t wait_ms;
    uint16_t tap_ms;
};

static struct macro_run queue[QUEUE_LEN];
static uint8_t q_head, q_count;

static struct macro_run cur;          /* the macro that is running (its trigger) */
static struct frame frames[FRAMES];   /* CALL stack, depth 0 = nothing running */
static uint8_t depth;

static struct zmk_behavior_binding held[HELD_MAX]; /* pressed by a macro, not released yet */
static uint8_t held_count;

static struct {
    bool active;
    struct zmk_behavior_binding binding;
    uint16_t wait_ms;
} tap_release; /* the release half of a TAP step */

static bool in_run;

/* Steps one run() may do without waiting; more yield one tick so a long macro of zero waits
 * (or CALL loops through empty steps) cannot hold the system workqueue */
#define STEPS_PER_RUN 32

static void run_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(run_work, run_cb);

static struct zmk_behavior_binding_event make_event(void) {
    return (struct zmk_behavior_binding_event){
        .position = cur.position,
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = cur.source,
#endif
    };
}

static bool same_binding(const struct zmk_behavior_binding *a, const struct zmk_behavior_binding *b) {
    return a->behavior_dev == b->behavior_dev && a->param1 == b->param1 && a->param2 == b->param2;
}

static bool press(const struct zmk_behavior_binding *b) {
    if (held_count >= HELD_MAX) {
        LOG_WRN("conic macro: more than %d keys held, step skipped", HELD_MAX);
        return false;
    }
    held[held_count++] = *b;
    struct zmk_behavior_binding copy = *b;
    conic_typing_invoke(&copy, make_event(), true);
    return true;
}

static void release(const struct zmk_behavior_binding *b) {
    for (int i = held_count - 1; i >= 0; i--) {
        if (same_binding(&held[i], b)) {
            held[i] = held[--held_count];
            break;
        }
    }
    struct zmk_behavior_binding copy = *b;
    conic_typing_invoke(&copy, make_event(), false);
}

static bool push_frame(uint8_t macro) {
    const uint8_t *d;
    if (depth >= FRAMES || macro >= CONIC_TABLE_MACRO_COUNT ||
        conic_typing_entry(CONIC_TABLE_MACRO, macro, &d) < CONIC_TABLE_MACRO_ENTRY_MIN) {
        return false;
    }
    frames[depth++] = (struct frame){
        .macro = macro,
        .step = 0,
        .wait_ms = conic_typing_rd16(d + CONIC_T_MACRO_WAIT_MS_OFF),
        .tap_ms = conic_typing_rd16(d + CONIC_T_MACRO_TAP_MS_OFF),
    };
    return true;
}

/* Release every key the macros still hold (a PRESS without its RELEASE) */
static void release_all_held(void) {
    while (held_count > 0) {
        struct zmk_behavior_binding b = held[held_count - 1];
        release(&b);
    }
}

/* Runs steps until one has to wait (then schedules run_work) or nothing is left. */
static void run(void) {
    if (in_run) {
        return; /* a step pressed a macro key: it is queued and runs after this one */
    }
    in_run = true;
    uint16_t steps = 0;
    while (true) {
        if (++steps > STEPS_PER_RUN) {
            k_work_schedule(&run_work, K_TICKS(1));
            break;
        }
        uint32_t wait = 0;
        if (tap_release.active) {
            tap_release.active = false;
            release(&tap_release.binding);
            wait = tap_release.wait_ms;
        } else if (depth == 0) {
            if (q_count == 0) {
                break;
            }
            cur = queue[q_head];
            q_head = (q_head + 1) % QUEUE_LEN;
            q_count--;
            push_frame(cur.macro);
            continue;
        } else {
            struct frame *f = &frames[depth - 1];
            const uint8_t *d;
            int len = conic_typing_entry(CONIC_TABLE_MACRO, f->macro, &d);
            if (len < CONIC_TABLE_MACRO_ENTRY_MIN || f->step >= d[CONIC_T_MACRO_STEP_COUNT_OFF] ||
                CONIC_T_MACRO_STEPS_OFF + (f->step + 1) * CONIC_T_MACRO_STEPS_STRIDE > len) {
                depth--;
                if (depth == 0) {
                    /* the outermost macro ended: nothing it pressed stays down */
                    release_all_held();
                }
                continue;
            }
            const uint8_t *st = d + CONIC_T_MACRO_STEPS_OFF + f->step * CONIC_T_MACRO_STEPS_STRIDE;
            f->step++;
            uint8_t kind = st[CONIC_T_MACRO_STEPS_KIND_OFF];
            const uint8_t *bp = st + CONIC_T_MACRO_STEPS_BINDING_OFF;
            struct zmk_behavior_binding b;
            switch (kind) {
            case CONIC_MACRO_STEP_TAP:
                if (!conic_typing_binding(bp, &b) || !press(&b)) {
                    continue;
                }
                tap_release.active = true;
                tap_release.binding = b;
                tap_release.wait_ms = f->wait_ms;
                wait = f->tap_ms;
                break;
            case CONIC_MACRO_STEP_PRESS:
                if (!conic_typing_binding(bp, &b) || !press(&b)) {
                    continue;
                }
                wait = f->wait_ms;
                break;
            case CONIC_MACRO_STEP_RELEASE:
                if (!conic_typing_binding(bp, &b)) {
                    continue;
                }
                release(&b);
                wait = f->wait_ms;
                break;
            case CONIC_MACRO_STEP_WAIT:
                /* the table check allows up to CONIC_MACRO_WAIT_MAX_MS; cut here as well */
                wait = MIN(conic_read_binding(bp).param1, (uint32_t)CONIC_MACRO_WAIT_MAX_MS);
                break;
            case CONIC_MACRO_STEP_CALL: {
                /* the same reading as the core's check: all 32 bits of param1 < the table size */
                uint32_t target = conic_read_binding(bp).param1;
                if (target >= CONIC_TABLE_MACRO_COUNT || !push_frame((uint8_t)target)) {
                    LOG_WRN("conic macro %d: CALL %u skipped", f->macro, (unsigned)target);
                }
                continue;
            }
            default:
                continue;
            }
        }
        if (wait > 0) {
            k_work_schedule(&run_work, K_MSEC(wait));
            break;
        }
    }
    in_run = false;
}

static void run_cb(struct k_work *work) {
    ARG_UNUSED(work);
    run();
}

/* Stop the running macro and release every key it holds (table changed under it). */
static void abort_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (depth == 0 && !tap_release.active && held_count == 0) {
        return;
    }
    LOG_DBG("conic macro: table changed while running, stopping");
    k_work_cancel_delayable(&run_work);
    depth = 0;
    tap_release.active = false;
    release_all_held();
    run(); /* the next queued macro, if any */
}
static K_WORK_DEFINE(abort_work, abort_cb);

void conic_typing_macro_table_changed(uint16_t index) {
    for (int i = 0; i < depth; i++) {
        if (index == 0xFFFF || frames[i].macro == index) {
            k_work_submit(&abort_work);
            return;
        }
    }
}

static int on_macro_binding_pressed(struct zmk_behavior_binding *binding,
                                    struct zmk_behavior_binding_event event) {
    if (binding->param1 >= CONIC_TABLE_MACRO_COUNT || !conic_typing_ready()) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if (q_count >= QUEUE_LEN) {
        LOG_WRN("conic macro: queue full, macro %d dropped", binding->param1);
        return ZMK_BEHAVIOR_OPAQUE;
    }
    queue[(q_head + q_count) % QUEUE_LEN] = (struct macro_run){
        .macro = (uint8_t)binding->param1,
        .position = event.position,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = event.source,
#endif
    };
    q_count++;
    // like zmk_behavior_queue_add(): run now unless a wait is pending
    if (!k_work_delayable_is_pending(&run_work)) {
        run();
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_macro_binding_released(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
    return ZMK_BEHAVIOR_OPAQUE;
}

CONIC_TYPING_INDEX_METADATA(macro_metadata, "Macro", CONIC_TABLE_MACRO_COUNT)

static const struct behavior_driver_api behavior_macro_driver_api = {
    .binding_pressed = on_macro_binding_pressed,
    .binding_released = on_macro_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &macro_metadata, /* param1 = table 2 index */
#endif
};

#define MACRO_INST(n)                                                                              \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_macro_driver_api);

DT_INST_FOREACH_STATUS_OKAY(MACRO_INST)

#endif
