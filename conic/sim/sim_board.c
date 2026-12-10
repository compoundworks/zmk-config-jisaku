/* 練習の相手の偽物のキーボード */
#include <string.h>

#include "sim_board.h"

static conic_sim *S(void *ctx) { return (conic_sim *)ctx; }

/* ---------------------------------------------------------------- メモリの上の保存 */

static conic_sim_slot *slot_find(conic_sim *s, uint32_t key) {
    for (int i = 0; i < CONIC_SIM_SLOTS; i++) {
        if (s->slots[i].used && s->slots[i].key == key) return &s->slots[i];
    }
    return NULL;
}

static int st_read(void *ctx, uint32_t key, uint8_t *buf, size_t cap) {
    conic_sim_slot *sl = slot_find(S(ctx), key);
    if (!sl) return -CONIC_ST_NOT_FOUND;
    size_t n = sl->len < cap ? sl->len : cap;
    memcpy(buf, sl->data, n);
    return (int)n;
}

static int st_write(void *ctx, uint32_t key, const uint8_t *data, size_t len) {
    conic_sim *s = S(ctx);
    if (len > CONIC_SIM_SLOT_BYTES) return -CONIC_ST_NO_SPACE;
    conic_sim_slot *sl = slot_find(s, key);
    if (!sl) {
        for (int i = 0; i < CONIC_SIM_SLOTS && !sl; i++) {
            if (!s->slots[i].used) sl = &s->slots[i];
        }
    }
    if (!sl) return -CONIC_ST_STORAGE;
    sl->used = 1;
    sl->key = key;
    sl->len = (uint16_t)len;
    memcpy(sl->data, data, len);
    s->storage_writes++;
    return 0;
}

static int st_delete(void *ctx, uint32_t key) {
    conic_sim_slot *sl = slot_find(S(ctx), key);
    if (sl) sl->used = 0;
    return 0;
}

/* ---------------------------------------------------------------- 割り当て */

static int beh_count(void *ctx) {
    (void)ctx;
    return CONIC_SIM_BEHAVIOR_COUNT;
}

static int beh_info(void *ctx, uint16_t index, conic_behavior_info *out) {
    (void)ctx;
    if (index >= CONIC_SIM_BEHAVIOR_COUNT) return -CONIC_ST_NOT_FOUND;
    out->id = conic_sim_behaviors[index].id;
    out->param_count = conic_sim_behaviors[index].param_count;
    out->name = conic_sim_behaviors[index].name;
    return 0;
}

static int index_of(const conic_sim_keymap *k, uint8_t id) {
    for (int i = 0; i < k->count; i++) {
        if (k->order[i] == id) return i;
    }
    return -1;
}

static int km_get(void *ctx, uint8_t layer, uint8_t pos, conic_binding *out) {
    conic_sim *s = S(ctx);
    if (index_of(&s->km, layer) < 0) return -CONIC_ST_NOT_FOUND;
    if (pos >= CONIC_KEY_COUNT) return -CONIC_ST_OUT_OF_RANGE;
    *out = s->km.km[layer][pos];
    return 0;
}

static int km_set(void *ctx, uint8_t layer, uint8_t pos, const conic_binding *b) {
    conic_sim *s = S(ctx);
    if (index_of(&s->km, layer) < 0) return -CONIC_ST_NOT_FOUND;
    if (pos >= CONIC_KEY_COUNT) return -CONIC_ST_OUT_OF_RANGE;
    if (s->km_set_fail_in > 0 && --s->km_set_fail_in == 0) return -CONIC_ST_STORAGE;
    s->km.km[layer][pos] = *b;
    s->km_dirty = true;
    return 0;
}

static int layer_count(void *ctx) { return S(ctx)->km.count; }

static int layer_info(void *ctx, uint8_t index, conic_layer_info *out) {
    conic_sim *s = S(ctx);
    if (index >= s->km.count) return -CONIC_ST_OUT_OF_RANGE;
    uint8_t id = s->km.order[index];
    out->id = id;
    out->name = s->km.names[id];
    out->name_len = s->km.name_len[id];
    return 0;
}

