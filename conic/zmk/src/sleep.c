/*
 * Conic: sleep after a run-time timeout (both halves).
 *
 * ZMK's CONFIG_ZMK_IDLE_SLEEP_TIMEOUT is a compile-time constant (activity.c MAX_SLEEP_MS). Conic
 * counts the time since the last activity itself (the same sources as activity.c: key positions,
 * sensor events, every input event) and, when the timeout passes and USB power is absent, runs the
 * same steps as activity.c: raise zmk_activity_state_changed(SLEEP), zmk_pm_suspend_devices(),
 * sys_poweroff(). ZMK's own constant is set very large in the shield .conf so only conic decides.
 *
 * Timeout: right = conic parameter system_sleep_timeout_min (0 = never).
 *          left  = the value the right half sends with the "conic_sl" behavior (stored in the left
 *                  half's settings "conic/l_sleep"), CONFIG_CONIC_SLEEP_DEFAULT_MIN until then.
 */

#include <zephyr/init.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/poweroff.h>

#include <drivers/behavior.h>
#include <zmk/activity.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/sensor_event.h>
#include <zmk/pm.h>
#include <zmk/usb.h>

#if IS_ENABLED(CONFIG_CONIC_CORE)
#include <zmk/split/central.h>
#endif

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

static atomic_t last_activity;

void conic_zmk_note_activity(void) { atomic_set(&last_activity, (atomic_val_t)k_uptime_get_32()); }

static int activity_listener(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    conic_zmk_note_activity();
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_activity, activity_listener);
ZMK_SUBSCRIPTION(conic_activity, zmk_position_state_changed);
ZMK_SUBSCRIPTION(conic_activity, zmk_sensor_event);

#if IS_ENABLED(CONFIG_ZMK_POINTING)
static void activity_input_cb(struct input_event *ev) {
    ARG_UNUSED(ev);
    conic_zmk_note_activity();
}
INPUT_CALLBACK_DEFINE(NULL, activity_input_cb);
#endif

#if IS_ENABLED(CONFIG_CONIC_CORE)

uint32_t conic_zmk_sleep_timeout_ms(void) {
    if (!conic_zmk_ready()) {
        return 0;
    }
    int32_t min = conic_param(&conic_zmk_core, CONIC_PID_SYSTEM_SLEEP_TIMEOUT_MIN);
    return min > 0 ? (uint32_t)min * 60000u : 0;
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT)
/* Send the timeout to the left half: run "conic_sl" there with param1 = minutes. */
void conic_zmk_send_left_sleep(void) {
    if (!conic_zmk_left_connected()) {
        return;
    }
    struct zmk_behavior_binding binding = {
        .behavior_dev = "conic_sl",
        .param1 = (uint32_t)conic_param(&conic_zmk_core, CONIC_PID_SYSTEM_SLEEP_TIMEOUT_MIN),
    };
    struct zmk_behavior_binding_event event = {.timestamp = k_uptime_get(), .source = 0};
    int err = zmk_split_central_invoke_behavior(0, &binding, event, true);
    LOG_DBG("conic: sleep timeout %u min -> left (%d)", binding.param1, err);
}
#endif

#else /* peripheral */

static atomic_t left_sleep_min = ATOMIC_INIT(CONFIG_CONIC_SLEEP_DEFAULT_MIN);

uint32_t conic_zmk_sleep_timeout_ms(void) {
    atomic_val_t min = atomic_get(&left_sleep_min);
    return min > 0 ? (uint32_t)min * 60000u : 0;
}

static int l_sleep_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (settings_name_steq(name, "l_sleep", NULL)) {
        uint16_t v;
        if (len == sizeof(v) && read_cb(cb_arg, &v, sizeof(v)) == sizeof(v) && v <= 240) {
            atomic_set(&left_sleep_min, v);
        }
    }
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(conic_left, "conic", NULL, l_sleep_set, NULL, NULL);

static void save_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    uint16_t v = (uint16_t)atomic_get(&left_sleep_min);
    settings_save_one("conic/l_sleep", &v, sizeof(v));
}
static K_WORK_DELAYABLE_DEFINE(save_work, save_work_cb);

void conic_zmk_left_set_sleep(uint32_t min) {
    if (min > 240 || (uint32_t)atomic_get(&left_sleep_min) == min) {
        return;
    }
    atomic_set(&left_sleep_min, (atomic_val_t)min);
    /* write once things settle (the right half sends it again on every connection) */
    k_work_reschedule(&save_work, K_SECONDS(5));
}

#endif /* CONFIG_CONIC_CORE */

void conic_zmk_sleep_check(void) {
#if IS_ENABLED(CONFIG_ZMK_SLEEP)
    uint32_t timeout = conic_zmk_sleep_timeout_ms();
    if (timeout == 0) {
        return;
    }
    uint32_t idle = k_uptime_get_32() - (uint32_t)atomic_get(&last_activity);
    if (idle <= timeout || zmk_usb_is_powered()) {
        return;
    }
    LOG_INF("conic: no activity for %u ms, going to sleep", idle);
    /* activity.c activity_work_handler(): set_state(SLEEP) raises this event */
    raise_zmk_activity_state_changed(
        (struct zmk_activity_state_changed){.state = ZMK_ACTIVITY_SLEEP});
    if (zmk_pm_suspend_devices() < 0) {
        LOG_ERR("conic: failed to suspend all the devices");
        zmk_pm_resume_devices();
        conic_zmk_note_activity();
        return;
    }
    sys_poweroff();
#endif
}

#if !IS_ENABLED(CONFIG_CONIC_CORE)
/* The right half has its 1s timer in core_glue.c; the left half needs its own. */
static void sleep_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    conic_zmk_sleep_check();
}
static K_WORK_DEFINE(sleep_work, sleep_work_cb);
static void sleep_timer_cb(struct k_timer *t) { k_work_submit(&sleep_work); }
static K_TIMER_DEFINE(sleep_timer, sleep_timer_cb, NULL);
#endif

static int conic_sleep_init(void) {
    conic_zmk_note_activity();
#if !IS_ENABLED(CONFIG_CONIC_CORE)
    k_timer_start(&sleep_timer, K_SECONDS(1), K_SECONDS(1));
#endif
    return 0;
}

SYS_INIT(conic_sleep_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
