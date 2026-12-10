/*
 * Conic Link over Bluetooth (GATT), right half only (NOTES.md「Bluetooth の通信路」).
 *
 *   service  A05F0000-E4E1-45ED-9AF1-A5C0B9FBDCCA   (not advertised: the Mac finds it in the GATT
 *                                                    of the keyboard it is already connected to)
 *   rx       A05F0001-…  app -> keyboard: Write Without Response and Write, encrypted links only
 *   tx       A05F0002-…  keyboard -> app: Notify; writing its CCC needs an encrypted link too
 *
 * The bytes are the same stream as on USB (COBS + 0x00 frames, cut anywhere).
 *
 * Threads:
 *   - Bluetooth RX thread: write_rx() only copies the bytes into rx_q (a whole write or nothing:
 *     when it does not fit, the write is dropped and counted; a Write (with response) gets
 *     "insufficient resources") and kicks the conic main work. The core is never called here.
 *   - system workqueue (conic main work): conic_link_ble_drain_rx() hands rx_q to
 *     conic_rx_from(core, CONIC_LINK_BLE, …); the core's replies and events come back through
 *     HAL tx_link -> conic_link_ble_send_frame(), which only puts the whole frame into tx_q
 *     (or drops it when tx_q is full: the core has its resend for requests) and wakes tx thread.
 *   - conic_ble_tx thread: sends tx_q in pieces of at most bt_gatt_get_mtu(conn) - 3 bytes, in
 *     order, to the one connection that has Notify on ("the subscriber"). At most
 *     CONIC_BLE_IN_FLIGHT notifications wait in the Bluetooth stack at a time, so the HID reports
 *     still find buffers. When Bluetooth has no buffer (-ENOMEM / -ENOBUFS) the piece stays in
 *     tx_q and is sent again a little later; nothing blocks the Bluetooth or the system workqueue.
 *
 * The subscriber: the connection whose last CCC write turned Notify on, or (for a bonded Mac
 * whose CCC was restored without a write) the subscribed connection the first write came from.
 * Writes from any other connection are refused, so two apps (e.g. right after switching the
 * Bluetooth profile) never share one stream and events never go to the other one. Connections
 * where this half is the central (the left half) are refused as well.
 * When the subscriber turns Notify off, disconnects, or another connection takes over:
 * conic_link_closed_on(core, CONIC_LINK_BLE) and ZMK Studio's lock closes (lock.c), as on USB.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/ring_buffer.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#define CONIC_BLE_UUID(n) BT_UUID_128_ENCODE(0xA05F0000 + (n), 0xE4E1, 0x45ED, 0x9AF1, 0xA5C0B9FBDCCA)
#define CONIC_BLE_IN_FLIGHT 2
#define CONIC_BLE_PIECE_CAP (CONFIG_BT_L2CAP_TX_MTU - 3)
#define CONIC_BLE_RETRY_MS 10
#define CONIC_BLE_RETRY_MAX 200 /* ~2 s without a buffer: drop what is queued */

RING_BUF_DECLARE(conic_ble_rx_q, CONFIG_CONIC_LINK_BLE_RX_BUF_SIZE);
RING_BUF_DECLARE(conic_ble_tx_q, CONFIG_CONIC_LINK_BLE_TX_BUF_SIZE);
static K_MUTEX_DEFINE(tx_lock);
static K_SEM_DEFINE(tx_sem, 0, 1);
static K_SEM_DEFINE(in_flight, CONIC_BLE_IN_FLIGHT, CONIC_BLE_IN_FLIGHT);
static atomic_t rx_dropped;
static uint32_t tx_gen; /* under tx_lock: bumped when tx_q is emptied, so a piece peeked before is not taken from new data */

/* The cut: when the subscriber changes, the bytes the old one wrote and the core has not read yet
 * are dropped, and nothing goes out on Bluetooth until the system workqueue has reset the link.
 *   rx_in       bytes put into rx_q (Bluetooth RX thread only: write_rx and subscriber_set run there)
 *   rx_cut      rx_in at the last cut;  rx_cut_gen  bumped at each cut (after rx_cut)
 *   rx_out      bytes taken from rx_q, cut_seen  the last cut handled (system workqueue only)
 * rx_cut / rx_cut_gen change under tx_lock, and conic_link_ble_send_frame() checks them under it:
 * a frame the core sends after a cut and before the reset is dropped, not queued for the new one. */
