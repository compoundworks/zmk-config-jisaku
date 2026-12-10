/* 命令の振り分け */
#include <string.h>

#include "conic_internal.h"

#define MAX_LIST 32
#define KM_MAX 24

void conic_send(conic_core *c, uint8_t kind, uint8_t seq, uint8_t op, uint8_t status, const uint8_t *payload,
                size_t len) {
    if (!c->hal) return;
    /* 返事は頼みが来た通信路へ、知らせは今の相手（最後に HELLO を送った通信路）へ */
    uint8_t link = kind == CONIC_KIND_RESPONSE ? c->req_link : c->peer_link;
    if (link >= CONIC_LINK_COUNT) return; /* 今の相手なし: 知らせは出さない */
    if (!c->hal->tx_link && (!c->hal->tx || link != CONIC_LINK_USB)) return;
    size_t n = conic_packet_build(kind, seq, op, status, payload, len, c->tx_frame, sizeof(c->tx_frame));
    if (!n) return;
    if (c->hal->tx_link) c->hal->tx_link(c->hal->ctx, link, c->tx_frame, n);
    else c->hal->tx(c->hal->ctx, c->tx_frame, n);
}

void conic_send_event(conic_core *c, uint8_t op, const uint8_t *payload, size_t len) {
    conic_send(c, CONIC_KIND_EVENT, 0, op, 0, payload, len);
}

void conic_rx_from(conic_core *c, uint8_t link, const uint8_t *data, size_t len) {
    if (link >= CONIC_LINK_COUNT) return;
    conic_packet p;
    for (size_t i = 0; i < len; i++) {
        if (conic_frame_reader_push(&c->readers[link], data[i], &p)) conic_handle_packet_from(c, link, &p);
    }
}

void conic_rx(conic_core *c, const uint8_t *data, size_t len) { conic_rx_from(c, CONIC_LINK_USB, data, len); }

uint8_t conic_peer_link(const conic_core *c) { return c->peer_link; }

static uint32_t now(conic_core *c) { return c->hal && c->hal->now_ms ? c->hal->now_ms(c->hal->ctx) : c->now; }

size_t conic_status_encode(conic_core *c, uint8_t *o) {
    conic_device_status ds;
    memset(&ds, 0, sizeof(ds));
    ds.battery_left = ds.battery_right = 255;
    if (c->hal && c->hal->device_status) c->hal->device_status(c->hal->ctx, &ds);
    uint32_t ls = c->hal && c->hal->layer_state ? c->hal->layer_state(c->hal->ctx) : 1;
    uint8_t ids[CONIC_LAYER_CAPACITY];
    uint8_t top = conic_layers_top_down(c, ls, ids) ? ids[0] : 0; /* 並び順で一番上の効いているレイヤーの id */
    uint16_t unsaved = conic_unsaved_count(c);
    uint8_t flags = (uint8_t)((unsaved ? 1 : 0) | (ds.usb_connected ? 2 : 0) | (ds.ble_connected ? 4 : 0) |
                              (ds.left_connected ? 8 : 0) | ((c->hal && (c->hal->caps & CONIC_CAP_SIMULATOR)) ? 16 : 0) |
                              (conic_is_locked(c) ? 32 : 0) | (c->load_dropped ? 64 : 0) |
                              (c->lock_unavailable ? 128 : 0));
    o[0] = flags;
    o[1] = top;
    conic_put_u32(o + 2, ls);
    o[6] = ds.output;
    o[7] = ds.bt_profile;
    o[8] = ds.battery_right;
    o[9] = ds.battery_left;
    conic_put_u16(o + 10, unsaved);
    conic_put_u32(o + 12, now(c));
    return 16;
}

/* ---------------------------------------------------------------- 命令ごと */

static int op_hello(conic_core *c, const conic_packet *p, size_t *n) {
    (void)p;
    uint8_t *o = c->resp;
    conic_put_u16(o, CONIC_PROTOCOL_VERSION);
    conic_put_u32(o + 2, CONIC_SCHEMA_HASH);
    o[6] = CONIC_FW_MAJOR;
    o[7] = CONIC_FW_MINOR;
    o[8] = CONIC_FW_PATCH;
    uint32_t caps = c->hal ? c->hal->caps : 0;
    caps |= CONIC_CAP_TABLES | CONIC_CAP_TELEMETRY;
    if (c->hal && c->hal->km_get) caps |= CONIC_CAP_KEYMAP;
    if (c->hal && c->hal->layer_add) caps |= CONIC_CAP_LAYER_EDIT;
    if (c->hal && c->hal->bt_select) caps |= CONIC_CAP_BLUETOOTH;
    if (c->hal && c->hal->is_unlocked) caps |= CONIC_CAP_LOCKING;
    if (c->hal && c->hal->tx_link) caps |= CONIC_CAP_LINK_BLE;
    conic_put_u32(o + 9, caps);
    conic_put_u16(o + 13, CONIC_PARAM_COUNT);
    o[15] = CONIC_TABLE_COUNT;
    o[16] = CONIC_KEY_COUNT;
    o[17] = CONIC_LAYER_CAPACITY;
    int bc = c->hal && c->hal->behavior_count ? c->hal->behavior_count(c->hal->ctx) : 0;
    conic_put_u16(o + 18, (uint16_t)(bc < 0 ? 0 : bc));
    conic_put_u16(o + 20, CONIC_MAX_PAYLOAD);
    memset(o + 22, 0, 8);
    uint8_t raw[8] = {0};
    if (c->hal && c->hal->device_uid && c->hal->device_uid(c->hal->ctx, raw) >= 0) {
        /* 生の番号（チップの番号）をそのまま出さず、FNV-1a 64 で混ぜる。キーボードごとに違い、毎回同じ */
        uint64_t h = 0xCBF29CE484222325ull;
        for (int i = 0; i < 8; i++) {
            h ^= raw[i];
            h *= 0x100000001B3ull;
        }
        for (int i = 0; i < 8; i++) o[22 + i] = (uint8_t)(h >> (8 * i));
    }
    *n = 30;
    return CONIC_ST_OK;
}

