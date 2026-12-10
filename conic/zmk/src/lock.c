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
 *  - a Conic Link closed (USB: DTR fell; Bluetooth: Notify off / disconnected / another app took
 *    over): conic_link_closed_on(link) and zmk_studio_core_lock(), the same
 *    direction as Studio's CONFIG_ZMK_STUDIO_LOCK_ON_DISCONNECT (polled once a second: shorter
 *    open/close cycles are missed, HELLO below is the main path)
 *  - lock_close (the core calls it on HELLO) -> zmk_studio_core_lock()
 *  - security_lock 0 -> 1: zmk_studio_core_lock() right away. 1 -> 0 never opens ZMK Studio by
 *    itself (a DISCARD while locked must not open it); only the boot load and a later lock event
 *    re-open it while the parameter is 0.
 *  - no &studio_unlock anywhere in the keymap: the lock is not used (is_unlocked = true, the
 *    parameter keeps its value, ZMK Studio is left as it is, conic_set_lock_unavailable()). Checked at boot, after the conic
 *    keymap/layer commands and on every ZMK Studio lock event (Studio's own keymap edits).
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
#include <zmk/keymap.h>
#include <zmk/matrix.h>

#include <string.h>

#include <conic/conic_zmk.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define CONIC_STUDIO_LOCK (IS_ENABLED(CONFIG_ZMK_STUDIO_LOCKING) && IS_ENABLED(CONFIG_ZMK_STUDIO_RPC))

static atomic_t lock_changed;   /* conic_on_lock_changed() on the system workqueue */
static atomic_t link_closed; /* bit per CONIC_LINK_* */

#if CONIC_STUDIO_LOCK
#include <zmk/studio/core.h>

static bool studio_unlocked(void) {
    return zmk_studio_core_get_lock_state() == ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED;
}

static atomic_t studio_changed;                    /* ZMK Studio's lock state changed */
static atomic_t keymap_dirty = ATOMIC_INIT(1);     /* look for &studio_unlock again */

#define CONIC_HAS_UNLOCK_KEY DT_HAS_COMPAT_STATUS_OKAY(zmk_behavior_studio_unlock)

/* false = no &studio_unlock in the keymap: nobody could open the lock, so it is not used */
static bool has_unlock_key = true;

#if CONIC_HAS_UNLOCK_KEY
static bool scan_unlock_key(void) {
    const char *name = DEVICE_DT_GET(DT_INST(0, zmk_behavior_studio_unlock))->name;
    for (int i = 0; i < ZMK_KEYMAP_LAYERS_LEN; i++) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(i);
        if (id == ZMK_KEYMAP_LAYER_ID_INVAL) {
            continue;
        }
        for (int pos = 0; pos < ZMK_KEYMAP_LEN; pos++) {
            const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(id, pos);
            if (b != NULL && b->behavior_dev != NULL && strcmp(b->behavior_dev, name) == 0) {
                return true;
            }
        }
    }
    return false;
}
#else
static bool scan_unlock_key(void) { return false; }
#endif

static void recheck_unlock_key(void) {
    bool found = scan_unlock_key();
    if (found != has_unlock_key) {
        has_unlock_key = found;
        if (found) {
            LOG_INF("conic lock: &studio_unlock is in the keymap, the lock is used again");
        } else {
            LOG_WRN("conic lock: no &studio_unlock in the keymap, the lock is not used "
                    "(security_lock %d kept)",
                    conic_zmk_ready() ? (int)conic_param(&conic_zmk_core, CONIC_PID_SYSTEM_SECURITY_LOCK) : -1);
        }
        atomic_set(&lock_changed, 1);
    }
}

static bool hal_is_unlocked(void *ctx) {
    ARG_UNUSED(ctx);
    return !has_unlock_key || studio_unlocked();
}

static void hal_lock_close(void *ctx) {
    ARG_UNUSED(ctx);
    recheck_unlock_key(); /* HELLO: also catches keymap edits no event told us about */
    zmk_studio_core_lock();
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

/* An absolute limit (README「ロック」is the core's side): every ZMK Studio request, even a lock
 * state read, pushes Studio's own 10 minutes on (zmk/app/src/studio/rpc.c handle_request), so a
 * program that keeps asking could keep it open for ever. CONFIG_CONIC_LOCK_MAX_UNLOCKED_S after it
 * opened, it closes whatever came in between (security_lock = 0 opens it again, as after a timeout). */
static void max_unlocked_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (studio_unlocked()) {
        LOG_INF("conic lock: open for %d s, closing", CONFIG_CONIC_LOCK_MAX_UNLOCKED_S);
        zmk_studio_core_lock();
    }
}
static K_WORK_DELAYABLE_DEFINE(max_unlocked_work, max_unlocked_cb);

