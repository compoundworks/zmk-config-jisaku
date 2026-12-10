/*
 * Conic: common init and the boot-time listener order check.
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>

#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>

#if IS_ENABLED(CONFIG_CONIC_BT_NAME_SYNC)
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/settings/settings.h>
#endif

#include <conic/conic_zmk.h>

LOG_MODULE_REGISTER(conic, CONFIG_CONIC_LOG_LEVEL);

#if IS_ENABLED(CONFIG_CONIC_LISTENER_ORDER_CHECK)

extern const struct zmk_event_subscription __event_subscriptions_start[];
extern const struct zmk_event_subscription __event_subscriptions_end[];

extern const struct zmk_listener zmk_listener_conic_keys;
/* Weak: combo.c is only built when the devicetree has a zmk,combos node, and so on. */
extern const struct zmk_listener zmk_listener_behavior_hold_tap __attribute__((weak));
extern const struct zmk_listener zmk_listener_combo __attribute__((weak));
extern const struct zmk_listener zmk_listener_keymap __attribute__((weak));

static int position_index_of(const struct zmk_listener *listener) {
    if (listener == NULL) {
        return -1;
    }
    int idx = 0;
    for (const struct zmk_event_subscription *s = __event_subscriptions_start;
         s < __event_subscriptions_end; s++) {
        if (s->event_type != &zmk_event_zmk_position_state_changed) {
            continue;
        }
        if (s->listener == listener) {
            return idx;
        }
        idx++;
    }
    return -1;
}

static bool comes_before(int conic_idx, const struct zmk_listener *other, const char *name) {
    int other_idx = position_index_of(other);
    if (other_idx < 0) {
        LOG_DBG("listener order: %s not linked", name);
        return true;
    }
    if (conic_idx >= other_idx) {
        LOG_ERR("listener order: conic_keys (%d) is NOT before %s (%d)", conic_idx, name,
                other_idx);
        return false;
    }
    return true;
}

static void check_listener_order(void) {
    int conic_idx = position_index_of(&zmk_listener_conic_keys);
    if (conic_idx < 0) {
        LOG_ERR("listener order: conic_keys subscription not found");
        return;
    }
    bool ok = comes_before(conic_idx, &zmk_listener_behavior_hold_tap, "behavior_hold_tap");
    ok = comes_before(conic_idx, &zmk_listener_combo, "combo") && ok;
    ok = comes_before(conic_idx, &zmk_listener_keymap, "keymap") && ok;
    if (ok) {
        LOG_INF("listener order: conic_keys is position_state_changed listener #%d", conic_idx);
    }
}

#endif /* CONFIG_CONIC_LISTENER_ORDER_CHECK */

#if IS_ENABLED(CONFIG_CONIC_BT_NAME_SYNC)

/*
 * Runs in settings_commit(), after every "set" handler (so bt_dev.name already holds the
 * stored "bt/name") and, being a static handler, before ZMK's dynamic "ble" handler commits
 * and starts advertising. See the help of CONFIG_CONIC_BT_NAME_SYNC.
 */
static int conic_bt_name_commit(void) {
    const char *stored = bt_get_name();
    if (strcmp(stored, CONFIG_BT_DEVICE_NAME) != 0) {
        LOG_INF("conic: Bluetooth name \"%s\" -> \"%s\"", stored, CONFIG_BT_DEVICE_NAME);
        int err = bt_set_name(CONFIG_BT_DEVICE_NAME);
        if (err < 0) {
            LOG_ERR("conic: bt_set_name failed (%d)", err);
        }
    }
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(conic_bt_name, "conic_bt_name", NULL, NULL, conic_bt_name_commit,
                               NULL);

#endif /* CONFIG_CONIC_BT_NAME_SYNC */


/* 左右の目印。アプリが UF2 のドライブの CURRENT.UF2 からこの字を探して、どちらの手のファームウェアかを見分ける
 * （右手用を左手に書く取り違えを防ぐ）。字を変える時は、アプリの flash.identify も合わせる。 */
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static const char conic_side_marker[] = "CONIC-SIDE=left;";
#else
static const char conic_side_marker[] = "CONIC-SIDE=right;";
#endif

static int conic_zmk_sys_init(void) {
    /* 目印がリンクの時に捨てられないよう、1度読む */
    (void)*(volatile const char *)conic_side_marker;
#if IS_ENABLED(CONFIG_CONIC_LISTENER_ORDER_CHECK)
    check_listener_order();
#endif
    LOG_INF("conic: %s", IS_ENABLED(CONFIG_CONIC_CENTRAL) ? "central" : "peripheral");
    return 0;
}

SYS_INIT(conic_zmk_sys_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
