/*
 * Conic: commands for the peripheral half (left), sent from the central half (right).
 *
 * The only generic central -> peripheral path in ZMK v0.3 is "run a behavior"
 * (zmk_split_central_invoke_behavior, include/zmk/split/central.h). We use it to run the
 * stock &bootloader (device "bootload") and &sys_reset (device "sysreset") behaviors, which
 * are defined in app/dts/behaviors/reset.dtsi without /omit-if-no-ref/, so both halves have
 * them. Their names are <= 8 characters, which the BLE split payload requires.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/split/central.h>

#include <conic/conic_zmk.h>

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

/* Peripheral number (source) of the left half. Conic has exactly one peripheral. */
#define CONIC_LEFT_SOURCE 0

BUILD_ASSERT(ZMK_SPLIT_CENTRAL_PERIPHERAL_COUNT >= 1, "Conic needs a split peripheral");

static int invoke_on_peripheral(const char *behavior_dev) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = behavior_dev,
        .param1 = 0,
        .param2 = 0,
    };
    struct zmk_behavior_binding_event event = {
        .layer = 0,
        .position = 0,
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = CONIC_LEFT_SOURCE,
#endif
    };

    /* behavior_reset only acts on press; a release is not needed (the half reboots). */
    int err = zmk_split_central_invoke_behavior(CONIC_LEFT_SOURCE, &binding, event, true);
    if (err < 0) {
        LOG_ERR("conic: invoking %s on the left half failed (%d)", behavior_dev, err);
    } else {
        LOG_INF("conic: queued %s for the left half", behavior_dev);
    }
    return err;
}

int conic_peripheral_bootloader(void) { return invoke_on_peripheral("bootload"); }

int conic_peripheral_reset(void) { return invoke_on_peripheral("sysreset"); }
