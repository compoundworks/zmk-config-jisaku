/*
 * Conic: the conic core on ZMK (right half / central).
 *
 * - one conic_core, always called on the system workqueue (see conic_zmk_internal.h)
 * - boot: a dynamic settings handler "conic"; its commit runs after ZMK's static handlers
 *   (behavior local ids, keymap), builds the board defaults with local ids, calls conic_init(),
 *   then reads every "conic/..." setting in one pass (settings_load_subtree_direct) into
 *   conic_storage_put()
 * - Conic Link bytes: handed from the link thread to the workqueue, the link thread waits
 * - a 10ms tick while conic_next_tick_ms() asks for it, and a 1s housekeeping timer
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <zmk/event_manager.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>
#if IS_ENABLED(CONFIG_ZMK_USB)
#include <zmk/events/usb_conn_state_changed.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/events/ble_active_profile_changed.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/events/battery_state_changed.h>
#endif

#include <conic/conic_zmk.h>

#include "board_defaults.h"
#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

conic_core conic_zmk_core;
static conic_hal hal;
static atomic_t core_ready;

bool conic_zmk_ready(void) { return atomic_get(&core_ready) != 0; }

bool conic_zmk_on_sysq(void) { return k_current_get() == k_work_queue_thread_get(&k_sys_work_q); }

/* ---------------------------------------------------------------- events */

K_MSGQ_DEFINE(conic_ev_q, sizeof(struct conic_zmk_ev), CONFIG_CONIC_EVENT_QUEUE_SIZE, 4);
static atomic_t ev_dropped;

static void main_work_cb(struct k_work *work);
static K_WORK_DEFINE(main_work, main_work_cb);

void conic_zmk_kick(void) { k_work_submit(&main_work); }

bool conic_zmk_post(const struct conic_zmk_ev *ev) {
    int err = k_msgq_put(&conic_ev_q, ev, K_NO_WAIT);
    if (err) {
        atomic_inc(&ev_dropped);
    }
    conic_zmk_kick();
    return err == 0;
}

/* ---------------------------------------------------------------- link rx (link thread -> workqueue) */

static const uint8_t *rx_data;
static size_t rx_len;
static K_SEM_DEFINE(rx_done, 0, 1);
static K_MUTEX_DEFINE(rx_lock);

#if IS_ENABLED(CONFIG_CONIC_LINK_USB)
/* Called on the Conic Link thread (link_uart.c). The buffer stays valid until we return. */
void conic_link_on_bytes(const uint8_t *data, size_t len) {
    k_mutex_lock(&rx_lock, K_FOREVER);
    rx_data = data;
    rx_len = len;
    conic_zmk_kick();
    k_sem_take(&rx_done, K_FOREVER);
    k_mutex_unlock(&rx_lock);
}
#endif

#if IS_ENABLED(CONFIG_CONIC_TYPING_TEST)
/* tests: bytes "from USB", handed over like conic_link_on_bytes() but without waiting */
static uint8_t test_rx_buf[CONIC_FRAME_MAX];
static bool test_rx;

void conic_zmk_test_rx(const uint8_t *data, size_t len) {
    len = MIN(len, sizeof(test_rx_buf));
    memcpy(test_rx_buf, data, len);
    test_rx = true;
    rx_len = len;
    rx_data = test_rx_buf;
    conic_zmk_kick();
}
#endif

static void drain_rx(void) {
    /* ZMK Studio can reorder layers without an event; refresh the copy before each request batch. */
    const uint8_t *d = rx_data;
    size_t n = rx_len;
    if (d != NULL) {
        rx_data = NULL;
        rx_len = 0;
        conic_on_layer_order_changed(&conic_zmk_core);
        conic_rx_from(&conic_zmk_core, CONIC_LINK_USB, d, n);
#if IS_ENABLED(CONFIG_CONIC_TYPING_TEST)
        if (test_rx) {
            test_rx = false;
        } else
#endif
        {
            k_sem_give(&rx_done);
        }
    }
#if IS_ENABLED(CONFIG_CONIC_LINK_BLE)
    if (conic_link_ble_rx_pending()) { /* only when requests came (not on every key press) */
        conic_on_layer_order_changed(&conic_zmk_core);
        conic_link_ble_drain_rx();
    }
#endif
}