static uint32_t rx_in;
static atomic_t rx_cut;
static atomic_t rx_cut_gen;
static uint32_t rx_out;
static atomic_val_t cut_seen;

static struct k_spinlock sub_lock;
static struct bt_conn *subscriber; /* holds a reference */

static struct bt_conn *subscriber_get(void) {
    k_spinlock_key_t key = k_spin_lock(&sub_lock);
    struct bt_conn *c = subscriber ? bt_conn_ref(subscriber) : NULL;
    k_spin_unlock(&sub_lock, key);
    return c;
}

static bool is_subscriber(struct bt_conn *conn) {
    k_spinlock_key_t key = k_spin_lock(&sub_lock);
    bool yes = subscriber != NULL && subscriber == conn;
    k_spin_unlock(&sub_lock, key);
    return yes;
}

static void drop_tx(void) { /* the send thread gave up, or no subscriber */
    k_mutex_lock(&tx_lock, K_FOREVER);
    ring_buf_reset(&conic_ble_tx_q);
    tx_gen++;
    k_mutex_unlock(&tx_lock);
}

/* Like ZMK Studio's BLE transport: a lower peripheral latency while the app listens */
static void prefer_latency(struct bt_conn *conn, bool active) {
#if CONFIG_CONIC_LINK_BLE_PREF_LATENCY < CONFIG_BT_PERIPHERAL_PREF_LATENCY
    uint16_t latency = active ? CONFIG_CONIC_LINK_BLE_PREF_LATENCY : CONFIG_BT_PERIPHERAL_PREF_LATENCY;
    int err = bt_conn_le_param_update(conn, BT_LE_CONN_PARAM(CONFIG_BT_PERIPHERAL_PREF_MIN_INT,
                                                             CONFIG_BT_PERIPHERAL_PREF_MAX_INT, latency,
                                                             CONFIG_BT_PERIPHERAL_PREF_TIMEOUT));
    if (err < 0) {
        LOG_WRN("conic ble: connection parameters not updated (%d)", err);
    }
#else
    ARG_UNUSED(conn);
    ARG_UNUSED(active);
#endif
}

/* conn = the new subscriber, or NULL. Only when `only_if` is the subscriber (NULL = any).
 * gone = the old one disconnected (no connection parameters to put back).
 * Runs on the Bluetooth RX thread (CCC write, write_rx, disconnected), the same thread that puts
 * bytes into rx_q, so the cut sits exactly between the old one's bytes and the new one's. */
static void subscriber_set(struct bt_conn *conn, struct bt_conn *only_if, bool gone) {
    struct bt_conn *old;
    k_mutex_lock(&tx_lock, K_FOREVER);
    k_spinlock_key_t key = k_spin_lock(&sub_lock);
    old = subscriber;
    if ((only_if != NULL && old != only_if) || old == conn) {
        k_spin_unlock(&sub_lock, key);
        k_mutex_unlock(&tx_lock);
        return;
    }
    subscriber = conn ? bt_conn_ref(conn) : NULL;
    k_spin_unlock(&sub_lock, key);
    /* nothing meant for the old one goes to the new one: queued frames, unread requests */
    ring_buf_reset(&conic_ble_tx_q);
    tx_gen++;
    atomic_set(&rx_cut, (atomic_val_t)rx_in);
    atomic_inc(&rx_cut_gen);
    k_mutex_unlock(&tx_lock);

    if (old != NULL) {
        LOG_INF("conic ble: link closed");
        /* close the lock now, before the new one's first write is put into rx_q (lock.c) */
        conic_zmk_lock_close_now();
        conic_zmk_link_closed_on(CONIC_LINK_BLE);
        if (!gone) {
            prefer_latency(old, false);
        }
        bt_conn_unref(old);
    }
    if (conn != NULL) {
        LOG_INF("conic ble: link opened");
        prefer_latency(conn, true);
    }
    conic_zmk_kick(); /* the system workqueue handles the cut */
}

static bool peer_is_host(struct bt_conn *conn) {
    struct bt_conn_info info;
    return bt_conn_get_info(conn, &info) == 0 && info.type == BT_CONN_TYPE_LE &&
           info.role == BT_CONN_ROLE_PERIPHERAL; /* we are the peripheral: the Mac */
}