static int layer_set_name(void *ctx, uint8_t index, const char *name, size_t len) {
    conic_sim *s = S(ctx);
    if (index >= s->km.count) return -CONIC_ST_OUT_OF_RANGE;
    if (len >= CONIC_SIM_NAME_MAX) return -CONIC_ST_NO_SPACE;
    uint8_t id = s->km.order[index];
    memset(s->km.names[id], 0, CONIC_SIM_NAME_MAX);
    memcpy(s->km.names[id], name, len);
    s->km.name_len[id] = (uint8_t)len;
    s->km_dirty = true;
    return 0;
}

static int layer_move(void *ctx, uint8_t from, uint8_t to) {
    conic_sim *s = S(ctx);
    conic_sim_keymap *k = &s->km;
    if (from >= k->count || to >= k->count) return -CONIC_ST_OUT_OF_RANGE;
    if (from == to) return 0;
    uint8_t id = k->order[from];
    int step = from < to ? 1 : -1;
    for (int i = from; i != to; i += step) k->order[i] = k->order[i + step];
    k->order[to] = id;
    s->km_dirty = true;
    return 0;
}

/* ZMK と同じく、使っていない一番小さい id を使い回し、一番上に足す */
static int layer_add(void *ctx) {
    conic_sim *s = S(ctx);
    conic_sim_keymap *k = &s->km;
    if (k->count >= CONIC_LAYER_CAPACITY) return -CONIC_ST_NO_SPACE;
    uint8_t id = 0;
    while (index_of(k, id) >= 0) id++;
    int i = k->count++;
    k->order[i] = id;
    memset(k->names[id], 0, CONIC_SIM_NAME_MAX);
    k->name_len[id] = 0;
    for (int p = 0; p < CONIC_KEY_COUNT; p++) k->km[id][p] = (conic_binding){CONIC_SIM_BEH_TRANS, 0, 0};
    s->km_dirty = true;
    return i;
}

static int layer_remove(void *ctx, uint8_t index) {
    conic_sim *s = S(ctx);
    conic_sim_keymap *k = &s->km;
    if (index >= k->count) return -CONIC_ST_OUT_OF_RANGE;
    uint8_t id = k->order[index];
    if (id == 0) return -CONIC_ST_BUSY;
    for (int i = index; i + 1 < k->count; i++) k->order[i] = k->order[i + 1];
    k->count--;
    s->layer_state &= ~(1u << id);
    s->layer_state |= 1;
    s->km_dirty = true;
    return 0;
}

static void km_store(conic_sim *s) {
    static uint8_t buf[CONIC_SIM_SLOT_BYTES];
    for (int id = 0; id < CONIC_LAYER_CAPACITY; id++) {
        if (index_of(&s->km, (uint8_t)id) < 0) {
            st_delete(s, CONIC_SIM_KEY_LAYER(id));
            continue;
        }
        for (int p = 0; p < CONIC_KEY_COUNT; p++) conic_write_binding(buf + 10 * p, &s->km.km[id][p]);
        st_write(s, CONIC_SIM_KEY_LAYER(id), buf, 10 * CONIC_KEY_COUNT);
    }
    size_t n = 0;
    buf[n++] = s->km.count;
    for (int l = 0; l < s->km.count; l++) {
        uint8_t id = s->km.order[l];
        buf[n++] = id;
        buf[n++] = s->km.name_len[id];
        memcpy(buf + n, s->km.names[id], s->km.name_len[id]);
        n += s->km.name_len[id];
    }
    st_write(s, CONIC_SIM_KEY_LAYER_META, buf, n);
}

static void km_defaults(conic_sim_keymap *k) {
    memset(k, 0, sizeof(*k));
    k->count = conic_sim_default_layer_count;
    for (int l = 0; l < CONIC_LAYER_CAPACITY; l++) {
        k->order[l] = (uint8_t)l;
        for (int p = 0; p < CONIC_KEY_COUNT; p++) k->km[l][p] = conic_sim_default_keymap[l][p];
        if (l < k->count && conic_sim_default_layer_names[l]) {
            size_t n = strlen(conic_sim_default_layer_names[l]);
            if (n >= CONIC_SIM_NAME_MAX) n = CONIC_SIM_NAME_MAX - 1;
            memcpy(k->names[l], conic_sim_default_layer_names[l], n);
            k->name_len[l] = (uint8_t)n;
        }
    }
}