/* ---------------------------------------------------------------- tick */

static void tick_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tick_work, tick_work_cb);

void conic_zmk_schedule_tick(void) {
    uint32_t ms = conic_next_tick_ms(&conic_zmk_core);
    if (ms > 0) {
        /* k_work_schedule() keeps an earlier deadline if one is pending */
        k_work_schedule(&tick_work, K_MSEC(ms));
    }
}

static void tick_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (!conic_zmk_ready()) {
        return;
    }
    static conic_tick_out out;
    conic_tick(&conic_zmk_core, k_uptime_get_32(), &out);
    for (uint8_t d = 0; d < CONIC_POINTER_DEVICES; d++) {
        conic_zmk_pointing_emit(d, &out.dev[d]);
    }
    conic_zmk_schedule_tick();
}

/* ---------------------------------------------------------------- the main work item */

/* AIM / boost keys held, counted where they are pressed (behavior_pointer_mod.c, system workqueue)
 * so that a dropped event cannot leave one counted as held */
static atomic_t mod_held[2];

void conic_zmk_mod_update(uint8_t which, bool pressed) {
    if (which > 1) {
        return;
    }
    if (pressed) {
        atomic_inc(&mod_held[which]);
    } else if (atomic_get(&mod_held[which]) > 0) {
        atomic_dec(&mod_held[which]);
    }
    struct conic_zmk_ev ev = {.type = CONIC_ZMK_EV_MOD, .a = which, .b = pressed};
    conic_zmk_post(&ev);
}

static void apply_mods(conic_core *c) {
    conic_pointing_set_modifiers(c, atomic_get(&mod_held[0]) > 0, atomic_get(&mod_held[1]) > 0);
}

static void handle_event(const struct conic_zmk_ev *ev) {
    conic_core *c = &conic_zmk_core;
    switch (ev->type) {
    case CONIC_ZMK_EV_KEY:
        conic_on_key(c, ev->a, ev->b != 0, ev->c, ev->t);
        break;
    case CONIC_ZMK_EV_LAYER:
        conic_on_layer_order_changed(c);
        conic_zmk_pointing_release_keys();
        conic_on_layer_state(c, zmk_keymap_layer_state());
        break;
    case CONIC_ZMK_EV_STATUS:
        conic_status_poll(c);
        break;
    case CONIC_ZMK_EV_MOD:
        apply_mods(c);
        break;
    case CONIC_ZMK_EV_ENCODER:
        conic_zmk_encoder_handle(ev->a, ev->c, ev->t);
        break;
    default:
        break;
    }
}

static void main_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (!conic_zmk_ready()) {
        return; /* conic_zmk_start() kicks again once the core is up */
    }
    /* close first: bytes that arrive after a link closed are always handled as locked */
    conic_zmk_lock_on_sysq();
    drain_rx();
    conic_zmk_input_drain();

    struct conic_zmk_ev ev;
    while (k_msgq_get(&conic_ev_q, &ev, K_NO_WAIT) == 0) {
        handle_event(&ev);
    }
    atomic_val_t dropped = atomic_set(&ev_dropped, 0);
    if (dropped) {
        /* A dropped release would leave a click key / AIM / boost counted as held (the auto-mouse
         * layer would never leave, the pointer would stay slow). Recount from what is held now:
         * everything posted before this point has been handled above. */
        conic_zmk_core.mouse_held = conic_zmk_keys_mouse_held();
        apply_mods(&conic_zmk_core);
        conic_zmk_log(CONIC_LOG_LEVEL_WARN, "event queue full, %d dropped", (int)dropped);
    }
    conic_zmk_lock_on_sysq();
    conic_zmk_schedule_tick();
}

/* ---------------------------------------------------------------- ZMK events -> core */

