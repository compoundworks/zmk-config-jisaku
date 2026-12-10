/* 芯の中だけで使う物 */
#ifndef CONIC_INTERNAL_H
#define CONIC_INTERNAL_H

#include "conic/conic.h"

/* 固定小数点（libm を使わない） */
int32_t conic_sin_q14(int32_t deg);           /* sin(deg) * 16384 */
int32_t conic_cos_q14(int32_t deg);
int32_t conic_atan2_deg(int32_t y, int32_t x); /* 0..359（x 右・y 上・反時計回り）。0,0 は 0 */
uint32_t conic_isqrt64(uint64_t v);
int32_t conic_log2_q16(uint32_t x);           /* x >= 1 */
uint32_t conic_exp2_q16(int32_t l);           /* l <= 0 で 2^(l/65536) * 65536 */
int32_t conic_pow_permille(int32_t n, int32_t exp_permille); /* 1000 * (n/1000)^(e/1000)・n は 0..1000 */

/* パラメーター（芯の中から速く読む） */
static inline int32_t conic_p(const conic_core *c, uint16_t id) { return conic_param(c, id); }
#define CONIC_DEV_PID(dev, item) ((uint16_t)(((CONIC_PGROUP_TRACKBALL + (dev)) << 8) | (item)))
#define CONIC_ENC_PID(enc, item) ((uint16_t)(((CONIC_PGROUP_ROLLER + (enc)) << 8) | (item)))

const conic_param_desc *conic_param_desc_at(int index);
const conic_table_desc *conic_table_desc_at(int index);

/* 知らせ */
void conic_telem_input(conic_core *c, uint8_t dev, int16_t raw_x, int16_t raw_y, const conic_pointing_out *out,
                       uint32_t speed, uint32_t t);
void conic_telem_stick(conic_core *c, int16_t raw_x, int16_t raw_y, int16_t nx, int16_t ny, uint32_t t);
void conic_telem_key(conic_core *c, uint8_t position, bool pressed, uint8_t key_class, uint32_t t);
void conic_telem_encoder(conic_core *c, uint8_t enc, int8_t raw, int8_t dir, uint8_t count, uint32_t t);
void conic_telem_tick(conic_core *c, uint32_t t);
size_t conic_status_encode(conic_core *c, uint8_t *out);

/* 返事 */
void conic_send(conic_core *c, uint8_t kind, uint8_t seq, uint8_t op, uint8_t status, const uint8_t *payload, size_t len);

/* オートマウスレイヤー */
void conic_automouse_motion(conic_core *c, uint8_t dev, uint32_t magnitude, uint32_t t);
void conic_automouse_key(conic_core *c, uint8_t key_class, bool pressed, uint32_t t);
void conic_automouse_tick(conic_core *c, uint32_t t);
void conic_automouse_layer_state(conic_core *c, uint32_t layer_state);
/* KM_LAYER_REMOVE で HAL が消した後に呼ぶ（消したレイヤーの id） */
void conic_automouse_layer_removed(conic_core *c, uint8_t id);
void conic_tables_layer_removed(conic_core *c, uint8_t id);
/* ロックを使っているか（security_lock が 1 で、HAL に is_unlocked がある） */
bool conic_lock_in_use(const conic_core *c);
/* ロックの下の物（割り当て・レイヤー・表・ロックの下のパラメーター）に保存していない変更があるか */
bool conic_lock_dirty(const conic_core *c);
/* ロックが働いている（HAL に is_unlocked があり・security_lock が 1・lock_unavailable でない） */
bool conic_lock_active(const conic_core *c);
/* 今の頼みで、ロックの下の物を断るか: CONIC_ST_LOCKED・CONIC_ST_NEEDS_USB・0（受ける） */
int conic_lock_refusal(const conic_core *c);
/* HAL の binding_validate に通す（CONIC_ST_*） */
int conic_binding_check_hal(const conic_core *c, const conic_binding *b);

/* ポインティングの状態をパラメーターが変わった時に整える */
void conic_pointing_reset(conic_core *c, uint8_t dev);

/* HAL を呼ぶ時の決まり: NULL → UNSUPPORTED・負 → status */
static inline int conic_hal_status(int rc) {
    if (rc >= 0) return CONIC_ST_OK;
    if (-rc <= CONIC_ST_STORAGE) return -rc;
    return CONIC_ST_INTERNAL;
}

#endif
