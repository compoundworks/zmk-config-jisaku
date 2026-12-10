/*
 * Conic: shared declarations between the conic/zmk sources (not a public API).
 *
 * Threading rule (conic core README: one conic_core is used from one thread):
 * every call into the conic core happens on ZMK's system workqueue (k_sys_work_q).
 * Other threads (input thread, Conic Link thread, BT RX, ZMK low-priority queue, ZMK Studio's
 * RPC thread, main during settings_load) only post into queues and submit conic_zmk_kick().
 * The one exception is boot: conic_init() and the settings load run on main inside the settings
 * commit handler, before `conic_zmk_ready()` becomes true; nothing on the workqueue touches the
 * core until then.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/kernel.h>

#include <conic/conic.h>
#include <drivers/behavior.h>

extern conic_core conic_zmk_core;

bool conic_zmk_ready(void);
bool conic_zmk_on_sysq(void);
/* Ask the main work item (system workqueue) to run: drains the event queue, link bytes, pointing. */
void conic_zmk_kick(void);
/* Re-arm the 10ms tick if the core wants one (call after any core call that can start one). */
void conic_zmk_schedule_tick(void);
/* conic_log from the system workqueue (no-op before the core is ready) */
void conic_zmk_log(uint8_t level, const char *fmt, ...);

/* ---- events posted to the main work item ---- */
enum conic_zmk_ev_type {
    CONIC_ZMK_EV_KEY = 1,   /* a = position, b = pressed, c = key class */
    CONIC_ZMK_EV_LAYER,     /* layer state changed */
    CONIC_ZMK_EV_STATUS,    /* USB / BLE / output / battery changed */
    CONIC_ZMK_EV_MOD,       /* a = 0 aim / 1 boost, b = pressed */
    CONIC_ZMK_EV_ENCODER,   /* a = encoder, c = signed steps (triggers) */
};

struct conic_zmk_ev {
    uint8_t type;
    uint8_t a;
    uint8_t b;
    int8_t c;
    uint32_t t;
};

/* Safe from any thread except ISRs. Returns false when the queue was full (event dropped). */
bool conic_zmk_post(const struct conic_zmk_ev *ev);

/* AIM (which 0) / boost (1) pressed or released (behavior_pointer_mod.c, system workqueue) */
void conic_zmk_mod_update(uint8_t which, bool pressed);
/* Click keys (CONIC_KEY_CLASS_MOUSE) held now, as conic_keys.c saw them (recount after a drop) */
uint8_t conic_zmk_keys_mouse_held(void);

/* One stored entry by its settings name under "conic/" ("p/<id hex>", "t/<table>/<index>",
 * "ver") into the core, as at boot. 1 = taken, -1 = rejected, 0 = not a conic key. */
int conic_zmk_storage_put_named(const char *key, const uint8_t *data, size_t len);

/* ---- lock (lock.c): ZMK Studio's lock for the conic commands ---- */
void conic_zmk_hal_lock_fill(conic_hal *hal);
/* after the core started (security_lock = 0: keep ZMK Studio unlocked) */
void conic_zmk_lock_boot(void);
/* from the main work item: lock state changed / link closed, if flagged */
void conic_zmk_lock_on_sysq(void);
/* parameter security_lock changed (hal_device.c) */
void conic_zmk_lock_param_changed(int32_t value);
/* lock.c: the keymap or the layers changed (look for &studio_unlock again) */
void conic_zmk_lock_keymap_changed(void);
/* the Conic Link port was closed (DTR fell, link_uart.c, any thread) */
void conic_zmk_link_closed(void);
/* lock.c: that Conic Link (CONIC_LINK_USB / CONIC_LINK_BLE) closed; handled on the system workqueue */
void conic_zmk_link_closed_on(uint8_t link);
/* lock.c: close ZMK Studio's lock right now, from the calling thread (the Bluetooth RX thread when
 * the Bluetooth app changes), not later on the system workqueue */
void conic_zmk_lock_close_now(void);
/* core_glue.c, CONFIG_CONIC_TYPING_TEST only: bytes as if they came from USB */
void conic_zmk_test_rx(const uint8_t *data, size_t len);

/* link_ble_queue.c: Bluetooth link pieces that do not touch Bluetooth (tested natively) */
struct ring_buf;
int conic_ble_q_put(struct ring_buf *q, const uint8_t *data, size_t len); /* all or -ENOSPC */
size_t conic_ble_q_chunk(struct ring_buf *q, uint8_t *out, size_t max);  /* peek, not taken */
void conic_ble_q_consume(struct ring_buf *q, size_t n);
size_t conic_ble_chunk_max(uint16_t att_mtu, size_t cap);

/* link_ble.c (CONFIG_CONIC_LINK_BLE) */
int conic_link_ble_send_frame(const uint8_t *data, size_t len); /* queued; 0 / -ENOTCONN / -ENOSPC */
void conic_link_ble_drain_rx(void);
bool conic_link_ble_rx_pending(void);                          /* bytes or a cut to handle */                             /* system workqueue: bytes -> core */

/* ---- HAL pieces (hal_*.c) ---- */
void conic_zmk_hal_keymap_fill(conic_hal *hal);
void conic_zmk_hal_device_fill(conic_hal *hal);
void conic_zmk_hal_param_changed(void *ctx, uint16_t id, int32_t value);
void conic_zmk_hal_table_changed(void *ctx, uint8_t table, uint16_t index);
bool conic_zmk_left_connected(void);
/* Convert a conic binding (behavior = ZMK local id) to a ZMK binding. false if empty / unknown. */
bool conic_zmk_binding_to_zmk(const conic_binding *in, struct zmk_behavior_binding *out);
/* Key class (CONIC_KEY_CLASS_*) of the binding a press at `position` resolves to right now. */
uint8_t conic_zmk_key_class(uint32_t position);

/* ---- pointing (input_processor.c) ---- */
void conic_zmk_input_drain(void);
void conic_zmk_pointing_emit(uint8_t dev, const conic_pointing_out *out);
/* Release every direction key that pointing has pressed (layer change, disconnect). */
void conic_zmk_pointing_release_keys(void);
void conic_zmk_pointing_apply_cpi(int32_t cpi);

/* ---- trackpad (trackpad_iqs5xx.c): one / two finger taps on or off (pending until the next touch) */
void conic_zmk_trackpad_set_tap(bool on);

/* ---- encoders (behavior_encoder.c) ---- */
void conic_zmk_encoder_handle(uint8_t encoder, int8_t steps, uint32_t t);

/* ---- sleep (sleep.c) ---- */
#if IS_ENABLED(CONFIG_CONIC_SLEEP)
void conic_zmk_note_activity(void);
void conic_zmk_sleep_check(void);
uint32_t conic_zmk_sleep_timeout_ms(void);
#if IS_ENABLED(CONFIG_CONIC_CORE) && IS_ENABLED(CONFIG_ZMK_SPLIT)
void conic_zmk_send_left_sleep(void);
#else
static inline void conic_zmk_send_left_sleep(void) {}
#endif
#else
static inline void conic_zmk_note_activity(void) {}
static inline void conic_zmk_sleep_check(void) {}
static inline void conic_zmk_send_left_sleep(void) {}
#endif