/* 保存から読む（並び順と名前は META、割り当ては id ごと）。おかしければ既定 */
static void km_load(conic_sim *s) {
    km_defaults(&s->km);
    conic_sim_slot *meta = slot_find(s, CONIC_SIM_KEY_LAYER_META);
    if (meta && meta->len >= 1 && meta->data[0] >= 1 && meta->data[0] <= CONIC_LAYER_CAPACITY) {
        static conic_sim_keymap k;
        memset(&k, 0, sizeof(k));
        size_t n = 1;
        bool ok = true;
        for (int l = 0; l < meta->data[0] && ok; l++) {
            if (n + 2 > meta->len) { ok = false; break; }
            uint8_t id = meta->data[n++];
            uint8_t len = meta->data[n++];
            if (id >= CONIC_LAYER_CAPACITY || index_of(&k, id) >= 0) { ok = false; break; }
            if (len >= CONIC_SIM_NAME_MAX || n + len > meta->len) { ok = false; break; }
            k.order[k.count++] = id;
            memcpy(k.names[id], meta->data + n, len);
            k.name_len[id] = len;
            n += len;
            conic_sim_slot *sl = slot_find(s, CONIC_SIM_KEY_LAYER(id));
            if (!sl || sl->len != 10 * CONIC_KEY_COUNT) { ok = false; break; }
            for (int p = 0; p < CONIC_KEY_COUNT; p++) k.km[id][p] = conic_read_binding(sl->data + 10 * p);
        }
        if (ok && index_of(&k, 0) >= 0) s->km = k;
    }
    s->km_saved = s->km;
    s->km_dirty = false;
}

static int km_save(void *ctx) {
    conic_sim *s = S(ctx);
    km_store(s);
    s->km_saved = s->km;
    s->km_dirty = false;
    return 0;
}

static int km_discard(void *ctx) {
    conic_sim *s = S(ctx);
    s->km = s->km_saved;
    s->km_dirty = false;
    return 0;
}

static bool km_has_unsaved(void *ctx) { return S(ctx)->km_dirty; }

static int km_factory(void *ctx) {
    conic_sim *s = S(ctx);
    for (int l = 0; l < CONIC_LAYER_CAPACITY; l++) st_delete(s, CONIC_SIM_KEY_LAYER(l));
    st_delete(s, CONIC_SIM_KEY_LAYER_META);
    km_defaults(&s->km);
    s->km_saved = s->km;
    s->km_dirty = false;
    return 0;
}

/* ---------------------------------------------------------------- レイヤー・本体 */

static uint32_t layer_state(void *ctx) { return S(ctx)->layer_state | 1u; }

static void layer_on(void *ctx, uint8_t layer) {
    conic_sim *s = S(ctx);
    if (index_of(&s->km, layer) < 0) return;
    s->layer_state |= 1u << layer;
    conic_on_layer_state(&s->core, s->layer_state | 1u);
}

static void layer_off(void *ctx, uint8_t layer) {
    conic_sim *s = S(ctx);
    if (layer == 0) return;
    s->layer_state &= ~(1u << layer);
    conic_on_layer_state(&s->core, s->layer_state | 1u);
}

static void device_status(void *ctx, conic_device_status *out) { *out = S(ctx)->dev; }

static int reboot(void *ctx, uint8_t target, uint8_t mode) {
    conic_sim *s = S(ctx);
    s->reboot_at = s->now + 100;
    if (s->reboot_at == 0) s->reboot_at = 1;
    s->reboot_target = target;
    s->reboot_mode = mode;
    return 0;
}

static int bt_select(void *ctx, uint8_t profile) {
    S(ctx)->dev.bt_profile = profile;
    return 0;
}