static int op_status(conic_core *c, const conic_packet *p, size_t *n) {
    (void)p;
    *n = conic_status_encode(c, c->resp);
    return CONIC_ST_OK;
}

static int op_param_desc(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 2) return CONIC_ST_BAD_ARGS;
    uint16_t start = conic_get_u16(p->payload);
    if (start > CONIC_PARAM_COUNT) return CONIC_ST_OUT_OF_RANGE;
    uint8_t *o = c->resp;
    conic_put_u16(o, CONIC_PARAM_COUNT);
    size_t pos = 3;
    uint8_t cnt = 0;
    for (uint16_t i = start; i < CONIC_PARAM_COUNT && pos + 16 <= CONIC_MAX_PAYLOAD; i++, cnt++) {
        const conic_param_desc *d = conic_param_desc_at(i);
        conic_put_u16(o + pos, d->id);
        o[pos + 2] = d->type;
        o[pos + 3] = d->flags;
        conic_put_u32(o + pos + 4, (uint32_t)d->min);
        conic_put_u32(o + pos + 8, (uint32_t)d->max);
        conic_put_u32(o + pos + 12, (uint32_t)d->def);
        pos += 16;
    }
    o[2] = cnt;
    *n = pos;
    return CONIC_ST_OK;
}

static int param_get(conic_core *c, const conic_packet *p, size_t *n, bool saved) {
    if (p->len < 1) return CONIC_ST_BAD_ARGS;
    uint8_t cnt = p->payload[0];
    if (cnt > MAX_LIST || p->len != 1 + 2u * cnt) return CONIC_ST_BAD_ARGS;
    uint8_t *o = c->resp;
    o[0] = cnt;
    size_t pos = 1;
    for (uint8_t i = 0; i < cnt; i++) {
        uint16_t id = conic_get_u16(p->payload + 1 + 2 * i);
        int idx = conic_param_index(id);
        conic_put_u16(o + pos, id);
        o[pos + 2] = idx < 0 ? CONIC_ST_NOT_FOUND : CONIC_ST_OK;
        conic_put_u32(o + pos + 3, idx < 0 ? 0 : (uint32_t)(saved ? c->param_saved[idx] : c->param_cur[idx]));
        pos += 7;
    }
    *n = pos;
    return CONIC_ST_OK;
}

static int op_param_get(conic_core *c, const conic_packet *p, size_t *n) { return param_get(c, p, n, false); }
static int op_param_get_saved(conic_core *c, const conic_packet *p, size_t *n) { return param_get(c, p, n, true); }

static int op_param_get_range(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 4) return CONIC_ST_BAD_ARGS;
    uint16_t first = conic_get_u16(p->payload), last = conic_get_u16(p->payload + 2);
    if (first > last) return CONIC_ST_BAD_ARGS;
    uint8_t *o = c->resp;
    size_t pos = 3;
    uint8_t cnt = 0;
    uint16_t next = 0xFFFF;
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        uint16_t id = conic_param_desc_at(i)->id;
        if (id < first || id > last) continue;
        if (pos + 6 > CONIC_MAX_PAYLOAD) { next = id; break; }
        conic_put_u16(o + pos, id);
        conic_put_u32(o + pos + 2, (uint32_t)c->param_cur[i]);
        pos += 6;
        cnt++;
    }
    conic_put_u16(o, next);
    o[2] = cnt;
    *n = pos;
    return CONIC_ST_OK;
}

static int op_param_set(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len < 1) return CONIC_ST_BAD_ARGS;
    uint8_t cnt = p->payload[0];
    if (cnt > MAX_LIST || p->len != 1 + 6u * cnt) return CONIC_ST_BAD_ARGS;
    uint8_t *o = c->resp;
    o[0] = cnt;
    size_t pos = 1;
    int first_err = CONIC_ST_OK;
    for (uint8_t i = 0; i < cnt; i++) {
        const uint8_t *q = p->payload + 1 + 6 * i;
        uint16_t id = conic_get_u16(q);
        int32_t v = (int32_t)conic_get_u32(q + 2);
        bool lp = conic_param_needs_unlock(id) && conic_param_index(id) >= 0;
        int32_t before = lp ? conic_param(c, id) : 0;
        int refuse = lp && v != before ? conic_lock_refusal(c) : CONIC_ST_OK;
        int st = refuse ? refuse /* ロックの下のパラメーターはロック中（と、ロックの無い時の Bluetooth）は変えられない */
                        : conic_param_set(c, id, v);
        if (lp && st == CONIC_ST_OK && conic_param(c, id) != before) c->lock_param_changed = true;
        if (st && !first_err) first_err = st;
        int idx = conic_param_index(id);
        conic_put_u16(o + pos, id);
        o[pos + 2] = (uint8_t)st;
        conic_put_u32(o + pos + 3, idx < 0 ? 0 : (uint32_t)c->param_cur[idx]);
        pos += 7;
    }
    *n = pos;
    return first_err;
}

