/*
 * Conic: key-event listener.
 *
 * This file must be the FIRST conic source added to the `app` target (see CMakeLists.txt),
 * so that its subscription to zmk_position_state_changed lands in `.event_subscription`
 * before ZMK's behavior_hold_tap / combo / keymap subscriptions. See NOTES.md (check A).
 *
 * Stage 1: pass-through only (always ZMK_EV_EVENT_BUBBLE).
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>

#include <conic/conic_zmk.h>

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

static int conic_key_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* Stage 2: hand the event to the conic core (combos / hold-tap tables) here. */
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_keys, conic_key_listener);
ZMK_SUBSCRIPTION(conic_keys, zmk_position_state_changed);
