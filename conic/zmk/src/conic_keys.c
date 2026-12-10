/*
 * Conic: key-event listener.
 *
 * This file must be the FIRST conic source added to the `app` target (see CMakeLists.txt),
 * so that its subscription to zmk_position_state_changed lands in `.event_subscription`
 * before ZMK's behavior_hold_tap / combo / keymap subscriptions. See NOTES.md (check A).
 *
 * Always ZMK_EV_EVENT_BUBBLE (stage 2, first half): with CONFIG_CONIC_CORE each press / release is
 * posted to the conic core (conic_on_key: auto-mouse layer, EV_KEY notifications) with the class
 * of the binding the press resolves to (mouse / modifier / layer / other). The class is kept per
 * position at press time, so the release has the same class even after a layer change.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>

#include <conic/conic_zmk.h>

#if IS_ENABLED(CONFIG_CONIC_CORE)
#include <zmk/matrix.h>
#include "conic_zmk_internal.h"

static uint8_t press_class[ZMK_KEYMAP_LEN];
/* what this listener last counted per position: the conic combo (typing_combo.c, like ZMK's
 * combo.c) raises a key it held back again with ZMK_EVENT_RAISE, which starts at the first
 * listener (this one) - the same position, state and timestamp a second time. Counted twice, a
 * click key in a combo left mouse_held at 1 and the auto-mouse layer never left. */
static bool key_down[ZMK_KEYMAP_LEN];
static int64_t key_ts[ZMK_KEYMAP_LEN];

uint8_t conic_zmk_keys_mouse_held(void) {
    uint8_t n = 0;
    for (size_t i = 0; i < ZMK_KEYMAP_LEN; i++) {
        if (key_down[i] && press_class[i] == CONIC_KEY_CLASS_MOUSE && n < UINT8_MAX) {
            n++;
        }
    }
    return n;
}
#endif

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

static int conic_key_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

#if IS_ENABLED(CONFIG_CONIC_CORE)
    if (ev->position < ZMK_KEYMAP_LEN && ev->position <= UINT8_MAX) {
        if (key_down[ev->position] == ev->state && key_ts[ev->position] == ev->timestamp) {
            return ZMK_EV_EVENT_BUBBLE; /* the same event raised again (see key_down) */
        }
        key_down[ev->position] = ev->state;
        key_ts[ev->position] = ev->timestamp;
        if (ev->state) {
            press_class[ev->position] = conic_zmk_key_class(ev->position);
        }
        struct conic_zmk_ev cev = {
            .type = CONIC_ZMK_EV_KEY,
            .a = (uint8_t)ev->position,
            .b = ev->state ? 1 : 0,
            .c = (int8_t)press_class[ev->position],
            .t = (uint32_t)ev->timestamp,
        };
        conic_zmk_post(&cev);
    }
#endif
    /* Stage 2, second half: combos / hold-tap from the conic tables go here. */
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_keys, conic_key_listener);
ZMK_SUBSCRIPTION(conic_keys, zmk_position_state_changed);