static int op_param_reset(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len < 1) return CONIC_ST_BAD_ARGS;
    uint8_t cnt = p->payload[0];
    if (cnt > MAX_LIST || p->len != 1 + 2u * cnt) return CONIC_ST_BAD_ARGS;
    uint16_t done = 0;
    int first_err = CONIC_ST_OK;
    int refuse = conic_lock_refusal(c);
    if (cnt == 0) {
        /* 全部: 断る時（ロック中・ロックの無い時の Bluetooth）に、ロックの下のパラメーターのどれかが既定と違えば、
         * 何も変えずに断る */
        for (int i = 0; i < CONIC_PARAM_COUNT && refuse; i++) {
            const conic_param_desc *d = conic_param_desc_at(i);
            if (conic_param_needs_unlock(d->id) && c->param_cur[i] != d->def) {
                conic_put_u16(c->resp, 0);
                *n = 2;
                return refuse;
            }
        }
        for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
            const conic_param_desc *d = conic_param_desc_at(i);
            if (c->param_cur[i] != d->def) {
                done++;
                if (conic_param_needs_unlock(d->id)) c->lock_param_changed = true;
            }
            conic_param_set(c, d->id, d->def);
        }
    } else {
        for (uint8_t i = 0; i < cnt; i++) {
            uint16_t id = conic_get_u16(p->payload + 1 + 2 * i);
            int idx = conic_param_index(id);
            if (idx < 0) {
                if (!first_err) first_err = CONIC_ST_NOT_FOUND;
                continue;
            }
            int32_t def = conic_param_desc_at(idx)->def;
            if (conic_param_needs_unlock(id) && conic_param(c, id) != def) {
                if (refuse) { /* その1件だけ変えない */
                    if (!first_err) first_err = refuse;
                    continue;
                }
                c->lock_param_changed = true;
            }
            conic_param_set(c, id, def);
            done++;
        }
    }
    conic_put_u16(c->resp, done);
    *n = 2;
    return first_err;
}

static int op_save(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len) return CONIC_ST_BAD_ARGS;
    uint16_t w = 0;
    uint32_t t = now(c);
    if (c->saved_once && t - c->last_save_t < CONIC_SAVE_MIN_INTERVAL_MS) { /* 早すぎる SAVE は書かない */
        conic_put_u16(c->resp, 0);
        *n = 2;
        return CONIC_ST_BUSY;
    }
    c->saved_once = true;
    c->last_save_t = t;
    int st = conic_save(c, &w);
    conic_put_u16(c->resp, w);
    *n = 2;
    return st;
}

static int op_discard(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len) return CONIC_ST_BAD_ARGS;
    uint16_t r = 0;
    int st = conic_discard(c, &r); /* ロック中はロックの下のパラメーターを始めから対象にしない（conic_discard の中） */
    conic_put_u16(c->resp, r);
    *n = 2;
    return st;
}

static int op_factory(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (p->len != 4) return CONIC_ST_BAD_ARGS;
    uint32_t scope = conic_get_u32(p->payload);
    if (scope == 0 || (scope & ~0xFu)) return CONIC_ST_OUT_OF_RANGE;
    return conic_factory_reset(c, scope);
}

#define UNSAVED_MAX ((CONIC_MAX_PAYLOAD - 5) / 4)

static int op_unsaved_list(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 2) return CONIC_ST_BAD_ARGS;
    uint16_t start = conic_get_u16(p->payload), total = 0;
    conic_unsaved_item items[UNSAVED_MAX];
    uint16_t cnt = conic_unsaved_list(c, start, items, UNSAVED_MAX, &total);
    if (start > total) return CONIC_ST_OUT_OF_RANGE;
    uint8_t *o = c->resp;
    conic_put_u16(o, total);
    conic_put_u16(o + 2, (uint16_t)(start + cnt < total ? start + cnt : 0xFFFF));
    o[4] = (uint8_t)cnt;
    for (uint16_t i = 0; i < cnt; i++) {
        o[5 + 4 * i] = items[i].kind;
        o[6 + 4 * i] = items[i].table;
        conic_put_u16(o + 7 + 4 * i, items[i].id);
    }
    *n = 5u + 4u * cnt;
    return CONIC_ST_OK;
}

/* ---------------------------------------------------------------- 割り当て */

static int layer_total(conic_core *c) {
    return c->hal->layer_count ? c->hal->layer_count(c->hal->ctx) : CONIC_LAYER_CAPACITY;
}

