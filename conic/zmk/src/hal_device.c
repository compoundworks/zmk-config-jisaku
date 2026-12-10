/*
 * Conic HAL: device status, reboot, Bluetooth profiles, output, parameter side effects.
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/bluetooth/addr.h>
#include <zephyr/drivers/hwinfo.h>

#include <zmk/endpoints.h>
#include <zmk/keymap.h>
#include <zmk/usb.h>
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/battery.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
#include <zmk/split/central.h>
#include <zmk/split/transport/central.h>
#endif

#include <conic/conic_zmk.h>

#include "conic_zmk_internal.h"
#if IS_ENABLED(CONFIG_CONIC_TYPING)
#include "typing_internal.h"
#endif

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

/* ---------------------------------------------------------------- status */

bool conic_zmk_left_connected(void) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
    STRUCT_SECTION_FOREACH(zmk_split_transport_central, t) {
        if (t->api->get_status == NULL) {
            continue;
        }
        struct zmk_split_transport_status s = t->api->get_status();
        if (s.enabled && s.connections != ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_DISCONNECTED) {
            return true;
        }
    }
#endif
    return false;
}

static void device_status(void *ctx, conic_device_status *out) {
    ARG_UNUSED(ctx);
    memset(out, 0, sizeof(*out));
#if IS_ENABLED(CONFIG_ZMK_USB)
    out->usb_connected = zmk_usb_get_conn_state() == ZMK_USB_CONN_HID;
#endif
#if IS_ENABLED(CONFIG_ZMK_BLE)
    out->ble_connected = zmk_ble_active_profile_is_connected();
    out->bt_profile = (uint8_t)zmk_ble_active_profile_index();
#endif
    out->left_connected = conic_zmk_left_connected();
    out->output = zmk_endpoints_selected().transport == ZMK_TRANSPORT_BLE ? CONIC_OUTPUT_BLE
                                                                         : CONIC_OUTPUT_USB;
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    out->battery_right = zmk_battery_state_of_charge();
#else
    out->battery_right = 255;
#endif
    out->battery_left = 255;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    uint8_t lvl = 0;
    /* 0 = never received (the left half does not report a battery now) or disconnected */
    if (out->left_connected && zmk_split_central_get_peripheral_battery_level(0, &lvl) == 0 &&
        lvl > 0) {
        out->battery_left = lvl;
    }
#endif
}

/* ---------------------------------------------------------------- reboot (after the reply) */

static uint8_t reboot_mode;

static void reboot_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_work_cb);

/* the right half only: the left half was sent its command in reboot() (and accepted it) */
static void reboot_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    conic_reboot(reboot_mode == CONIC_REBOOT_MODE_BOOTLOADER);
}

static int reboot(void *ctx, uint8_t target, uint8_t mode) {
    ARG_UNUSED(ctx);
    if (target != CONIC_REBOOT_TARGET_RIGHT) {
#if IS_ENABLED(CONFIG_CONIC_PERIPHERAL_CMD)
        if (!conic_zmk_left_connected()) {
            return -CONIC_ST_PERIPHERAL_UNREACHABLE;
        }
#else
        return -CONIC_ST_UNSUPPORTED;
#endif
    }
    if (k_work_delayable_is_pending(&reboot_work)) {
        return -CONIC_ST_BUSY;
    }
    reboot_mode = mode;
#if IS_ENABLED(CONFIG_CONIC_PERIPHERAL_CMD)
    if (target == CONIC_REBOOT_TARGET_LEFT || target == CONIC_REBOOT_TARGET_BOTH) {
        /* Left first, now: if the command cannot be sent, the right half stays up and the
         * failure is the reply (before, the right half went down without looking). */
        int err = mode == CONIC_REBOOT_MODE_BOOTLOADER ? conic_peripheral_bootloader()
                                                       : conic_peripheral_reset();
        if (err < 0) {
            return -CONIC_ST_PERIPHERAL_UNREACHABLE;
        }
        if (target == CONIC_REBOOT_TARGET_LEFT) {
            return 0;
        }
        /* BOTH: give the split write time to leave and the reply time to go out */
        k_work_schedule(&reboot_work, K_MSEC(300));
        return 0;
    }
#endif
    /* The core sends the reply after this returns; 200ms lets USB / the link thread send it. */
    k_work_schedule(&reboot_work, K_MSEC(200));
    return 0;
}

/* ---------------------------------------------------------------- Bluetooth / output */