static int bt_clear(void *ctx, uint8_t profile) {
    conic_sim *s = S(ctx);
    for (int i = 0; i < CONIC_BT_PROFILES; i++) {
        if (profile == 0xFF || profile == i) s->bt_bonded[i] = false;
    }
    return 0;
}

static int bt_info(void *ctx, uint8_t profile, conic_bt_info *out) {
    conic_sim *s = S(ctx);
    out->bonded = s->bt_bonded[profile];
    out->connected = s->bt_bonded[profile] && s->dev.output == CONIC_OUTPUT_BLE && s->dev.bt_profile == profile;
    for (int i = 0; i < 6; i++) out->addr[i] = s->bt_bonded[profile] ? (uint8_t)(0xC0 + profile * 6 + i) : 0;
    return 0;
}

static int output_select(void *ctx, uint8_t output) {
    S(ctx)->dev.output = output;
    S(ctx)->dev.ble_connected = output == CONIC_OUTPUT_BLE && S(ctx)->bt_bonded[S(ctx)->dev.bt_profile];
    return 0;
}

static void tx(void *ctx, const uint8_t *data, size_t len) {
    conic_sim *s = S(ctx);
    if (s->tx_len + len > CONIC_SIM_TX_CAP) {
        s->tx_dropped += (uint32_t)len;
        return;
    }
    memcpy(s->tx + s->tx_len, data, len);
    s->tx_len += (uint32_t)len;
}

static uint32_t now_ms(void *ctx) { return S(ctx)->now; }

/* ロック（始めは外れている。conic_sim_set_locked で切り替える） */
static bool is_unlocked(void *ctx) { return !S(ctx)->locked; }
static void lock_touch(void *ctx) { S(ctx)->lock_touches++; }
/* パラメーターの変化の通知（テストが回数と値を見る） */
static void param_changed(void *ctx, uint16_t id, int32_t value) {
    conic_sim *s = S(ctx);
    s->param_notes++;
    s->last_note_id = id;
    s->last_note_value = value;
}
/* 実機と同じく HELLO で閉じる（テストと画面の撮影のため、conic_sim_set_locked で後から外せる） */
static void lock_close(void *ctx) {
    S(ctx)->lock_closes++;
    S(ctx)->locked = true;
}

/* binding の検査（ZMK の behavior の引数の検査のまね）: 引数の無い behavior に引数を付けたら拒む */
static int binding_validate(void *ctx, const conic_binding *b) {
    (void)ctx;
    for (int i = 0; i < CONIC_SIM_BEHAVIOR_COUNT; i++) {
        if (conic_sim_behaviors[i].id != b->behavior) continue;
        if (conic_sim_behaviors[i].param_count == 0 && (b->param1 || b->param2)) return -CONIC_ST_OUT_OF_RANGE;
        return 0;
    }
    return -CONIC_ST_NOT_FOUND;
}

/* 機器ごとの番号（練習の相手は "CONICSIM" で決まり） */
static int device_uid(void *ctx, uint8_t out[8]) {
    (void)ctx;
    memcpy(out, "CONICSIM", 8);
    return 0;
}

/* ---------------------------------------------------------------- 立ち上げ */

static void setup_hal(conic_sim *s) {
    conic_hal *h = &s->hal;
    memset(h, 0, sizeof(*h));
    h->ctx = s;
    h->caps = CONIC_CAP_TRACKBALL | CONIC_CAP_TRACKPAD | CONIC_CAP_STICK | CONIC_CAP_ENCODERS | CONIC_CAP_SPLIT |
              CONIC_CAP_SIMULATOR;
    h->tx = tx;
    h->now_ms = now_ms;
    h->device_uid = device_uid;
    h->is_unlocked = is_unlocked;
    h->lock_touch = lock_touch;
    h->binding_validate = binding_validate;
    h->lock_close = lock_close;
    h->param_changed = param_changed;
    h->storage_read = st_read;
    h->storage_write = st_write;
    h->storage_delete = st_delete;
    h->behavior_count = beh_count;
    h->behavior_info = beh_info;
    h->km_get = km_get;
    h->km_set = km_set;
    h->layer_count = layer_count;
    h->layer_info = layer_info;
    h->layer_set_name = layer_set_name;
    h->layer_move = layer_move;
    h->layer_add = layer_add;
    h->layer_remove = layer_remove;
    h->km_save = km_save;
    h->km_discard = km_discard;
    h->km_has_unsaved = km_has_unsaved;
    h->km_factory_reset = km_factory;
    h->layer_state = layer_state;
    h->layer_activate = layer_on;
    h->layer_deactivate = layer_off;
    h->device_status = device_status;
    h->reboot = reboot;
    h->bt_select = bt_select;
    h->bt_clear = bt_clear;
    h->bt_info = bt_info;
    h->output_select = output_select;
}

