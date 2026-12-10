/*
 * conic-core.wasm の外へ出す関数（libc 無しの freestanding）。
 * 受け渡しは共有の置き場（conic_sim_buffer が返す番地・CONIC_WASM_BUF バイト）を通す。
 */
#include "sim_board.h"

#define EXPORT(name) __attribute__((export_name(#name)))
#define CONIC_WASM_BUF 262144

static conic_sim sim;
static uint8_t io[CONIC_WASM_BUF];

EXPORT(conic_sim_buffer) uint8_t *w_buffer(void) { return io; }
EXPORT(conic_sim_buffer_size) uint32_t w_buffer_size(void) { return CONIC_WASM_BUF; }
EXPORT(conic_sim_init) void w_init(void) { conic_sim_init(&sim); }
/* 置き場の先頭 len バイトを受け取る */
EXPORT(conic_sim_rx) void w_rx(uint32_t len) { conic_sim_rx(&sim, io, len > CONIC_WASM_BUF ? CONIC_WASM_BUF : len); }
/* 送り出したバイトを置き場へ写して長さを返す */
EXPORT(conic_sim_tx_take) uint32_t w_tx_take(void) { return (uint32_t)conic_sim_tx_take(&sim, io, CONIC_WASM_BUF); }
EXPORT(conic_sim_advance) void w_advance(uint32_t ms) { conic_sim_advance(&sim, ms); }
EXPORT(conic_sim_now) uint32_t w_now(void) { return sim.now; }
EXPORT(conic_sim_ball) void w_ball(int32_t dx, int32_t dy) { conic_sim_ball(&sim, (int16_t)dx, (int16_t)dy); }
EXPORT(conic_sim_pad) void w_pad(int32_t dx, int32_t dy) { conic_sim_pad(&sim, (int16_t)dx, (int16_t)dy); }
EXPORT(conic_sim_key) void w_key(uint32_t pos, uint32_t pressed) { conic_sim_key(&sim, (uint8_t)pos, pressed != 0); }
EXPORT(conic_sim_stick) void w_stick(int32_t x, int32_t y) { conic_sim_stick(&sim, (int16_t)x, (int16_t)y); }
/* 右回し +・左回し -。返すのは (向き+1) << 8 | 回数 */
EXPORT(conic_sim_encoder) uint32_t w_encoder(uint32_t enc, int32_t steps) {
    conic_encoder_out o = conic_sim_encoder(&sim, (uint8_t)enc, (int8_t)steps);
    return ((uint32_t)(o.direction + 1) << 8) | o.count;
}
EXPORT(conic_sim_layer) void w_layer(uint32_t layer, uint32_t on) { conic_sim_layer(&sim, (uint8_t)layer, on != 0); }
EXPORT(conic_sim_layer_state) uint32_t w_layer_state(void) { return sim.layer_state | 1u; }
EXPORT(conic_sim_set_locked) void w_set_locked(uint32_t locked) { conic_sim_set_locked(&sim, locked != 0); }
EXPORT(conic_sim_locked) uint32_t w_locked(void) { return sim.locked ? 1u : 0u; }
/* 最後のポインティングの結果を置き場へ（mode u8, dx i16, dy i16, wheel i16, hwheel i16）。長さを返す */
EXPORT(conic_sim_last_out) uint32_t w_last_out(uint32_t dev) {
    if (dev >= CONIC_POINTER_DEVICES) return 0;
    const conic_pointing_out *o = &sim.last_out[dev];
    io[0] = o->mode;
    conic_put_u16(io + 1, (uint16_t)o->dx);
    conic_put_u16(io + 3, (uint16_t)o->dy);
    conic_put_u16(io + 5, (uint16_t)o->wheel);
    conic_put_u16(io + 7, (uint16_t)o->hwheel);
    return 9;
}
EXPORT(conic_sim_storage_export) uint32_t w_export(void) { return (uint32_t)conic_sim_storage_export(&sim, io, CONIC_WASM_BUF); }
EXPORT(conic_sim_storage_import) uint32_t w_import(uint32_t len) {
    return conic_sim_storage_import(&sim, io, len > CONIC_WASM_BUF ? CONIC_WASM_BUF : len) ? 1u : 0u;
}