static ssize_t write_rx(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags);
static ssize_t write_ccc(struct bt_conn *conn, const struct bt_gatt_attr *attr, uint16_t value);
static bool match_ccc(struct bt_conn *conn, const struct bt_gatt_attr *attr);

BT_GATT_SERVICE_DEFINE(
    conic_ble_svc, BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(CONIC_BLE_UUID(0))),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(CONIC_BLE_UUID(1)),
                           BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
                           BT_GATT_PERM_WRITE_ENCRYPT, NULL, write_rx, NULL),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(CONIC_BLE_UUID(2)), BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_NONE, NULL, NULL, NULL),
    BT_GATT_CCC_MANAGED(((struct _bt_gatt_ccc[]){BT_GATT_CCC_INITIALIZER(NULL, write_ccc, match_ccc)}),
                        BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT));

#define TX_ATTR (&conic_ble_svc.attrs[4]) /* 0 service, 1-2 rx, 3-4 tx, 5 CCC */

static ssize_t write_ccc(struct bt_conn *conn, const struct bt_gatt_attr *attr, uint16_t value) {
    ARG_UNUSED(attr);
    if (!peer_is_host(conn)) {
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    }
    if (value & BT_GATT_CCC_NOTIFY) {
        subscriber_set(conn, NULL, false);
    } else {
        subscriber_set(NULL, conn, false);
    }
    return sizeof(value);
}

/* notifications only to the subscriber, never to another connection with Notify on */
static bool match_ccc(struct bt_conn *conn, const struct bt_gatt_attr *attr) {
    ARG_UNUSED(attr);
    return is_subscriber(conn);
}

static ssize_t write_rx(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags) {
    ARG_UNUSED(attr);
    ARG_UNUSED(flags);
    if (offset != 0) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    }
    if (!peer_is_host(conn)) {
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    }
    if (!is_subscriber(conn)) {
        /* a bonded Mac's CCC is restored without a CCC write: take it over on its first write */
        if (!bt_gatt_is_subscribed(conn, TX_ATTR, BT_GATT_CCC_NOTIFY)) {
            return BT_GATT_ERR(BT_ATT_ERR_CCC_IMPROPER_CONF); /* turn Notify on first */
        }
        subscriber_set(conn, NULL, false);
    }
    if (conic_ble_q_put(&conic_ble_rx_q, buf, len) < 0) {
        atomic_add(&rx_dropped, len);
        conic_zmk_kick();
        return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
    }
    rx_in += len;
    conic_zmk_kick();
    return len;
}

/* a cut came: drop the old one's unread bytes, reset the Bluetooth link in the core */
static void handle_cut(atomic_val_t gen) {
    uint32_t cut = (uint32_t)atomic_get(&rx_cut);
    while ((int32_t)(cut - rx_out) > 0) {
        uint32_t n = ring_buf_get(&conic_ble_rx_q, NULL, cut - rx_out);
        if (n == 0) {
            break;
        }
        rx_out += n;
    }
    conic_link_closed_on(&conic_zmk_core, CONIC_LINK_BLE); /* half-read frame, resend memory */
    k_mutex_lock(&tx_lock, K_FOREVER);
    cut_seen = gen; /* Bluetooth sends again (to the new one) */
    k_mutex_unlock(&tx_lock);
}

bool conic_link_ble_rx_pending(void) {
    return !ring_buf_is_empty(&conic_ble_rx_q) || atomic_get(&rx_cut_gen) != cut_seen ||
           atomic_get(&rx_dropped) != 0;
}

void conic_link_ble_drain_rx(void) {
    uint8_t *buf;
    uint32_t n;
    /* single consumer (this, system workqueue), single producer (write_rx) */
    for (;;) {
        atomic_val_t gen = atomic_get(&rx_cut_gen);
        if (gen != cut_seen) {
            handle_cut(gen);
            continue;
        }
        n = ring_buf_get_claim(&conic_ble_rx_q, &buf, UINT32_MAX);
        if (n == 0) {
            break;
        }
        if (atomic_get(&rx_cut_gen) != gen) {
            /* cut while claiming: these may be the old one's bytes, handle the cut first */
            ring_buf_get_finish(&conic_ble_rx_q, 0);
            continue;
        }
        /* all claimed bytes came before any later cut (a cut records rx_in after them) */
        conic_rx_from(&conic_zmk_core, CONIC_LINK_BLE, buf, n);
        ring_buf_get_finish(&conic_ble_rx_q, n);
        rx_out += n;
    }
    atomic_val_t dropped = atomic_set(&rx_dropped, 0);
    if (dropped > 0) {
        LOG_WRN("conic ble: rx buffer full, dropped %ld bytes", (long)dropped);
    }
}