static int lock_listener(const zmk_event_t *eh) {
    const struct zmk_studio_core_lock_state_changed *ev = as_zmk_studio_core_lock_state_changed(eh);
    if (ev != NULL) {
        /* the event is raised once per change: UNLOCKED = it just opened */
        if (ev->state == ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
            k_work_reschedule(&max_unlocked_work, K_SECONDS(CONFIG_CONIC_LOCK_MAX_UNLOCKED_S));
        } else {
            k_work_cancel_delayable(&max_unlocked_work);
        }
        /* may be raised on the Studio RPC thread (disconnect): handle on the system workqueue.
         * Studio's own keymap edits are seen here too (they happen while it is unlocked) */
        atomic_set(&studio_changed, 1);
        atomic_set(&keymap_dirty, 1);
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
    hal->lock_close = hal_lock_close;
#endif
    hal->binding_validate = hal_binding_validate;
}

void conic_zmk_lock_boot(void) {
#if CONIC_STUDIO_LOCK
    /* after the storage load: a stored 0 opens ZMK Studio (the one exception to "0 never opens") */
    recheck_unlock_key();
    keep_open_if_off();
#endif
}

void conic_zmk_lock_param_changed(int32_t value) {
#if CONIC_STUDIO_LOCK
    if (value != 0) {
        /* 0 -> 1 (the only change to non-zero): close at once, do not wait for a port close */
        zmk_studio_core_lock();
    }
    /* value 0: do not open ZMK Studio here. When it is unlocked it stays so; when it is locked
     * (a DISCARD while locked) it stays locked */
    atomic_set(&lock_changed, 1); /* EV_STATUS (flags bit 5) follows the parameter */
    conic_zmk_kick();
#else
    ARG_UNUSED(value);
#endif
}

void conic_zmk_lock_keymap_changed(void) {
#if CONIC_STUDIO_LOCK
    atomic_set(&keymap_dirty, 1);
    conic_zmk_kick();
#endif
}

void conic_zmk_link_closed_on(uint8_t link) {
    if (link < CONIC_LINK_COUNT) {
        atomic_or(&link_closed, BIT(link));
        conic_zmk_kick();
    }
}

void conic_zmk_link_closed(void) { conic_zmk_link_closed_on(CONIC_LINK_USB); }

void conic_zmk_lock_close_now(void) {
#if CONIC_STUDIO_LOCK
    /* ZMK Studio itself calls this from its RPC thread (rpc.c refresh_selected_transport) and the
     * system workqueue (idle timeout); the listeners only set flags (ours) or encode a notification
     * under Studio's transport mutex, held only while a reply is encoded */
    zmk_studio_core_lock();
#endif
}

void conic_zmk_lock_on_sysq(void) {
    atomic_val_t closed = atomic_set(&link_closed, 0);
    if (closed) {
        for (uint8_t link = 0; link < CONIC_LINK_COUNT; link++) {
            if (closed & BIT(link)) {
                conic_link_closed_on(&conic_zmk_core, link);
            }
        }
#if CONIC_STUDIO_LOCK
        /* USB port closed or Bluetooth app gone: the lock does not stay open behind it.
         * conic_link_closed_on() itself does not lock (it only resets that link) */
        zmk_studio_core_lock(); /* raises lock_state_changed -> handled below / next run */
#endif
    }
#if CONIC_STUDIO_LOCK
    if (atomic_set(&keymap_dirty, 0)) {
        recheck_unlock_key();
    }
    if (atomic_set(&studio_changed, 0)) {
        keep_open_if_off(); /* security_lock = 0: something closed it (timeout, disconnect, port) */
        atomic_set(&lock_changed, 1);
    }
#endif
    if (atomic_set(&lock_changed, 0)) {
#if CONIC_STUDIO_LOCK
        /* STATUS flags bit 7 (EV_STATUS when it changes) */
        conic_set_lock_unavailable(&conic_zmk_core, !has_unlock_key);
#endif
        conic_on_lock_changed(&conic_zmk_core);
    }
}

/* link_uart.c: the Conic Link port was closed */
void conic_link_closed_hook(void) { conic_zmk_link_closed(); }