static int op_km_behaviors(conic_core *c, const conic_packet *p, size_t *n) {
    if (!c->hal->behavior_count || !c->hal->behavior_info) return CONIC_ST_UNSUPPORTED;
    if (p->len != 2) return CONIC_ST_BAD_ARGS;
    uint16_t start = conic_get_u16(p->payload);
    int total = c->hal->behavior_count(c->hal->ctx);
    if (total < 0) return conic_hal_status(total);
    if (start > total) return CONIC_ST_OUT_OF_RANGE;
    uint8_t *o = c->resp;
    conic_put_u16(o, (uint16_t)total);
    size_t pos = 3;
    uint8_t cnt = 0;
    for (uint16_t i = start; i < total; i++) {
        conic_behavior_info bi;
        memset(&bi, 0, sizeof(bi));
        int rc = c->hal->behavior_info(c->hal->ctx, i, &bi);
        if (rc < 0) return conic_hal_status(rc);
        size_t len = bi.name ? strlen(bi.name) : 0;
        if (len > CONIC_MAX_PAYLOAD - 7) len = CONIC_MAX_PAYLOAD - 7; /* 1件は必ず入る（進まない返事を返さない） */
        if (pos + 4 + len > CONIC_MAX_PAYLOAD) break;
        conic_put_u16(o + pos, bi.id);
        o[pos + 2] = bi.param_count;
        o[pos + 3] = (uint8_t)len;
        if (len) memcpy(o + pos + 4, bi.name, len);
        pos += 4 + len;
        cnt++;
    }
    o[2] = cnt;
    *n = pos;
    return CONIC_ST_OK;
}

static int op_km_get(conic_core *c, const conic_packet *p, size_t *n) {
    if (!c->hal->km_get) return CONIC_ST_UNSUPPORTED;
    if (p->len != 3) return CONIC_ST_BAD_ARGS;
    uint8_t layer = p->payload[0], start = p->payload[1], cnt = p->payload[2];
    if (cnt > KM_MAX) return CONIC_ST_BAD_ARGS;
    if (start >= CONIC_KEY_COUNT) return CONIC_ST_OUT_OF_RANGE;
    if (!conic_layer_exists(c, layer)) return CONIC_ST_NOT_FOUND; /* layer はレイヤーの id */
    if (start + cnt > CONIC_KEY_COUNT) cnt = (uint8_t)(CONIC_KEY_COUNT - start);
    uint8_t *o = c->resp;
    o[0] = layer;
    o[1] = start;
    o[2] = cnt;
    for (uint8_t i = 0; i < cnt; i++) {
        conic_binding b;
        int rc = c->hal->km_get(c->hal->ctx, layer, (uint8_t)(start + i), &b);
        if (rc < 0) return conic_hal_status(rc);
        conic_write_binding(o + 3 + 10 * i, &b);
    }
    *n = 3 + 10u * cnt;
    return CONIC_ST_OK;
}

static int op_km_set(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->km_set) return CONIC_ST_UNSUPPORTED;
    if (p->len < 3) return CONIC_ST_BAD_ARGS;
    uint8_t layer = p->payload[0], start = p->payload[1], cnt = p->payload[2];
    if (cnt == 0 || cnt > KM_MAX || p->len != 3 + 10u * cnt) return CONIC_ST_BAD_ARGS;
    if (start + cnt > CONIC_KEY_COUNT) return CONIC_ST_OUT_OF_RANGE;
    if (!conic_layer_exists(c, layer)) return CONIC_ST_NOT_FOUND; /* layer はレイヤーの id */
    for (uint8_t i = 0; i < cnt; i++) {
        conic_binding b = conic_read_binding(p->payload + 3 + 10 * i);
        if (b.behavior != CONIC_BEHAVIOR_NONE && !conic_behavior_exists(c, b.behavior)) return CONIC_ST_OUT_OF_RANGE;
        int vs = conic_binding_check_hal(c, &b);
        if (vs) return vs;
    }
    /* 前の割り当てを返事の置き場（KM_SET の返事は空なので使える・10 バイト × 24 = 240）に写しておき、
     * 途中で HAL が失敗したら、この依頼で書いた分を元に戻す */
    bool can_undo = c->hal->km_get != NULL;
    for (uint8_t i = 0; i < cnt && can_undo; i++) {
        conic_binding old;
        if (c->hal->km_get(c->hal->ctx, layer, (uint8_t)(start + i), &old) < 0) can_undo = false;
        else conic_write_binding(c->resp + 10 * i, &old);
    }
    for (uint8_t i = 0; i < cnt; i++) {
        conic_binding b = conic_read_binding(p->payload + 3 + 10 * i);
        int rc = c->hal->km_set(c->hal->ctx, layer, (uint8_t)(start + i), &b);
        if (rc < 0) {
            for (uint8_t k = 0; k < i && can_undo; k++) {
                conic_binding old = conic_read_binding(c->resp + 10 * k);
                c->hal->km_set(c->hal->ctx, layer, (uint8_t)(start + k), &old);
            }
            return conic_hal_status(rc);
        }
    }
    return CONIC_ST_OK;
}