int conic_link_ble_send_frame(const uint8_t *data, size_t len) {
    struct bt_conn *conn = subscriber_get();
    if (conn == NULL) {
        return -ENOTCONN;
    }
    bt_conn_unref(conn);
    k_mutex_lock(&tx_lock, K_FOREVER);
    /* after a cut and before the link was reset: a reply to (or an event for) the old one */
    int ret = atomic_get(&rx_cut_gen) != cut_seen ? -ENOTCONN : conic_ble_q_put(&conic_ble_tx_q, data, len);
    k_mutex_unlock(&tx_lock);
    if (ret == -ENOTCONN) {
        return ret;
    }
    if (ret < 0) {
        static uint32_t last_warn;
        if (k_uptime_get_32() - last_warn > 1000) {
            last_warn = k_uptime_get_32();
            LOG_WRN("conic ble: tx queue full, frame of %u bytes dropped", (unsigned)len);
        }
        return ret;
    }
    k_sem_give(&tx_sem);
    return 0;
}

static void notify_sent(struct bt_conn *conn, void *user_data) {
    ARG_UNUSED(conn);
    ARG_UNUSED(user_data);
    k_sem_give(&in_flight);
}

static void tx_thread_main(void *p1, void *p2, void *p3) {
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    static uint8_t piece[CONIC_BLE_PIECE_CAP];
    for (;;) {
        k_sem_take(&tx_sem, K_FOREVER);
        int retries = 0;
        for (;;) {
            struct bt_conn *conn = subscriber_get();
            if (conn == NULL) {
                drop_tx();
                break;
            }
            size_t max = conic_ble_chunk_max(bt_gatt_get_mtu(conn), sizeof(piece));
            k_mutex_lock(&tx_lock, K_FOREVER);
            size_t n = conic_ble_q_chunk(&conic_ble_tx_q, piece, max);
            uint32_t gen = tx_gen;
            k_mutex_unlock(&tx_lock);
            if (n == 0) {
                bt_conn_unref(conn);
                break;
            }
            /* a lost completion (disconnect) must not stop the queue for good */
            (void)k_sem_take(&in_flight, K_MSEC(500));
            struct bt_gatt_notify_params params = {
                .attr = TX_ATTR, .data = piece, .len = n, .func = notify_sent};
            int err = bt_gatt_notify_cb(conn, &params);
            bt_conn_unref(conn);
            if (err == 0) {
                retries = 0;
                k_mutex_lock(&tx_lock, K_FOREVER);
                if (gen == tx_gen) {
                    conic_ble_q_consume(&conic_ble_tx_q, n);
                }
                k_mutex_unlock(&tx_lock);
                continue;
            }
            k_sem_give(&in_flight);
            if ((err == -ENOMEM || err == -ENOBUFS) && ++retries < CONIC_BLE_RETRY_MAX) {
                k_sleep(K_MSEC(CONIC_BLE_RETRY_MS)); /* this thread only; the piece stays queued */
                continue;
            }
            LOG_WRN("conic ble: notify failed (%d), queue dropped", err);
            drop_tx();
            break;
        }
    }
}

K_THREAD_DEFINE(conic_ble_tx, CONFIG_CONIC_LINK_BLE_THREAD_STACK_SIZE, tx_thread_main, NULL, NULL,
                NULL, CONFIG_CONIC_LINK_BLE_THREAD_PRIORITY, 0, 0);

static void disconnected(struct bt_conn *conn, uint8_t reason) {
    ARG_UNUSED(reason);
    subscriber_set(NULL, conn, true);
}

BT_CONN_CB_DEFINE(conic_ble_conn_cb) = {
    .disconnected = disconnected,
};