void conic_sim_restart(conic_sim *s) {
    s->layer_state = 1;
    s->reboot_at = 0;
    s->tx_len = 0;
    s->dev.usb_connected = true;
    s->dev.ble_connected = false;
    s->dev.left_connected = true;
    s->dev.output = CONIC_OUTPUT_USB;
    s->dev.battery_right = 80;
    s->dev.battery_left = 65;
    setup_hal(s);
    km_load(s);
    conic_init(&s->core, &s->hal, &conic_sim_board_defaults);
}

void conic_sim_init(conic_sim *s) {
    memset(s, 0, sizeof(*s));
    s->now = 1000;
    s->dev.bt_profile = 0;
    s->bt_bonded[0] = true;
    conic_sim_restart(s);
}

/* ---------------------------------------------------------------- 通信・時刻 */

void conic_sim_rx(conic_sim *s, const uint8_t *data, size_t len) { conic_rx(&s->core, data, len); }

size_t conic_sim_tx_take(conic_sim *s, uint8_t *out, size_t cap) {
    size_t n = s->tx_len < cap ? s->tx_len : cap;
    memcpy(out, s->tx, n);
    memmove(s->tx, s->tx + n, s->tx_len - n);
    s->tx_len -= (uint32_t)n;
    return n;
}

void conic_sim_advance(conic_sim *s, uint32_t ms) {
    memset(&s->last_tick, 0, sizeof(s->last_tick));
    uint32_t end = s->now + ms;
    while (s->now < end) {
        uint32_t step = end - s->now < 10 ? end - s->now : 10;
        s->now += step;
        conic_tick_out o;
        conic_tick(&s->core, s->now, &o);
        for (int d = 0; d < CONIC_POINTER_DEVICES; d++) {
            s->last_tick.dev[d].dx += o.dev[d].dx;
            s->last_tick.dev[d].dy += o.dev[d].dy;
            s->last_tick.dev[d].wheel += o.dev[d].wheel;
            s->last_tick.dev[d].hwheel += o.dev[d].hwheel;
        }
        if (s->reboot_at && s->now >= s->reboot_at) {
            /* 再起動のまね: 保存していない変更は消え、保存から立ち上がる */
            uint32_t keep_tx = s->tx_len;
            s->reboots++;
            conic_sim_restart(s);
            s->tx_len = keep_tx;
        }
    }
}

/* ---------------------------------------------------------------- 偽の入力 */

void conic_sim_ball(conic_sim *s, int16_t dx, int16_t dy) {
    conic_pointing_input(&s->core, CONIC_DEV_TRACKBALL, dx, dy, s->now, s->layer_state | 1u, &s->last_out[0]);
}

void conic_sim_pad(conic_sim *s, int16_t dx, int16_t dy) {
    conic_pointing_input(&s->core, CONIC_DEV_TRACKPAD, dx, dy, s->now, s->layer_state | 1u, &s->last_out[1]);
}

void conic_sim_stick(conic_sim *s, int16_t x, int16_t y) {
    conic_stick_input(&s->core, x, y, s->now, s->layer_state | 1u, &s->last_out[2]);
}

conic_encoder_out conic_sim_encoder(conic_sim *s, uint8_t encoder, int8_t steps) {
    return conic_encoder_input(&s->core, encoder, steps, s->now);
}

void conic_sim_set_locked(conic_sim *s, bool locked) {
    s->locked = locked;
    conic_on_lock_changed(&s->core);
}