static int op_layer_info(conic_core *c, const conic_packet *p, size_t *n) {
    if (!c->hal->layer_info) return CONIC_ST_UNSUPPORTED;
    if (p->len > 1) return CONIC_ST_BAD_ARGS;
    uint8_t index = p->len ? p->payload[0] : 0;
    int total = layer_total(c);
    if (index >= total) return CONIC_ST_OUT_OF_RANGE;
    conic_layer_info li;
    memset(&li, 0, sizeof(li));
    int rc = c->hal->layer_info(c->hal->ctx, index, &li);
    if (rc < 0) return conic_hal_status(rc);
    uint8_t *o = c->resp;
    o[0] = (uint8_t)total;
    o[1] = CONIC_LAYER_CAPACITY;
    o[2] = index;
    o[3] = li.id;
    uint8_t len = li.name ? li.name_len : 0;
    if (len > 200) len = 200;
    o[4] = len;
    if (len) memcpy(o + 5, li.name, len);
    *n = 5u + len;
    return CONIC_ST_OK;
}

static int op_layer_set_name(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->layer_set_name) return CONIC_ST_UNSUPPORTED;
    if (p->len < 2 || p->len != 2u + p->payload[1]) return CONIC_ST_BAD_ARGS;
    /* 頼みはレイヤーの id。HAL は並び順の index で受けるので直して呼ぶ */
    int index = conic_layer_index_of(c, p->payload[0]);
    if (index < 0) return CONIC_ST_NOT_FOUND;
    return conic_hal_status(c->hal->layer_set_name(c->hal->ctx, (uint8_t)index, (const char *)p->payload + 2, p->payload[1]));
}

static int op_layer_move(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->layer_move) return CONIC_ST_UNSUPPORTED;
    if (p->len != 2) return CONIC_ST_BAD_ARGS;
    int total = layer_total(c);
    if (p->payload[0] >= total || p->payload[1] >= total) return CONIC_ST_OUT_OF_RANGE;
    int st = conic_hal_status(c->hal->layer_move(c->hal->ctx, p->payload[0], p->payload[1]));
    conic_on_layer_order_changed(c);
    conic_status_poll(c);
    return st;
}

static int op_layer_add(conic_core *c, const conic_packet *p, size_t *n) {
    if (!c->hal->layer_add) return CONIC_ST_UNSUPPORTED;
    if (p->len) return CONIC_ST_BAD_ARGS;
    if (layer_total(c) >= CONIC_LAYER_CAPACITY) return CONIC_ST_NO_SPACE;
    int rc = c->hal->layer_add(c->hal->ctx);
    conic_on_layer_order_changed(c);
    if (rc < 0) return conic_hal_status(rc);
    if (rc >= c->layer_order_count) return CONIC_ST_INTERNAL;
    c->resp[0] = (uint8_t)rc;
    c->resp[1] = c->layer_order[rc];
    *n = 2;
    return CONIC_ST_OK;
}

static int op_layer_remove(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->layer_remove) return CONIC_ST_UNSUPPORTED;
    if (p->len != 1) return CONIC_ST_BAD_ARGS;
    if (p->payload[0] >= layer_total(c)) return CONIC_ST_OUT_OF_RANGE;
    if (layer_total(c) <= 1) return CONIC_ST_BUSY;
    conic_on_layer_order_changed(c);
    if (p->payload[0] >= c->layer_order_count) return CONIC_ST_OUT_OF_RANGE;
    uint8_t id = c->layer_order[p->payload[0]];
    if (id == 0) return CONIC_ST_BUSY; /* 既定のレイヤー（id 0）は消せない */
    int rc = c->hal->layer_remove(c->hal->ctx, p->payload[0]);
    if (rc < 0) {
        conic_on_layer_order_changed(c);
        return conic_hal_status(rc);
    }
    conic_automouse_layer_removed(c, id);
    conic_tables_layer_removed(c, id);
    conic_on_layer_order_changed(c);
    conic_status_poll(c);
    return CONIC_ST_OK;
}

/* ---------------------------------------------------------------- 表 */

static int op_table_info(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len) return CONIC_ST_BAD_ARGS;
    uint8_t *o = c->resp;
    o[0] = CONIC_TABLE_COUNT;
    size_t pos = 1;
    for (int i = 0; i < CONIC_TABLE_COUNT; i++) {
        const conic_table_desc *t = conic_table_desc_at(i);
        o[pos] = t->id;
        conic_put_u16(o + pos + 1, t->count);
        conic_put_u16(o + pos + 3, t->entry_min);
        conic_put_u16(o + pos + 5, t->entry_max);
        pos += 7;
    }
    *n = pos;
    return CONIC_ST_OK;
}

static int op_table_get(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 3) return CONIC_ST_BAD_ARGS;
    uint8_t table = p->payload[0];
    uint16_t index = conic_get_u16(p->payload + 1);
    const uint8_t *data;
    int len = conic_table_get(c, table, index, &data);
    if (len < 0) return -len;
    c->resp[0] = table;
    conic_put_u16(c->resp + 1, index);
    memcpy(c->resp + 3, data, (size_t)len);
    *n = 3u + (size_t)len;
    return CONIC_ST_OK;
}

static int op_table_get_saved(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 3) return CONIC_ST_BAD_ARGS;
    uint8_t table = p->payload[0];
    uint16_t index = conic_get_u16(p->payload + 1);
    const uint8_t *data;
    int len = conic_table_get_saved(c, table, index, &data);
    if (len < 0) return -len;
    c->resp[0] = table;
    conic_put_u16(c->resp + 1, index);
    memcpy(c->resp + 3, data, (size_t)len);
    *n = 3u + (size_t)len;
    return CONIC_ST_OK;
}