static int state_listener(const zmk_event_t *eh) {
    struct conic_zmk_ev ev = {.t = k_uptime_get_32()};
    ev.type = as_zmk_layer_state_changed(eh) != NULL ? CONIC_ZMK_EV_LAYER : CONIC_ZMK_EV_STATUS;
    conic_zmk_post(&ev);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(conic_state, state_listener);
ZMK_SUBSCRIPTION(conic_state, zmk_layer_state_changed);
#if IS_ENABLED(CONFIG_ZMK_USB)
ZMK_SUBSCRIPTION(conic_state, zmk_usb_conn_state_changed);
#endif
#if IS_ENABLED(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(conic_state, zmk_ble_active_profile_changed);
#endif
ZMK_SUBSCRIPTION(conic_state, zmk_endpoint_changed);
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
ZMK_SUBSCRIPTION(conic_state, zmk_battery_state_changed);
#endif

/* ---------------------------------------------------------------- 1s housekeeping */

static bool left_was_connected;

static void second_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (!conic_zmk_ready()) {
        return;
    }
    conic_core *c = &conic_zmk_core;
    bool left = conic_zmk_left_connected();
    if (left != left_was_connected) {
        left_was_connected = left;
        if (!left) {
            conic_zmk_pointing_release_keys();
        } else {
            conic_zmk_send_left_sleep();
            /* the stick's center is taken again from its first values after (re)connecting */
            conic_stick_recenter_arm(c, k_uptime_get_32());
        }
        conic_status_poll(c);
    } else if (c->telem_mask) {
        conic_on_layer_order_changed(c);
        conic_status_poll(c);
    }
    conic_zmk_sleep_check();
    conic_zmk_schedule_tick();
}

static K_WORK_DEFINE(second_work, second_work_cb);
static void second_timer_cb(struct k_timer *t) { k_work_submit(&second_work); }
static K_TIMER_DEFINE(second_timer, second_timer_cb, NULL);

/* ---------------------------------------------------------------- log */

void conic_zmk_log(uint8_t level, const char *fmt, ...) {
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintk(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (level >= CONIC_LOG_LEVEL_WARN) {
        LOG_WRN("conic: %s", buf);
    } else {
        LOG_INF("conic: %s", buf);
    }
    if (conic_zmk_ready() && conic_zmk_on_sysq()) {
        conic_log(&conic_zmk_core, level, buf);
    }
}

/* ---------------------------------------------------------------- HAL: send, time */

static void hal_tx(void *ctx, const uint8_t *data, size_t len) {
    ARG_UNUSED(ctx);
#if IS_ENABLED(CONFIG_CONIC_LINK_USB)
    conic_link_send_frame(data, len);
#else
    ARG_UNUSED(data);
    ARG_UNUSED(len);
#endif
}

#if IS_ENABLED(CONFIG_CONIC_LINK_BLE)
/* replies go back on the link the request came from, events to the app that sent HELLO last */
static void hal_tx_link(void *ctx, uint8_t link, const uint8_t *data, size_t len) {
    switch (link) {
    case CONIC_LINK_USB:
        hal_tx(ctx, data, len);
        break;
#if IS_ENABLED(CONFIG_CONIC_LINK_BLE)
    case CONIC_LINK_BLE:
        conic_link_ble_send_frame(data, len);
        break;
#endif
    default:
        break;
    }
}
#endif

static uint32_t hal_now(void *ctx) {
    ARG_UNUSED(ctx);
    return k_uptime_get_32();
}

/* ---------------------------------------------------------------- HAL: storage (Zephyr settings) */

/* "conic/p/<id hex>" for parameters, "conic/t/<table>/<index>" for table entries,
 * "conic/ver" for the storage format version (CONIC_STORAGE_KEY_VERSION) */
static int key_name(uint32_t key, char *buf, size_t cap) {
    switch (CONIC_STORAGE_KEY_KIND(key)) {
    case 1:
        return snprintf(buf, cap, "conic/p/%x", (unsigned)(key & 0xFFFF));
    case 2:
        return snprintf(buf, cap, "conic/t/%u/%u", (unsigned)((key >> 16) & 0xFF),
                        (unsigned)(key & 0xFFFF));
    case CONIC_STORAGE_KEY_KIND(CONIC_STORAGE_KEY_VERSION):
        return key == CONIC_STORAGE_KEY_VERSION ? snprintf(buf, cap, "conic/ver") : -EINVAL;
    default:
        return -EINVAL;
    }
}

struct read_ctx {
    uint8_t *buf;
    size_t cap;
    int len;
};

static int read_one_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                       void *param) {
    struct read_ctx *rc = param;
    if (key != NULL && key[0] != '\0') {
        return 0; /* a deeper key, not this one */
    }
    if (len > rc->cap) {
        rc->len = -ENOSPC;
        return 1;
    }
    ssize_t n = read_cb(cb_arg, rc->buf, len);
    rc->len = n < 0 ? (int)n : (int)n;
    return 1;
}