void conic_sim_layer(conic_sim *s, uint8_t layer, bool on) {
    if (on) layer_on(s, layer);
    else layer_off(s, layer);
}

conic_binding conic_sim_resolve(const conic_sim *s, uint8_t pos) {
    conic_binding none = {CONIC_SIM_BEH_NONE, 0, 0};
    if (pos >= CONIC_KEY_COUNT) return none;
    uint8_t ids[CONIC_LAYER_CAPACITY];
    uint8_t n = conic_layers_top_down(&s->core, s->layer_state | 1u, ids);
    for (uint8_t i = 0; i < n; i++) {
        conic_binding b = s->km.km[ids[i]][pos];
        if (b.behavior != CONIC_SIM_BEH_TRANS) return b;
    }
    return none;
}

static uint8_t classify(const conic_binding *b) {
    switch (b->behavior) {
    case CONIC_SIM_BEH_MKP: return CONIC_KEY_CLASS_MOUSE;
    case CONIC_SIM_BEH_LT:
    case CONIC_SIM_BEH_MO:
    case CONIC_SIM_BEH_TOG:
    case CONIC_SIM_BEH_TO: return CONIC_KEY_CLASS_LAYER;
    case CONIC_SIM_BEH_KP: {
        uint32_t usage = b->param1 & 0xFFFF;
        if (((b->param1 >> 16) & 0xFF) == 0x07 && usage >= 0xE0 && usage <= 0xE7) return CONIC_KEY_CLASS_MODIFIER;
        return CONIC_KEY_CLASS_OTHER;
    }
    default: return CONIC_KEY_CLASS_OTHER;
    }
}

void conic_sim_key(conic_sim *s, uint8_t pos, bool pressed) {
    if (pos >= CONIC_KEY_COUNT) return;
    conic_binding b = conic_sim_resolve(s, pos);
    uint8_t cls = pressed ? classify(&b) : s->key_class[pos];
    s->key_class[pos] = cls;
    if (b.behavior == CONIC_SIM_BEH_AIM) conic_pointing_set_modifiers(&s->core, pressed, s->core.mod_boost);
    if (b.behavior == CONIC_SIM_BEH_BOOST) conic_pointing_set_modifiers(&s->core, s->core.mod_aim, pressed);
    conic_on_key(&s->core, pos, pressed, cls, s->now);
}

/* ---------------------------------------------------------------- 保存の書き出し・読み込み */

size_t conic_sim_storage_export(const conic_sim *s, uint8_t *out, size_t cap) {
    size_t n = 6;
    uint16_t count = 0;
    if (cap < 6) return 0;
    for (int i = 0; i < CONIC_SIM_SLOTS; i++) {
        const conic_sim_slot *sl = &s->slots[i];
        if (!sl->used) continue;
        if (n + 6 + sl->len > cap) return 0;
        conic_put_u32(out + n, sl->key);
        conic_put_u16(out + n + 4, sl->len);
        memcpy(out + n + 6, sl->data, sl->len);
        n += 6u + sl->len;
        count++;
    }
    memcpy(out, "CNS1", 4);
    conic_put_u16(out + 4, count);
    return n;
}

bool conic_sim_storage_import(conic_sim *s, const uint8_t *data, size_t len) {
    if (len < 6 || memcmp(data, "CNS1", 4) != 0) return false;
    uint16_t count = conic_get_u16(data + 4);
    size_t n = 6;
    /* 先に全部を確かめる */
    for (uint16_t i = 0; i < count; i++) {
        if (n + 6 > len) return false;
        uint16_t l = conic_get_u16(data + n + 4);
        if (l > CONIC_SIM_SLOT_BYTES || n + 6 + l > len) return false;
        n += 6u + l;
    }
    if (count > CONIC_SIM_SLOTS) return false;
    for (int i = 0; i < CONIC_SIM_SLOTS; i++) s->slots[i].used = 0;
    n = 6;
    for (uint16_t i = 0; i < count; i++) {
        uint16_t l = conic_get_u16(data + n + 4);
        st_write(s, conic_get_u32(data + n), data + n + 6, l);
        n += 6u + l;
    }
    conic_sim_restart(s);
    return true;
}