static int op_table_get_range(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 5) return CONIC_ST_BAD_ARGS;
    uint8_t table = p->payload[0];
    uint16_t start = conic_get_u16(p->payload + 1), count = conic_get_u16(p->payload + 3);
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return CONIC_ST_NOT_FOUND;
    if (start > t->count) return CONIC_ST_OUT_OF_RANGE;
    uint8_t *o = c->resp;
    size_t pos = 4;
    uint16_t i = start, cnt = 0;
    while (i < t->count && (count == 0 || cnt < count) && cnt < 255) {
        const uint8_t *data;
        int len = conic_table_get(c, table, i, &data);
        if (len < 0) return -len;
        if (conic_table_is_empty_entry(table, data, (size_t)len)) len = 0; /* 空の1件は長さ 0 で短く */
        if (pos + 3 + (size_t)len > CONIC_MAX_PAYLOAD) break;
        conic_put_u16(o + pos, i);
        o[pos + 2] = (uint8_t)len;
        if (len) memcpy(o + pos + 3, data, (size_t)len);
        pos += 3u + (size_t)len;
        i++;
        cnt++;
    }
    o[0] = table;
    conic_put_u16(o + 1, i < t->count ? i : 0xFFFF);
    o[3] = (uint8_t)cnt;
    *n = pos;
    return CONIC_ST_OK;
}

static int op_table_reset(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (p->len != 3) return CONIC_ST_BAD_ARGS;
    return conic_table_reset(c, p->payload[0], conic_get_u16(p->payload + 1));
}

static int op_table_set(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (p->len < 3) return CONIC_ST_BAD_ARGS;
    return conic_table_set(c, p->payload[0], conic_get_u16(p->payload + 1), p->payload + 3, p->len - 3u);
}

static int op_table_clear(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (p->len != 3) return CONIC_ST_BAD_ARGS;
    return conic_table_clear(c, p->payload[0], conic_get_u16(p->payload + 1));
}

/* ---------------------------------------------------------------- 知らせ・本体 */

static int op_telemetry_set(conic_core *c, const conic_packet *p, size_t *n) {
    if (p->len != 6) return CONIC_ST_BAD_ARGS;
    uint32_t mask = conic_get_u32(p->payload);
    uint16_t iv = conic_get_u16(p->payload + 4);
    if (mask & ~0x3Fu) return CONIC_ST_OUT_OF_RANGE;
    if (iv < 16) iv = 16;
    if (conic_is_locked(c)) mask &= ~(uint32_t)CONIC_TELEM_KEY; /* ロック中は押したキーの位置を送らない */
    c->telem_mask = mask;
    c->telem_interval = iv;
    c->telem_set_t = now(c);
    c->status_valid = false;
    conic_put_u32(c->resp, mask);
    conic_put_u16(c->resp + 4, iv);
    *n = 6;
    return CONIC_ST_OK;
}

static int op_reboot(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->reboot) return CONIC_ST_UNSUPPORTED;
    if (p->len != 2) return CONIC_ST_BAD_ARGS;
    if (p->payload[0] > CONIC_REBOOT_TARGET_BOTH || p->payload[1] > CONIC_REBOOT_MODE_BOOTLOADER) return CONIC_ST_OUT_OF_RANGE;
    return conic_hal_status(c->hal->reboot(c->hal->ctx, p->payload[0], p->payload[1]));
}

static int op_bt_select(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->bt_select) return CONIC_ST_UNSUPPORTED;
    if (p->len != 1) return CONIC_ST_BAD_ARGS;
    if (p->payload[0] >= CONIC_BT_PROFILES) return CONIC_ST_OUT_OF_RANGE;
    return conic_hal_status(c->hal->bt_select(c->hal->ctx, p->payload[0]));
}

static int op_bt_clear(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->bt_clear) return CONIC_ST_UNSUPPORTED;
    if (p->len != 1) return CONIC_ST_BAD_ARGS;
    if (p->payload[0] >= CONIC_BT_PROFILES && p->payload[0] != 0xFF) return CONIC_ST_OUT_OF_RANGE;
    return conic_hal_status(c->hal->bt_clear(c->hal->ctx, p->payload[0]));
}

static int op_bt_info(conic_core *c, const conic_packet *p, size_t *n) {
    if (!c->hal->bt_info) return CONIC_ST_UNSUPPORTED;
    if (p->len) return CONIC_ST_BAD_ARGS;
    conic_device_status ds;
    memset(&ds, 0, sizeof(ds));
    if (c->hal->device_status) c->hal->device_status(c->hal->ctx, &ds);
    uint8_t *o = c->resp;
    o[0] = ds.bt_profile;
    o[1] = CONIC_BT_PROFILES;
    for (uint8_t i = 0; i < CONIC_BT_PROFILES; i++) {
        conic_bt_info bi;
        memset(&bi, 0, sizeof(bi));
        int rc = c->hal->bt_info(c->hal->ctx, i, &bi);
        if (rc < 0) return conic_hal_status(rc);
        uint8_t *q = o + 2 + 8 * i;
        q[0] = bi.connected;
        q[1] = bi.bonded;
        if (conic_is_locked(c)) memset(q + 2, 0, 6); /* ロック中は番地を出さない */
        else memcpy(q + 2, bi.addr, 6);
    }
    *n = 2 + 8 * CONIC_BT_PROFILES;
    return CONIC_ST_OK;
}

