/*
 * Conic: pointing.
 *
 * "conic,input-processor" (one devicetree node, #input-processor-cells = <1>, the cell is the
 * conic device: 0 trackball, 1 trackpad, 2 stick) replaces ZMK's scaler / transform / temp-layer /
 * per-layer overrides on each listener.
 *
 * Flow (see NOTES.md "ポインティングの出し方"):
 *   driver -> Zephyr input thread -> ZMK input listener -> this processor:
 *     REL X/Y/WHEEL/HWHEEL are added to a per-device frame and STOPPED (the listener sends
 *     nothing for them). On any event with sync=1 the frame is handed to the system workqueue.
 *     Buttons (trackpad taps) pass through untouched.
 *   system workqueue -> conic_pointing_input / conic_pointing_scroll_input / conic_stick_input
 *     -> the result is reported on a virtual input device ("conic,virtual-pointer") that has
 *     its own ZMK input listener without processors -> ZMK sends the HID mouse report as before.
 *   Direction keys (KEYS mode) run the bindings of table 8 with zmk_behavior_invoke_binding().
 * Before the core is ready (first ~100 ms after boot) the processor passes events through.
 */

#define DT_DRV_COMPAT conic_input_processor

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>

#include <drivers/behavior.h>
#include <drivers/input_processor.h>
#include <zmk/behavior.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/virtual_key_position.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#define VPTR_NODE DT_INST_PHANDLE(0, output_device)
#define STICK_GATE_MV DT_INST_PROP(0, stick_gate_mv)
#define STICK_FRAMES 8
#define STICK_IDLE_MS 150 /* driver reports every 50 ms while the stick is outside the gate */

static const struct device *const vptr = DEVICE_DT_GET(VPTR_NODE);

struct frame {
    int32_t x, y, wheel, hwheel;
    bool has_xy, has_scroll;
};

/* input thread only */
static struct frame building[CONIC_POINTER_DEVICES];

/* shared with the workqueue (lock) */
static struct k_spinlock lock;
static struct frame pending[2];
static struct {
    int16_t x, y;
} stick_q[STICK_FRAMES];
static uint8_t stick_head, stick_count;
static uint32_t stick_dropped;

static int16_t clamp16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }

static void flush_frame(uint8_t dev) {
    struct frame *f = &building[dev];
    if (!f->has_xy && !f->has_scroll) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    if (dev == CONIC_DEV_STICK) {
        if (f->has_xy) {
            if (stick_count == STICK_FRAMES) {
                stick_head = (stick_head + 1) % STICK_FRAMES; /* keep the newest */
                stick_count--;
                stick_dropped++;
            }
            uint8_t at = (stick_head + stick_count) % STICK_FRAMES;
            stick_q[at].x = clamp16(f->x);
            stick_q[at].y = clamp16(f->y);
            stick_count++;
        }
    } else {
        struct frame *p = &pending[dev];
        p->x += f->x;
        p->y += f->y;
        p->wheel += f->wheel;
        p->hwheel += f->hwheel;
        p->has_xy |= f->has_xy;
        p->has_scroll |= f->has_scroll;
    }
    k_spin_unlock(&lock, key);
    memset(f, 0, sizeof(*f));
    conic_zmk_kick();
}

static int conic_ip_handle_event(const struct device *dev, struct input_event *event,
                                 uint32_t param1, uint32_t param2,
                                 struct zmk_input_processor_state *state) {
    ARG_UNUSED(dev);
    ARG_UNUSED(param2);
    ARG_UNUSED(state);
    if (param1 >= CONIC_POINTER_DEVICES || !conic_zmk_ready()) {
        return ZMK_INPUT_PROC_CONTINUE;
    }
    uint8_t d = (uint8_t)param1;
    struct frame *f = &building[d];
    int ret = ZMK_INPUT_PROC_CONTINUE;
    if (event->type == INPUT_EV_REL) {
        switch (event->code) {
        case INPUT_REL_X:
            f->x += event->value;
            f->has_xy = true;
            ret = ZMK_INPUT_PROC_STOP;
            break;
        case INPUT_REL_Y:
            f->y += event->value;
            f->has_xy = true;
            ret = ZMK_INPUT_PROC_STOP;
            break;
        case INPUT_REL_WHEEL:
            f->wheel += event->value;
            f->has_scroll = true;
            ret = ZMK_INPUT_PROC_STOP;
            break;
        case INPUT_REL_HWHEEL:
            f->hwheel += event->value;
            f->has_scroll = true;
            ret = ZMK_INPUT_PROC_STOP;
            break;
        default:
            break;
        }
    }
    if (event->sync) {
        flush_frame(d);
    }
    return ret;
}

