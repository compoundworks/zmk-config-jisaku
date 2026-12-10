/*
 * Conic Link over Bluetooth: the parts that do not touch Bluetooth (so the native tests can run
 * them, scenario 36 of typing_test.c).
 *
 *  - conic_ble_q_put: a whole write or a whole frame goes in, or nothing (-ENOSPC). Half a frame
 *    in the queue would break the COBS + 0x00 framing for the frames after it.
 *  - conic_ble_q_chunk / conic_ble_q_consume: the next piece of at most `max` bytes, left in the
 *    queue until it has been handed to Bluetooth (a piece that could not be sent is sent again,
 *    so the order is kept).
 *  - conic_ble_chunk_max: the largest piece for an ATT MTU (MTU - 3 bytes of the notification
 *    header), never more than the buffer that holds it, never 0.
 *
 * The caller holds its own lock around these (one producer, one consumer on different threads).
 */

#include <errno.h>

#include <zephyr/sys/ring_buffer.h>

#include "conic_zmk_internal.h"

int conic_ble_q_put(struct ring_buf *q, const uint8_t *data, size_t len) {
    if (len == 0) {
        return 0;
    }
    if (ring_buf_space_get(q) < len) {
        return -ENOSPC;
    }
    return (int)ring_buf_put(q, data, len);
}

size_t conic_ble_q_chunk(struct ring_buf *q, uint8_t *out, size_t max) {
    return ring_buf_peek(q, out, max);
}

void conic_ble_q_consume(struct ring_buf *q, size_t n) {
    uint32_t done = ring_buf_get(q, NULL, n);
    (void)done;
}

size_t conic_ble_chunk_max(uint16_t att_mtu, size_t cap) {
    size_t n = att_mtu > 3 ? (size_t)att_mtu - 3 : 1;
    if (n > cap) {
        n = cap;
    }
    return n == 0 ? 1 : n;
}