static int op_output_select(conic_core *c, const conic_packet *p, size_t *n) {
    (void)n;
    if (!c->hal->output_select) return CONIC_ST_UNSUPPORTED;
    if (p->len != 1) return CONIC_ST_BAD_ARGS;
    if (p->payload[0] > CONIC_OUTPUT_BLE) return CONIC_ST_OUT_OF_RANGE;
    return conic_hal_status(c->hal->output_select(c->hal->ctx, p->payload[0]));
}

typedef int (*op_fn)(conic_core *c, const conic_packet *p, size_t *n);

static const struct {
    uint8_t op;
    op_fn fn;
} ops[] = {
    {CONIC_OP_HELLO, op_hello},
    {CONIC_OP_STATUS_GET, op_status},
    {CONIC_OP_PARAM_DESC, op_param_desc},
    {CONIC_OP_PARAM_GET, op_param_get},
    {CONIC_OP_PARAM_GET_RANGE, op_param_get_range},
    {CONIC_OP_PARAM_GET_SAVED, op_param_get_saved},
    {CONIC_OP_UNSAVED_LIST, op_unsaved_list},
    {CONIC_OP_TABLE_GET_SAVED, op_table_get_saved},
    {CONIC_OP_TABLE_GET_RANGE, op_table_get_range},
    {CONIC_OP_TABLE_RESET, op_table_reset},
    {CONIC_OP_PARAM_SET, op_param_set},
    {CONIC_OP_PARAM_RESET, op_param_reset},
    {CONIC_OP_SAVE, op_save},
    {CONIC_OP_DISCARD, op_discard},
    {CONIC_OP_FACTORY_RESET, op_factory},
    {CONIC_OP_KM_BEHAVIORS, op_km_behaviors},
    {CONIC_OP_KM_GET, op_km_get},
    {CONIC_OP_KM_SET, op_km_set},
    {CONIC_OP_KM_LAYER_INFO, op_layer_info},
    {CONIC_OP_KM_LAYER_SET_NAME, op_layer_set_name},
    {CONIC_OP_KM_LAYER_MOVE, op_layer_move},
    {CONIC_OP_KM_LAYER_ADD, op_layer_add},
    {CONIC_OP_KM_LAYER_REMOVE, op_layer_remove},
    {CONIC_OP_TABLE_INFO, op_table_info},
    {CONIC_OP_TABLE_GET, op_table_get},
    {CONIC_OP_TABLE_SET, op_table_set},
    {CONIC_OP_TABLE_CLEAR, op_table_clear},
    {CONIC_OP_TELEMETRY_SET, op_telemetry_set},
    {CONIC_OP_REBOOT, op_reboot},
    {CONIC_OP_BT_SELECT, op_bt_select},
    {CONIC_OP_BT_CLEAR, op_bt_clear},
    {CONIC_OP_BT_INFO, op_bt_info},
    {CONIC_OP_OUTPUT_SELECT, op_output_select},
};

void conic_forget_last_request(conic_core *c) {
    c->last_req.valid = false;
    for (int i = 0; i < CONIC_LINK_COUNT; i++) c->link_req[i].valid = false;
}

void conic_set_lock_unavailable(conic_core *c, bool unavailable) {
    if (c->lock_unavailable == unavailable) return;
    c->lock_unavailable = unavailable;
    conic_status_poll(c); /* 知らせを流していれば EV_STATUS */
}

bool conic_lock_in_use(const conic_core *c) {
    return c->hal && c->hal->is_unlocked && conic_param(c, CONIC_PID_SYSTEM_SECURITY_LOCK) != 0;
}

bool conic_lock_active(const conic_core *c) { return conic_lock_in_use(c) && !c->lock_unavailable; }

int conic_lock_refusal(const conic_core *c) {
    if (conic_is_locked(c)) return CONIC_ST_LOCKED;
    /* Bluetooth はペアリング済みなら離れた所からも届く: ロックが働いていない時は、ロックの下の物を受けない */
    if (c->req_link == CONIC_LINK_BLE && !conic_lock_active(c)) return CONIC_ST_NEEDS_USB;
    return CONIC_ST_OK;
}

bool conic_is_locked(const conic_core *c) { return conic_lock_in_use(c) && !c->hal->is_unlocked(c->hal->ctx); }

void conic_link_closed_on(conic_core *c, uint8_t link) {
    if (link >= CONIC_LINK_COUNT) return;
    conic_frame_reader_init(&c->readers[link]);
    c->link_req[link].valid = false; /* 送り直しの覚えもここで消す */
    if (c->peer_link == link) {      /* 今の相手が閉じた: 知らせを止める */
        c->peer_link = CONIC_LINK_NONE;
        c->telem_mask = 0;
    }
}

void conic_link_closed(conic_core *c) { conic_link_closed_on(c, CONIC_LINK_USB); }

