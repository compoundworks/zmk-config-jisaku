/*
 * Conic: the roller and the side wheel ("conic,behavior-encoder", sensor-bindings on every layer:
 * <&conic_enc 0 &conic_enc 1>).
 *
 * accept_data: the same rotation -> trigger conversion as ZMK's behavior_sensor_rotate_common.c
 *   (degrees from the EC11, triggers-per-rotation of the central's devicetree, a remainder per
 *   sensor and layer). ZMK calls accept_data for every layer that has a binding.
 * process (TRIGGER, only for the top active layer): posts the triggers to the system workqueue,
 *   where conic_encoder_input() (debounce, acceleration, invert, detents) and
 *   conic_encoder_binding() (table 9, empty layers fall through) decide what to tap.
 * Taps run from conic's own queue: press, wait tap-ms, release. A press is only taken from the
 *   queue together with its release (the release is never dropped). When the queue is full, new
 *   taps are dropped as whole pairs (ZMK's behavior queue can drop just the release, which leaves
 *   &msc scrolling forever).
 */

#define DT_DRV_COMPAT conic_behavior_encoder

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/virtual_key_position.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) && ZMK_KEYMAP_HAS_SENSORS

#define TAP_MS DT_INST_PROP(0, tap_ms)
#define TAP_QUEUE 64

static struct sensor_value remainder[ZMK_KEYMAP_SENSORS_LEN][ZMK_KEYMAP_LAYERS_LEN];
static int triggers[ZMK_KEYMAP_SENSORS_LEN][ZMK_KEYMAP_LAYERS_LEN];

static int enc_accept_data(struct zmk_behavior_binding *binding,
                           struct zmk_behavior_binding_event event,
                           const struct zmk_sensor_config *sensor_config, size_t channel_data_size,
                           const struct zmk_sensor_channel_data *channel_data) {
    ARG_UNUSED(binding);
    ARG_UNUSED(channel_data_size);
    int s = ZMK_SENSOR_POSITION_FROM_VIRTUAL_KEY_POSITION(event.position);
    if (s < 0 || s >= ZMK_KEYMAP_SENSORS_LEN || event.layer >= ZMK_KEYMAP_LAYERS_LEN) {
        return -EINVAL;
    }
    const struct sensor_value value = channel_data[0].value;
    int t;
    if (value.val1 == 0) {
        t = value.val2; /* ZMK's "old encoder behavior" special case */
    } else {
        struct sensor_value r = remainder[s][event.layer];
        r.val1 += value.val1;
        r.val2 += value.val2;
        /* (ZMK's condition here is always true; kept identical) */
        r.val1 += r.val2 / 1000000;
        r.val2 %= 1000000;
        int trigger_degrees = 360 / sensor_config->triggers_per_rotation;
        t = r.val1 / trigger_degrees;
        r.val1 %= trigger_degrees;
        remainder[s][event.layer] = r;
    }
    triggers[s][event.layer] = t;
    return 0;
}

static int enc_process(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event,
                       enum behavior_sensor_binding_process_mode mode) {
    int s = ZMK_SENSOR_POSITION_FROM_VIRTUAL_KEY_POSITION(event.position);
    if (s < 0 || s >= ZMK_KEYMAP_SENSORS_LEN || event.layer >= ZMK_KEYMAP_LAYERS_LEN) {
        return -EINVAL;
    }
    int t = triggers[s][event.layer];
    triggers[s][event.layer] = 0;
    if (mode != BEHAVIOR_SENSOR_BINDING_PROCESS_MODE_TRIGGER || t == 0) {
        return ZMK_BEHAVIOR_TRANSPARENT;
    }
    uint8_t enc = binding->param1 < CONIC_ENCODERS ? (uint8_t)binding->param1 : (uint8_t)s;
    struct conic_zmk_ev ev = {
        .type = CONIC_ZMK_EV_ENCODER,
        .a = enc,
        .c = (int8_t)CLAMP(t, -127, 127),
        .t = k_uptime_get_32(),
    };
    conic_zmk_post(&ev);
    conic_zmk_note_activity();
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api encoder_api = {
    .locality = BEHAVIOR_LOCALITY_CENTRAL,
    .sensor_binding_accept_data = enc_accept_data,
    .sensor_binding_process = enc_process,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &encoder_api);

/* ---------------------------------------------------------------- tap queue (workqueue) */

struct tap {
    struct zmk_behavior_binding binding;
    uint32_t position;
};

static struct tap taps[TAP_QUEUE];
static uint8_t tap_head, tap_count;
static struct tap current;
static bool current_down;
static uint32_t taps_dropped;

static void tap_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tap_work, tap_work_cb);

static struct zmk_behavior_binding_event tap_event(uint32_t position) {
    return (struct zmk_behavior_binding_event){
        .position = position,
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };
}

static void tap_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (current_down) {
        current_down = false;
        zmk_behavior_invoke_binding(&current.binding, tap_event(current.position), false);
    }
    if (tap_count == 0) {
        return;
    }
    current = taps[tap_head];
    tap_head = (tap_head + 1) % TAP_QUEUE;
    tap_count--;
    current_down = true;
    zmk_behavior_invoke_binding(&current.binding, tap_event(current.position), true);
    k_work_schedule(&tap_work, K_MSEC(TAP_MS));
}

static void tap_push(const struct zmk_behavior_binding *b, uint32_t position, uint8_t count) {
    for (uint8_t i = 0; i < count; i++) {
        if (tap_count == TAP_QUEUE) {
            taps_dropped += count - i;
            break;
        }
        taps[(tap_head + tap_count) % TAP_QUEUE] = (struct tap){.binding = *b, .position = position};
        tap_count++;
    }
    if (!current_down && !k_work_delayable_is_pending(&tap_work)) {
        k_work_schedule(&tap_work, K_NO_WAIT);
    }
}

void conic_zmk_encoder_handle(uint8_t encoder, int8_t steps, uint32_t t) {
    conic_encoder_out o = conic_encoder_input(&conic_zmk_core, encoder, steps, t);
    if (o.count == 0 || o.direction == 0) {
        return;
    }
    conic_binding b;
    if (!conic_encoder_binding(&conic_zmk_core, encoder, zmk_keymap_layer_state(), o.direction,
                               &b)) {
        return;
    }
    struct zmk_behavior_binding zb;
    if (!conic_zmk_binding_to_zmk(&b, &zb)) {
        return;
    }
    tap_push(&zb, ZMK_VIRTUAL_KEY_POSITION_SENSOR(encoder), o.count);
    if (taps_dropped) {
        conic_zmk_log(CONIC_LOG_LEVEL_WARN, "encoder taps dropped: %u", (unsigned)taps_dropped);
        taps_dropped = 0;
    }
}

#else

void conic_zmk_encoder_handle(uint8_t encoder, int8_t steps, uint32_t t) {
    ARG_UNUSED(encoder);
    ARG_UNUSED(steps);
    ARG_UNUSED(t);
}

#endif
