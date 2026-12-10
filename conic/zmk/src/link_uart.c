/*
 * Conic Link over a dedicated USB CDC-ACM (devicetree node label conic_link_uart).
 *
 * This is a second CDC-ACM, separate from the one ZMK Studio uses
 * (chosen zmk,studio-rpc-uart). Interrupt-driven UART API:
 *
 *   UART callback (USB work queue)            Conic Link thread
 *   rx: uart_fifo_read -> rx ring  --sem-->   conic_link_on_bytes()
 *   tx: tx ring -> uart_fifo_fill  <-------   conic_link_send_frame() (system workqueue)
 *
 * rx ring: one producer (callback), one consumer (thread) -> no lock needed.
 * tx ring: producers hold tx_lock; one consumer (callback).
 *
 * conic_link_send_frame() returns -ENOTCONN while the host has not opened the port (DTR low), so
 * nothing is queued while no app is listening (USB unplugged, Bluetooth only, app closed).
 * DTR is also checked once a second: when it falls (the app closed the port),
 * conic_link_closed_hook() runs on the system workqueue.
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/logging/log.h>

#include <conic/conic_zmk.h>

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define CONIC_LINK_NODE DT_NODELABEL(conic_link_uart)

BUILD_ASSERT(DT_NODE_HAS_COMPAT(CONIC_LINK_NODE, zephyr_cdc_acm_uart),
             "conic_link_uart must be a zephyr,cdc-acm-uart node");

static const struct device *const link_dev = DEVICE_DT_GET(CONIC_LINK_NODE);

RING_BUF_DECLARE(link_rx_ring, CONFIG_CONIC_LINK_RX_BUF_SIZE);
RING_BUF_DECLARE(link_tx_ring, CONFIG_CONIC_LINK_TX_BUF_SIZE);

static K_SEM_DEFINE(link_rx_sem, 0, 1);
static K_MUTEX_DEFINE(link_tx_lock);

static atomic_t link_rx_dropped;

/* Stage 1: received bytes are ignored. Stage 2 provides the real handler (conic core). */
__weak void conic_link_on_bytes(const uint8_t *data, size_t len) {
    ARG_UNUSED(data);
    ARG_UNUSED(len);
}

static void link_uart_cb(const struct device *dev, void *user_data) {
    ARG_UNUSED(user_data);

    while (uart_irq_update(dev) && uart_irq_is_pending(dev)) {
        if (uart_irq_rx_ready(dev)) {
            bool got = false;
            for (;;) {
                uint8_t *buf;
                uint32_t room = ring_buf_put_claim(&link_rx_ring, &buf, UINT32_MAX);
                int n;
                if (room == 0) {
                    uint8_t dummy;
                    n = uart_fifo_read(dev, &dummy, 1);
                    if (n > 0) {
                        atomic_add(&link_rx_dropped, n);
                    }
                } else {
                    n = uart_fifo_read(dev, buf, room);
                    ring_buf_put_finish(&link_rx_ring, MAX(n, 0));
                    got = got || n > 0;
                }
                if (n <= 0) {
                    break;
                }
            }
            if (got) {
                k_sem_give(&link_rx_sem);
            }
        }

        if (uart_irq_tx_ready(dev)) {
            uint8_t *buf;
            uint32_t len = ring_buf_get_claim(&link_tx_ring, &buf, UINT32_MAX);
            if (len == 0) {
                uart_irq_tx_disable(dev);
            } else {
                int sent = uart_fifo_fill(dev, buf, len);
                ring_buf_get_finish(&link_tx_ring, MAX(sent, 0));
                if (sent <= 0) {
                    /* CDC-ACM's own buffer is full; it calls us again after the next write. */
                    break;
                }
            }
        }
    }
}

int conic_link_send_frame(const uint8_t *data, size_t len) {
    if (!device_is_ready(link_dev) || k_is_in_isr()) {
        return -ENODEV;
    }
#if IS_ENABLED(CONFIG_UART_LINE_CTRL)
    uint32_t dtr = 0;
    if (uart_line_ctrl_get(link_dev, UART_LINE_CTRL_DTR, &dtr) == 0 && !dtr) {
        return -ENOTCONN;
    }
#endif
    if (k_mutex_lock(&link_tx_lock, K_MSEC(5)) != 0) {
        return -EBUSY;
    }
    int ret;
    if (ring_buf_space_get(&link_tx_ring) < len) {
        ret = -ENOSPC; /* all or nothing: a partial frame would break the framing */
    } else {
        ret = (int)ring_buf_put(&link_tx_ring, data, len);
        uart_irq_tx_enable(link_dev);
    }
    k_mutex_unlock(&link_tx_lock);
    if (ret == -ENOSPC) {
        static uint32_t last_warn;
        if (k_uptime_get_32() - last_warn > 1000) {
            last_warn = k_uptime_get_32();
            LOG_WRN("conic link: tx buffer full, frame of %u bytes dropped", (unsigned)len);
        }
    }
    return ret;
}

static void link_thread_main(void *p1, void *p2, void *p3) {
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    for (;;) {
        k_sem_take(&link_rx_sem, K_FOREVER);

        uint8_t *buf;
        uint32_t len;
        while ((len = ring_buf_get_claim(&link_rx_ring, &buf, UINT32_MAX)) > 0) {
            conic_link_on_bytes(buf, len);
            ring_buf_get_finish(&link_rx_ring, len);
        }

        atomic_val_t dropped = atomic_set(&link_rx_dropped, 0);
        if (dropped > 0) {
            LOG_WRN("conic link: rx buffer full, dropped %ld bytes", (long)dropped);
        }
    }
}

K_THREAD_DEFINE(conic_link_thread, CONFIG_CONIC_LINK_THREAD_STACK_SIZE, link_thread_main, NULL,
                NULL, NULL, CONFIG_CONIC_LINK_THREAD_PRIORITY, 0, 0);

__weak void conic_link_closed_hook(void) {}

#if IS_ENABLED(CONFIG_UART_LINE_CTRL)
/* Once a second (system workqueue): DTR high -> low = the app closed the port */
static void dtr_work_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(dtr_work, dtr_work_cb);
static bool dtr_was_high;

static void dtr_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    uint32_t dtr = 0;
    if (uart_line_ctrl_get(link_dev, UART_LINE_CTRL_DTR, &dtr) == 0) {
        bool high = dtr != 0;
        if (dtr_was_high && !high) {
            LOG_INF("conic link: port closed");
            conic_link_closed_hook();
        }
        dtr_was_high = high;
    }
    k_work_schedule(&dtr_work, K_SECONDS(1));
}
#endif

static int conic_link_uart_init(void) {
    if (!device_is_ready(link_dev)) {
        LOG_ERR("conic link: %s is not ready", link_dev->name);
        return -ENODEV;
    }

    int err = uart_irq_callback_user_data_set(link_dev, link_uart_cb, NULL);
    if (err < 0) {
        LOG_ERR("conic link: cannot set the UART callback (%d)", err);
        return err;
    }

    uart_irq_rx_enable(link_dev);
    LOG_INF("conic link: listening on %s", link_dev->name);
#if IS_ENABLED(CONFIG_UART_LINE_CTRL)
    k_work_schedule(&dtr_work, K_SECONDS(1));
#endif
    return 0;
}

SYS_INIT(conic_link_uart_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