static int hal_storage_read(void *ctx, uint32_t key, uint8_t *buf, size_t cap) {
    ARG_UNUSED(ctx);
    char name[24];
    if (key_name(key, name, sizeof(name)) < 0) {
        return -CONIC_ST_BAD_ARGS;
    }
    struct read_ctx rc = {.buf = buf, .cap = cap, .len = -CONIC_ST_NOT_FOUND};
    settings_load_subtree_direct(name, read_one_cb, &rc);
    return rc.len == 0 ? -CONIC_ST_NOT_FOUND : rc.len;
}

static int hal_storage_write(void *ctx, uint32_t key, const uint8_t *data, size_t len) {
    ARG_UNUSED(ctx);
    char name[24];
    if (key_name(key, name, sizeof(name)) < 0) {
        return -CONIC_ST_BAD_ARGS;
    }
    int err = settings_save_one(name, data, len);
    if (err) {
        LOG_ERR("conic: settings_save_one(%s) failed (%d)", name, err);
        return -CONIC_ST_STORAGE;
    }
    return 0;
}

static int hal_storage_delete(void *ctx, uint32_t key) {
    ARG_UNUSED(ctx);
    char name[24];
    if (key_name(key, name, sizeof(name)) < 0) {
        return -CONIC_ST_BAD_ARGS;
    }
    int err = settings_delete(name);
    return err ? -CONIC_ST_STORAGE : 0;
}

/* Boot: every "conic/..." entry, relative key "p/<id>", "t/<table>/<index>" or "ver" (any order:
 * conic_storage_put drops what came before a wrong version and everything after it).
 * "l_sleep" (the left half's sleep time, sleep.c) and unknown keys are skipped. */
static uint8_t load_buf[CONIC_MAX_PAYLOAD];
static int load_count, load_rejected;

/* relative settings key ("p/201", "t/1/0", "ver") -> conic storage key; false = not ours */
static bool parse_key(const char *key, uint32_t *ckey) {
    char *end;
    if (key[0] == 'p' && key[1] == '/') {
        unsigned long id = strtoul(key + 2, &end, 16);
        if (*end != '\0' || id > 0xFFFF) {
            return false;
        }
        *ckey = CONIC_STORAGE_KEY_PARAM(id);
    } else if (key[0] == 't' && key[1] == '/') {
        unsigned long table = strtoul(key + 2, &end, 10);
        if (*end != '/' || table > 0xFF) {
            return false;
        }
        unsigned long index = strtoul(end + 1, &end, 10);
        if (*end != '\0' || index > 0xFFFF) {
            return false;
        }
        *ckey = CONIC_STORAGE_KEY_TABLE(table, index);
    } else if (strcmp(key, "ver") == 0) {
        *ckey = CONIC_STORAGE_KEY_VERSION;
    } else {
        return false;
    }
    return true;
}

int conic_zmk_storage_put_named(const char *key, const uint8_t *data, size_t len) {
    uint32_t ckey;
    if (key == NULL || !parse_key(key, &ckey)) {
        return 0; /* not a conic key (e.g. "l_sleep"): skipped */
    }
    if (conic_storage_put(&conic_zmk_core, ckey, data, len)) {
        load_count++;
        return 1;
    }
    load_rejected++;
    return -1;
}

static int load_all_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                       void *param) {
    ARG_UNUSED(param);
    uint32_t ckey;
    if (key == NULL || len > sizeof(load_buf) || !parse_key(key, &ckey)) {
        return 0;
    }
    ssize_t n = read_cb(cb_arg, load_buf, len);
    if (n < 0) {
        return 0;
    }
    conic_zmk_storage_put_named(key, load_buf, (size_t)n);
    return 0;
}