static const struct zmk_input_processor_driver_api conic_ip_api = {
    .handle_event = conic_ip_handle_event,
};

DEVICE_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                      &conic_ip_api);

/* The virtual device the results are reported on (no driver API; input_report only needs it). */
DEVICE_DT_DEFINE(VPTR_NODE, NULL, NULL, NULL, NULL, POST_KERNEL,
                 CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, NULL);

/* ---------------------------------------------------------------- output (workqueue) */

static void report_rel(const conic_pointing_out *o) {
    uint16_t codes[4];
    int16_t vals[4];
    int n = 0;
    if (o->dx) {
        codes[n] = INPUT_REL_X;
        vals[n++] = o->dx;
    }
    if (o->dy) {
        codes[n] = INPUT_REL_Y;
        vals[n++] = o->dy;
    }
    if (o->wheel) {
        codes[n] = INPUT_REL_WHEEL;
        vals[n++] = o->wheel;
    }
    if (o->hwheel) {
        codes[n] = INPUT_REL_HWHEEL;
        vals[n++] = o->hwheel;
    }
    for (int i = 0; i < n; i++) {
        /* the input queue holds 16 events; wait briefly rather than lose the sync event */
        int err = input_report(vptr, INPUT_EV_REL, codes[i], vals[i], i == n - 1, K_MSEC(10));
        if (err) {
            LOG_WRN("conic: input_report failed (%d)", err);
        }
    }
}

struct held_key {
    bool valid;
    struct zmk_behavior_binding binding;
    struct zmk_behavior_binding_event event;
};

static struct held_key held[CONIC_POINTER_DEVICES][8];

static void key_event(uint8_t dev, uint8_t dir, bool pressed) {
    if (dir > 7) {
        return;
    }
    struct held_key *h = &held[dev][dir];
    if (!pressed) {
        if (h->valid) {
            h->valid = false;
            h->event.timestamp = k_uptime_get();
            zmk_behavior_invoke_binding(&h->binding, h->event, false);
        }
        return;
    }
    if (h->valid) {
        return; /* already down */
    }
    uint8_t ids[CONIC_LAYER_CAPACITY];
    uint8_t n = conic_layers_top_down(&conic_zmk_core, zmk_keymap_layer_state(), ids);
    for (uint8_t i = 0; i < n; i++) {
        conic_binding b;
        if (!conic_stick_key_binding(&conic_zmk_core, ids[i], dir, &b)) {
            continue;
        }
        if (!conic_zmk_binding_to_zmk(&b, &h->binding)) {
            return;
        }
        h->event = (struct zmk_behavior_binding_event){
            .layer = ids[i],
            .position = ZMK_VIRTUAL_KEY_POSITION_BEHAVIOR_INPUT_PROCESSOR(dev, dir),
            .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
            .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
        };
        h->valid = true;
        zmk_behavior_invoke_binding(&h->binding, h->event, true);
        return;
    }
}

void conic_zmk_pointing_release_keys(void) {
    for (uint8_t d = 0; d < CONIC_POINTER_DEVICES; d++) {
        for (uint8_t dir = 0; dir < 8; dir++) {
            key_event(d, dir, false);
        }
    }
    /* the core still thinks the stick's direction keys are held: forget them so that a stick
     * still pushed presses its keys again (on the new layer) at the next sample */
    if (conic_zmk_ready() && conic_zmk_on_sysq()) {
        conic_stick_keys_forget(&conic_zmk_core);
    }
}

void conic_zmk_pointing_emit(uint8_t dev, const conic_pointing_out *o) {
    if (dev >= CONIC_POINTER_DEVICES) {
        return;
    }
    report_rel(o);
    for (uint8_t i = 0; i < o->key_count && i < CONIC_OUT_MAX_KEYS; i++) {
        key_event(dev, o->keys[i].dir, o->keys[i].pressed);
    }
}

/* ---------------------------------------------------------------- stick idle */

static bool stick_last_nonzero;

static void stick_feed(int16_t x, int16_t y) {
    static conic_pointing_out out;
    conic_stick_input(&conic_zmk_core, x, y, k_uptime_get_32(), zmk_keymap_layer_state(), &out);
    conic_zmk_pointing_emit(CONIC_DEV_STICK, &out);
    stick_last_nonzero = x != 0 || y != 0;
}

static void stick_idle_cb(struct k_work *work) {
    ARG_UNUSED(work);
    /* The left driver stops reporting inside the gate (mv-deadzone): tell the core "centred"
     * once, so a held direction key is released and the core sees the stick at rest. */
    if (conic_zmk_ready() && stick_last_nonzero) {
        stick_feed(0, 0);
        conic_zmk_schedule_tick();
    }
}