#if IS_ENABLED(CONFIG_ZMK_BLE)
static int bt_select(void *ctx, uint8_t profile) {
    ARG_UNUSED(ctx);
    if (profile >= ZMK_BLE_PROFILE_COUNT) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    return zmk_ble_prof_select(profile) < 0 ? -CONIC_ST_INTERNAL : 0;
}

/* ZMK can clear the active profile (&bt BT_CLR) or all (BT_CLR_ALL), not another single one. */
static int bt_clear(void *ctx, uint8_t profile) {
    ARG_UNUSED(ctx);
    if (profile == 0xFF) {
        zmk_ble_clear_all_bonds();
        return 0;
    }
    if (profile >= ZMK_BLE_PROFILE_COUNT) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    if (profile != zmk_ble_active_profile_index()) {
        return -CONIC_ST_UNSUPPORTED;
    }
    zmk_ble_clear_bonds();
    return 0;
}

static int bt_info(void *ctx, uint8_t profile, conic_bt_info *out) {
    ARG_UNUSED(ctx);
    memset(out, 0, sizeof(*out));
    if (profile >= ZMK_BLE_PROFILE_COUNT) {
        return 0; /* the core asks for CONIC_BT_PROFILES (5) = ZMK_BLE_PROFILE_COUNT here */
    }
    const bt_addr_le_t *addr = zmk_ble_profile_address(profile);
    out->bonded = bt_addr_le_cmp(addr, BT_ADDR_LE_ANY) != 0;
    out->connected = zmk_ble_profile_is_connected(profile);
    if (out->bonded) {
        memcpy(out->addr, addr->a.val, 6);
    }
    return 0;
}
#endif

static int output_select(void *ctx, uint8_t output) {
    ARG_UNUSED(ctx);
    if (output > CONIC_OUTPUT_BLE) {
        return -CONIC_ST_OUT_OF_RANGE;
    }
    int err = zmk_endpoints_select_transport(output == CONIC_OUTPUT_BLE ? ZMK_TRANSPORT_BLE
                                                                         : ZMK_TRANSPORT_USB);
    return err < 0 ? -CONIC_ST_INTERNAL : 0;
}

/* ---------------------------------------------------------------- parameters / tables */

void conic_zmk_hal_param_changed(void *ctx, uint16_t id, int32_t value) {
    ARG_UNUSED(ctx);
    switch (id) {
    case CONIC_PID_TRACKBALL_CPI:
        conic_zmk_pointing_apply_cpi(value);
        break;
    case CONIC_PID_SYSTEM_SLEEP_TIMEOUT_MIN:
        if (conic_zmk_ready()) {
            conic_zmk_send_left_sleep();
        }
        break;
    case CONIC_PID_TRACKPAD_TAP_TO_CLICK:
        /* written to the IQS5xx at its next communication window (trackpad_iqs5xx.c) */
        conic_zmk_trackpad_set_tap(value != 0);
        break;
    case CONIC_PID_SYSTEM_SECURITY_LOCK:
        if (conic_zmk_ready()) {
            conic_zmk_lock_param_changed(value); /* 0: keep ZMK Studio unlocked too (lock.c) */
        }
        break;
    default:
        break;
    }
}

void conic_zmk_hal_table_changed(void *ctx, uint8_t table, uint16_t index) {
    ARG_UNUSED(ctx);
    if (table == CONIC_TABLE_STICK_KEYS && conic_zmk_ready() && conic_zmk_on_sysq()) {
        /* a held direction key may now map to another binding: release what we pressed */
        conic_zmk_pointing_release_keys();
    }
#if IS_ENABLED(CONFIG_CONIC_TYPING)
    if (conic_zmk_ready() && conic_zmk_on_sysq()) {
        /* combos and macros rebuild / stop what the change affects (src/typing_*.c) */
        conic_typing_table_changed(table, index);
    }
#endif
}

/* nRF52840: FICR DEVICEID (64 bits). hwinfo_get_device_id() returns it big-endian. */
static int device_uid(void *ctx, uint8_t out[8]) {
    ARG_UNUSED(ctx);
    memset(out, 0, 8);
    ssize_t n = hwinfo_get_device_id(out, 8);
    return n == 8 ? 0 : -CONIC_ST_UNSUPPORTED;
}

void conic_zmk_hal_device_fill(conic_hal *hal) {
    hal->device_uid = device_uid;
    hal->device_status = device_status;
    hal->reboot = reboot;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    hal->bt_select = bt_select;
    hal->bt_clear = bt_clear;
    hal->bt_info = bt_info;
#endif
    hal->output_select = output_select;
}
