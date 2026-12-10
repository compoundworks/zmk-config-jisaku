/*
 * Conic: the ZMK side (conic/zmk). Functions other parts of Conic can call.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Reboot this half. bootloader = true: stay in the UF2 bootloader (same as &bootloader).
 * bootloader = false: plain restart (same as &sys_reset). Does not return.
 */
void conic_reboot(bool bootloader);

#if IS_ENABLED(CONFIG_CONIC_PERIPHERAL_CMD)
/*
 * Ask the peripheral half (left) to run the stock &bootloader / &sys_reset behavior.
 * Returns 0 when the command was queued for the split transport, negative errno otherwise.
 * 0 does NOT mean the left half received it: the BLE write has no acknowledgement, and a
 * disconnected left half is only reported in the log ("Source not connected").
 */
int conic_peripheral_bootloader(void);
int conic_peripheral_reset(void);
#endif

#if IS_ENABLED(CONFIG_CONIC_LINK_USB)
/*
 * Conic Link over the dedicated USB CDC-ACM (node label conic_link_uart).
 *
 * conic_link_on_bytes(): called on the Conic Link thread with bytes received from the host.
 * Stage 1 has an empty weak implementation; stage 2 connects it to the conic core.
 *
 * conic_link_send(): queue bytes to the host. Returns the number of bytes queued (may be
 * less than len if the buffer stayed full for CONFIG_CONIC_LINK_TX_TIMEOUT_MS), or a
 * negative errno (-ENOTCONN while no app has the port open, i.e. DTR low).
 * Safe to call from the Conic Link thread and other threads (not from ISRs).
 */
void conic_link_on_bytes(const uint8_t *data, size_t len);
int conic_link_send(const uint8_t *data, size_t len);
/*
 * Queue one whole frame without waiting (for the system workqueue): either all `len` bytes are
 * queued (returns len) or none (-ENOSPC when the transmit buffer has no room, -ENOTCONN while no
 * app has the port open, -EBUSY if another sender holds the buffer for more than 5 ms).
 */
int conic_link_send_frame(const uint8_t *data, size_t len);
#endif