/* ---------------------------------------------------------------- start */

static void hal_setup(void) {
    memset(&hal, 0, sizeof(hal));
    hal.ctx = NULL;
    hal.caps = CONIC_CAP_TRACKBALL | CONIC_CAP_TRACKPAD | CONIC_CAP_STICK | CONIC_CAP_ENCODERS |
               (IS_ENABLED(CONFIG_ZMK_SPLIT) ? CONIC_CAP_SPLIT : 0);
    hal.tx = hal_tx;
#if IS_ENABLED(CONFIG_CONIC_LINK_BLE)
    hal.tx_link = hal_tx_link; /* also sets HELLO's LINK_BLE capability */
#endif
    hal.now_ms = hal_now;
    /* storage_read is set after the first load (conic_init would otherwise read every key one
     * by one, scanning the whole NVS each time) */
    hal.storage_write = hal_storage_write;
    hal.storage_delete = hal_storage_delete;
    hal.param_changed = conic_zmk_hal_param_changed;
    hal.table_changed = conic_zmk_hal_table_changed;
    conic_zmk_hal_keymap_fill(&hal);
    conic_zmk_hal_device_fill(&hal);
    conic_zmk_hal_lock_fill(&hal);
}

static void conic_zmk_start(void) {
    hal_setup();
    const conic_board_defaults *bd = conic_board_defaults_build();
    conic_init(&conic_zmk_core, &hal, bd);
    settings_load_subtree_direct("conic", load_all_cb, NULL);
    hal.storage_read = hal_storage_read;
    conic_on_layer_order_changed(&conic_zmk_core);
    /* left_was_connected stays false: if the left half is already connected, the first 1 s
     * housekeeping sees it "connect" and sends it the sleep time once */

    atomic_set(&core_ready, 1);
    LOG_INF("conic: core ready (%d stored entries, %d rejected, core %u bytes)", load_count,
            load_rejected, (unsigned)sizeof(conic_zmk_core));

    conic_zmk_pointing_apply_cpi(conic_param(&conic_zmk_core, CONIC_PID_TRACKBALL_CPI));
    conic_zmk_trackpad_set_tap(conic_param(&conic_zmk_core, CONIC_PID_TRACKPAD_TAP_TO_CLICK) != 0);
    conic_zmk_lock_boot();
    k_timer_start(&second_timer, K_SECONDS(1), K_SECONDS(1));
    conic_zmk_kick();
}

static int conic_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                              void *cb_arg) {
    /* Values are read in one pass from the commit handler (see conic_zmk_start). */
    ARG_UNUSED(name);
    ARG_UNUSED(len);
    ARG_UNUSED(read_cb);
    ARG_UNUSED(cb_arg);
    return 0;
}

static int conic_settings_commit(void) {
    /* Dynamic handlers commit after all static ones (Zephyr settings.c settings_commit_subtree),
     * so ZMK's "behavior" (local ids) and "keymap" commits have run. */
    if (!conic_zmk_ready()) {
        conic_zmk_start();
    }
    return 0;
}

static struct settings_handler conic_settings_handler = {
    .name = "conic",
    .h_set = conic_settings_set,
    .h_commit = conic_settings_commit,
};

static int conic_core_sys_init(void) {
    /* settings_subsys_init() empties the list of dynamic handlers the first time it runs
     * (settings.c settings_init: sys_slist_init(&settings_handlers)). ZMK's main() calls it after
     * every SYS_INIT, so a handler registered before that would be dropped and the core would never
     * start. Initialise first (it only runs once), then register. Found by tests/core-boot. */
    int err = settings_subsys_init();
    if (err) {
        LOG_ERR("conic: settings_subsys_init failed (%d)", err);
        return err;
    }
    err = settings_register(&conic_settings_handler);
    if (err) {
        LOG_ERR("conic: settings_register failed (%d)", err);
    }
    return err;
}

SYS_INIT(conic_core_sys_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
