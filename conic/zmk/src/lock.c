/*
 * Conic: the lock for the conic commands = ZMK Studio's lock (README.md「ロック」).
 *
 *  - is_unlocked  -> zmk_studio_core_get_lock_state() == UNLOCKED
 *  - lock_touch   -> zmk_studio_core_reschedule_lock_timeout() (a conic command keeps the
 *                    lock open like a Studio request: CONFIG_ZMK_STUDIO_LOCK_IDLE_TIMEOUT_SEC)
 *  - zmk_studio_core_lock_state_changed -> conic_on_lock_changed() (system workqueue)
 *  - parameter security_lock = 0: ZMK Studio is kept unlocked as well (at boot, when the
 *    parameter changes, and whenever something locks it: idle timeout, Studio disconnect,
 *    Conic Link closed)
 *  - Conic Link port closed (DTR fell): conic_link_closed() and zmk_studio_core_lock(), the same
 *    direction as Studio's CONFIG_ZMK_STUDIO_LOCK_ON_DISCONNECT
 *
 * Without ZMK Studio locking (right_log, native tests without Studio) is_unlocked stays NULL:
 * the core treats everything as unlocked (and HELLO does not report LOCKING).
 *
 * binding_validate -> zmk_behavior_validate_binding() (the check ZMK Studio uses for its
 * keymap writes), for KM_SET and every binding in the conic tables.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>

#include <conic/conic_zmk.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define CONIC_STUDIO_LOCK (IS_ENABLED(CONFIG_ZMK_STUDIO_LOCKING) && IS_ENABLED(CONFIG_ZMK_STUDIO_RPC))

static atomic_t lock_changed;
static atomic_t link_closed;

#if CONIC_STUDIO_LOCK
#include <zmk/studio/core.h>

static bool studio_unlocked(void) {
    return zmk_studio_core_get_lock_state() == ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED;
}

static bool hal_is_unlocked(void *ctx) {
    ARG_UNUSED(ctx);
    return studio_unlocked();
}

static void hal_lock_touch(void *ctx) {
    ARG_UNUSED(ctx);
    zmk_studio_core_reschedule_lock_timeout();
}

/* security_lock = 0: the lock is not used, keep ZMK Studio open too */
static void keep_open_if_off(void) {
    if (conic_zmk_ready() && conic_param(&conic_zmk_core, CONIC_PID_SYSTEM_SECURITY_LOCK) == 0 &&
        !studio_unlocked()) {
        zmk_studio_core_unlock();
    }
}

static int lock_listener(const zmk_event_t *eh) {
    if (as_zmk_studio_core_lock_state_changed(eh) != NULL) {
        /* may be raised on the Studio RPC thread (disconnect): handle on the system workqueue */
        atomic_set(&lock_changed, 1);
        conic_zmk_kick();
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_lock, lock_listener);
ZMK_SUBSCRIPTION(conic_lock, zmk_studio_core_lock_state_changed);
#endif /* CONIC_STUDIO_LOCK */

static int hal_binding_validate(void *ctx, const conic_binding *b) {
    ARG_UNUSED(ctx);
    struct zmk_behavior_binding zb;
    if (!conic_zmk_binding_to_zmk(b, &zb)) {
        return -CONIC_ST_NOT_FOUND;
    }
    int err = zmk_behavior_validate_binding(&zb);
    if (err == -ENODEV) {
        /* the behavior exists (checked above) but has no parameter metadata (e.g. &conic_sl):
         * nothing to check the parameters against, accept as before */
        return 0;
    }
    return err < 0 ? -CONIC_ST_OUT_OF_RANGE : 0;
}

void conic_zmk_hal_lock_fill(conic_hal *hal) {
#if CONIC_STUDIO_LOCK
    hal->is_unlocked = hal_is_unlocked;
    hal->lock_touch = hal_lock_touch;
#endif
    hal->binding_validate = hal_binding_validate;
}

void conic_zmk_lock_boot(void) {
#if CONIC_STUDIO_LOCK
    keep_open_if_off();
#endif
}

void conic_zmk_lock_param_changed(int32_t value) {
    ARG_UNUSED(value);
#if CONIC_STUDIO_LOCK
    keep_open_if_off();
    atomic_set(&lock_changed, 1); /* EV_STATUS (flags bit 5) follows the parameter */
    conic_zmk_kick();
#endif
}

void conic_zmk_link_closed(void) {
    atomic_set(&link_closed, 1);
    conic_zmk_kick();
}

void conic_zmk_lock_on_sysq(void) {
    if (atomic_set(&link_closed, 0)) {
        conic_link_closed(&conic_zmk_core);
#if CONIC_STUDIO_LOCK
        zmk_studio_core_lock(); /* raises lock_state_changed -> handled below / next run */
#endif
    }
    if (atomic_set(&lock_changed, 0)) {
#if CONIC_STUDIO_LOCK
        keep_open_if_off();
#endif
        conic_on_lock_changed(&conic_zmk_core);
    }
}

/* link_uart.c: the Conic Link port was closed */
void conic_link_closed_hook(void) { conic_zmk_link_closed(); }
