/*
 * Conic: change the IQS5xx trackpad's tap gestures at run time (parameter trackpad_tap_to_click),
 * without changing the driver (zmk-driver-azoteq-iqs5xx).
 *
 * What the driver does (drivers/input/iqs5xx.c):
 * - at init it writes SINGLE_FINGER_GESTURES_CONF (0x06B7) = single tap | press-and-hold and
 *   MULTI_FINGER_GESTURES_CONF (0x06B8) = two-finger tap | scroll from devicetree, then never again;
 * - in event mode the IQS5xx raises RDY when it has data; the driver's GPIO callback submits its
 *   work to the SYSTEM WORKQUEUE, which reads the registers and closes the window (0xEEEE).
 *
 * How conic writes safely:
 * - Same thread: conic writes from the system workqueue too, so it never runs at the same time as
 *   the driver's work (and the nRF TWI driver serialises transfers anyway).
 * - Inside the window: conic adds its own callback on the same RDY pin. Zephyr prepends callbacks
 *   (gpio_utils.h gpio_manage_callback), so conic's callback runs first and its work is queued
 *   before the driver's: it writes while the window is open, then the driver's work reads and
 *   closes the window as usual. Before writing it also checks that RDY is high.
 * - Nothing is written while the value equals what the driver wrote at init (the default), so the
 *   default never touches the trackpad. A pending change is written at the next touch.
 * - Devicetree stays the upper limit: a gesture turned off in devicetree is never turned on.
 */

#define DT_DRV_COMPAT azoteq_iqs5xx

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "conic_zmk_internal.h"

LOG_MODULE_DECLARE(conic, CONFIG_CONIC_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

/* register map: zmk-driver-azoteq-iqs5xx/drivers/input/iqs5xx.h */
#define REG_SINGLE_FINGER_GESTURES 0x06B7
#define REG_MULTI_FINGER_GESTURES 0x06B8
#define SINGLE_TAP BIT(0)
#define PRESS_AND_HOLD BIT(1)
#define TWO_FINGER_TAP BIT(0)
#define SCROLL BIT(1)

static const struct i2c_dt_spec pad_i2c = I2C_DT_SPEC_INST_GET(0);
static const struct gpio_dt_spec pad_rdy = GPIO_DT_SPEC_INST_GET(0, rdy_gpios);

static const uint8_t dt_single = (DT_INST_PROP(0, one_finger_tap) ? SINGLE_TAP : 0) |
                                 (DT_INST_PROP(0, press_and_hold) ? PRESS_AND_HOLD : 0);
static const uint8_t dt_multi = (DT_INST_PROP(0, two_finger_tap) ? TWO_FINGER_TAP : 0) |
                                (DT_INST_PROP(0, scroll) ? SCROLL : 0);

static uint8_t want_single = dt_single, want_multi = dt_multi; /* what we want */
static uint8_t have_single = dt_single, have_multi = dt_multi; /* what the trackpad has */
static struct gpio_callback rdy_cb;
static bool cb_added;

static int write_reg8(uint16_t reg, uint8_t val) {
    uint8_t buf[3] = {reg >> 8, reg & 0xFF, val};
    return i2c_write_dt(&pad_i2c, buf, sizeof(buf));
}

static void pad_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (want_single == have_single && want_multi == have_multi) {
        return;
    }
    if (gpio_pin_get_dt(&pad_rdy) != 1) {
        return; /* window not open (the driver's work closed it already): wait for the next one */
    }
    int err = 0;
    if (want_single != have_single) {
        err = write_reg8(REG_SINGLE_FINGER_GESTURES, want_single);
        if (!err) {
            have_single = want_single;
        }
    }
    if (!err && want_multi != have_multi) {
        err = write_reg8(REG_MULTI_FINGER_GESTURES, want_multi);
        if (!err) {
            have_multi = want_multi;
        }
    }
    if (err) {
        conic_zmk_log(CONIC_LOG_LEVEL_WARN, "trackpad gesture write failed (%d)", err);
    } else {
        LOG_INF("conic: trackpad gestures 0x%02x 0x%02x", have_single, have_multi);
    }
}

static K_WORK_DEFINE(pad_work, pad_work_cb);

static void rdy_handler(const struct device *port, struct gpio_callback *cb, gpio_port_pins_t pins) {
    ARG_UNUSED(port);
    ARG_UNUSED(cb);
    ARG_UNUSED(pins);
    if (want_single != have_single || want_multi != have_multi) {
        k_work_submit(&pad_work);
    }
}

void conic_zmk_trackpad_set_tap(bool on) {
    want_single = (dt_single & PRESS_AND_HOLD) | (on ? (dt_single & SINGLE_TAP) : 0);
    want_multi = (dt_multi & SCROLL) | (on ? (dt_multi & TWO_FINGER_TAP) : 0);
    if (want_single == have_single && want_multi == have_multi) {
        return;
    }
    if (!cb_added) {
        /* added only now: the driver (POST_KERNEL) has added its own callback long before, so ours
         * is in front of it in the list */
        gpio_init_callback(&rdy_cb, rdy_handler, BIT(pad_rdy.pin));
        if (gpio_add_callback(pad_rdy.port, &rdy_cb) == 0) {
            cb_added = true;
        } else {
            conic_zmk_log(CONIC_LOG_LEVEL_WARN, "trackpad: RDY callback not added");
        }
    }
}

#else

void conic_zmk_trackpad_set_tap(bool on) { ARG_UNUSED(on); }

#endif