static K_WORK_DELAYABLE_DEFINE(stick_idle_work, stick_idle_cb);

/* Undo the driver's deadzone: the driver sends sign(v) * (|v| - gate) for |v| > gate. */
static int16_t ungate(int16_t v) {
    if (v > 0) {
        return clamp16((int32_t)v + STICK_GATE_MV);
    }
    if (v < 0) {
        return clamp16((int32_t)v - STICK_GATE_MV);
    }
    return 0;
}

void conic_zmk_input_drain(void) {
    struct frame p[2];
    int16_t sx[STICK_FRAMES], sy[STICK_FRAMES];
    uint8_t sn = 0;
    uint32_t sdrop;

    k_spinlock_key_t key = k_spin_lock(&lock);
    memcpy(p, pending, sizeof(p));
    memset(pending, 0, sizeof(pending));
    while (stick_count) {
        sx[sn] = stick_q[stick_head].x;
        sy[sn] = stick_q[stick_head].y;
        sn++;
        stick_head = (stick_head + 1) % STICK_FRAMES;
        stick_count--;
    }
    sdrop = stick_dropped;
    stick_dropped = 0;
    k_spin_unlock(&lock, key);

    static conic_pointing_out out;
    uint32_t now = k_uptime_get_32();
    uint32_t ls = zmk_keymap_layer_state();
    for (uint8_t d = 0; d < 2; d++) {
        if (p[d].has_xy) {
            conic_pointing_input(&conic_zmk_core, d, clamp16(p[d].x), clamp16(p[d].y), now, ls,
                                 &out);
            conic_zmk_pointing_emit(d, &out);
        }
        if (p[d].has_scroll) {
            conic_pointing_scroll_input(&conic_zmk_core, d, clamp16(p[d].wheel),
                                        clamp16(p[d].hwheel), now, &out);
            conic_zmk_pointing_emit(d, &out);
        }
    }
    for (uint8_t i = 0; i < sn; i++) {
        stick_feed(ungate(sx[i]), ungate(sy[i]));
    }
    if (sn) {
        k_work_reschedule(&stick_idle_work, K_MSEC(STICK_IDLE_MS));
    }
    if (sdrop) {
        conic_zmk_log(CONIC_LOG_LEVEL_WARN, "stick frames dropped: %u", (unsigned)sdrop);
    }
}

/* ---------------------------------------------------------------- CPI (PMW3610) */

#if DT_HAS_COMPAT_STATUS_OKAY(pixart_pmw3610)
/* enum pmw3610_attribute in zmk-pmw3610-driver/src/pmw3610.h (not on the include path):
 * PMW3610_ATTR_CPI is its first value. */
#define CONIC_PMW3610_ATTR_CPI 0
static const struct device *const ball = DEVICE_DT_GET_ONE(pixart_pmw3610);
#endif

#if DT_HAS_COMPAT_STATUS_OKAY(pixart_pmw3610)
/* start from the devicetree value so that the default (same value) never touches the sensor */
static int32_t cpi_wanted = DT_PROP(DT_INST(0, pixart_pmw3610), cpi);
#else
static int32_t cpi_wanted;
#endif
static uint8_t cpi_tries;

static void cpi_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(cpi_work, cpi_work_cb);

static void cpi_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
#if DT_HAS_COMPAT_STATUS_OKAY(pixart_pmw3610)
    struct sensor_value v = {.val1 = cpi_wanted, .val2 = 0};
    int err = sensor_attr_set(ball, SENSOR_CHAN_ALL, CONIC_PMW3610_ATTR_CPI, &v);
    if (err == -EBUSY && ++cpi_tries < 20) {
        /* the driver initialises asynchronously after boot */
        k_work_schedule(&cpi_work, K_MSEC(250));
        return;
    }
    if (err) {
        conic_zmk_log(CONIC_LOG_LEVEL_WARN, "CPI %d not applied (%d)", (int)cpi_wanted, err);
    } else {
        LOG_INF("conic: trackball CPI %d", (int)cpi_wanted);
    }
#endif
}

void conic_zmk_pointing_apply_cpi(int32_t cpi) {
    if (cpi == cpi_wanted) {
        return;
    }
    cpi_wanted = cpi;
    cpi_tries = 0;
    k_work_reschedule(&cpi_work, K_NO_WAIT);
}

#else /* no conic,input-processor node */

void conic_zmk_input_drain(void) {}
void conic_zmk_pointing_emit(uint8_t dev, const conic_pointing_out *out) {
    ARG_UNUSED(dev);
    ARG_UNUSED(out);
}
void conic_zmk_pointing_release_keys(void) {}
void conic_zmk_pointing_apply_cpi(int32_t cpi) { ARG_UNUSED(cpi); }

#endif