void conic_on_lock_changed(conic_core *c) {
    conic_forget_last_request(c); /* 送り直しで、ロックの判定の前の返事を返さない */
    if (conic_is_locked(c)) c->telem_mask &= ~(uint32_t)CONIC_TELEM_KEY;
    conic_status_poll(c);
}

int conic_binding_check_hal(const conic_core *c, const conic_binding *b) {
    if (!c->hal || !c->hal->binding_validate || b->behavior == CONIC_BEHAVIOR_NONE) return CONIC_ST_OK;
    int rc = c->hal->binding_validate(c->hal->ctx, b);
    if (rc == 0) return CONIC_ST_OK;
    return rc < 0 ? conic_hal_status(rc) : CONIC_ST_OUT_OF_RANGE;
}

void conic_handle_packet(conic_core *c, const conic_packet *p) { conic_handle_packet_from(c, CONIC_LINK_USB, p); }

void conic_handle_packet_from(conic_core *c, uint8_t link, const conic_packet *p) {
    if (p->kind != CONIC_KIND_REQUEST || !c->hal || link >= CONIC_LINK_COUNT) return;
    c->req_link = link;
    if (p->len > CONIC_MAX_PAYLOAD) {
        conic_send(c, CONIC_KIND_RESPONSE, p->seq, p->op, CONIC_ST_BAD_ARGS, NULL, 0);
        return;
    }
    /* 送り直し: 直前と同じ seq・op・中身なら実行せず、前の返事（resp に残っている）を送り直す。
     * seq 0 は見ない。HELLO はいつも実行し、覚えを消す（つなぎ直した直後の偶然の一致を避ける） */
    uint16_t crc = conic_crc16(p->payload, p->len);
    if (p->op == CONIC_OP_HELLO) {
        c->link_req[link].valid = false;
        c->telem_mask = 0;     /* つなぎ直した相手に前の知らせを流し続けない */
        c->peer_link = link;   /* 今の相手はこの通信路（知らせはここだけへ） */
        /* 新しくつないだ相手は必ず HELLO を送る: ロックを閉じる（ポートの開け閉めを見逃しても外れたままにしない） */
        if (conic_lock_in_use(c) && c->hal->lock_close) {
            bool was_locked = conic_is_locked(c);
            c->hal->lock_close(c->hal->ctx);
            if (!was_locked && conic_is_locked(c)) conic_on_lock_changed(c);
        }
    }
    /* 送り直しの覚えは通信路ごと。返事の中身の置き場（resp）は1つなので、別の通信路の頼みで上書きされていたら、
     * 中身のある返事は送り直せない: 実行し直さず BUSY を返す（アプリは新しい seq で頼み直す） */
    if (p->seq != 0 && c->link_req[link].valid && c->link_req[link].seq == p->seq && c->link_req[link].op == p->op &&
        c->link_req[link].req_crc == crc) {
        if (c->link_req[link].resp_len && c->resp_link != link)
            conic_send(c, CONIC_KIND_RESPONSE, p->seq, p->op, CONIC_ST_BUSY, NULL, 0);
        else
            conic_send(c, CONIC_KIND_RESPONSE, p->seq, p->op, c->link_req[link].status, c->resp, c->link_req[link].resp_len);
        return;
    }
    size_t n = 0;
    int st = CONIC_ST_UNKNOWN_OP;
    bool locked = conic_is_locked(c);
    int refuse = conic_lock_refusal(c); /* LOCKED（ロック中）・NEEDS_USB（ロックの無い時の Bluetooth）・0 */
    c->lock_param_changed = false;
    if (refuse && conic_op_needs_unlock(p->op)) {
        st = refuse; /* 実行しない */
    } else if (refuse && conic_op_locked_when_dirty(p->op) && conic_lock_dirty(c)) {
        st = refuse; /* ロックの下の保存していない変更を、確定・破棄させない */
    } else {
        for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
            if (ops[i].op == p->op) {
                st = ops[i].fn(c, p, &n);
                break;
            }
        }
    }
    /* 自動で閉じるまでを延ばすのは、ロックの下の命令と、ロックの下のパラメーターを変えた時だけ
     * （読む命令・HELLO・TELEMETRY_SET・普通の PARAM_SET・SAVE では延ばさない） */
    if (!locked && conic_lock_in_use(c) && c->hal->lock_touch &&
        ((conic_op_needs_unlock(p->op) && st == CONIC_ST_OK) || c->lock_param_changed))
        c->hal->lock_touch(c->hal->ctx);
    /* 失敗した時は payload を付けない。ただし PARAM_SET・PARAM_GET のように項目ごとの結果がある物は付ける */
    if (st != CONIC_ST_OK && p->op != CONIC_OP_PARAM_SET && p->op != CONIC_OP_PARAM_RESET && p->op != CONIC_OP_SAVE) n = 0;
    conic_send(c, CONIC_KIND_RESPONSE, p->seq, p->op, (uint8_t)st, c->resp, n);
    c->last_req.valid = p->seq != 0;
    c->last_req.seq = p->seq;
    c->last_req.op = p->op;
    c->last_req.status = (uint8_t)st;
    c->last_req.req_crc = crc;
    c->last_req.resp_len = (uint16_t)n;
    c->link_req[link] = c->last_req;
    c->resp_link = link;
    conic_status_poll(c);
}
