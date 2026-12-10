/*
 * Conic: reboot this half. Same mechanism as ZMK's behavior_reset.c:
 * sys_reboot() with RST_UF2 (0x57) keeps the Adafruit nRF52 bootloader in UF2 mode,
 * RST_WARM (0) is a plain restart, the value &sys_reset uses (type defaults to 0).
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

#include <dt-bindings/zmk/reset.h>

#include <conic/conic_zmk.h>

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

void conic_reboot(bool bootloader) {
    LOG_INF("conic: reboot (%s)", bootloader ? "bootloader" : "reset");
    sys_reboot(bootloader ? RST_UF2 : RST_WARM);
}
