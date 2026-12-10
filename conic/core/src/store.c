/* パラメーターと表の置き場（今の値と保存した値・保存・捨てる・出荷時に戻す） */
#include <string.h>

#define CONIC_SCHEMA_DEFINE_TABLES
#include "conic_internal.h"

/* ---------------------------------------------------------------- パラメーター */

const conic_param_desc *conic_param_desc_at(int index) { return &conic_param_descs[index]; }
const conic_table_desc *conic_table_desc_at(int index) { return &conic_table_descs[index]; }

int conic_param_index(uint16_t id) {
    int lo = 0, hi = CONIC_PARAM_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint16_t m = conic_param_descs[mid].id;
        if (m == id) return mid;
        if (m < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

int32_t conic_param(const conic_core *c, uint16_t id) {
    int i = conic_param_index(id);
    return i < 0 ? 0 : c->param_cur[i];
}

bool conic_param_check(uint16_t id, int32_t v) {
    int i = conic_param_index(id);
    if (i < 0) return false;
    const conic_param_desc *d = &conic_param_descs[i];
    if (v < d->min || v > d->max) return false;
    if (d->step > 1 && ((int64_t)v - d->min) % d->step) return false;
    return true;
}

static void notify_param(conic_core *c, uint16_t id, int32_t v) {
    if (c->hal && c->hal->param_changed) c->hal->param_changed(c->hal->ctx, id, v);
    for (int i = 0; i < CONIC_MAX_LISTENERS; i++) {
        if (c->listeners[i].fn) c->listeners[i].fn(c->listeners[i].ctx, id, v);
    }
    /* 使い道が変わったら持ち越しを捨てる */
    uint8_t group = (uint8_t)(id >> 8);
    if (group >= CONIC_PGROUP_TRACKBALL && group <= CONIC_PGROUP_STICK) conic_pointing_reset(c, group - CONIC_PGROUP_TRACKBALL);
}

int conic_param_set(conic_core *c, uint16_t id, int32_t v) {
    int i = conic_param_index(id);
    if (i < 0) return CONIC_ST_NOT_FOUND;
    if (!conic_param_check(id, v)) return CONIC_ST_OUT_OF_RANGE;
    if (c->param_cur[i] != v) {
        c->param_cur[i] = v;
        notify_param(c, id, v);
    }
    return CONIC_ST_OK;
}

bool conic_subscribe(conic_core *c, conic_param_listener fn, void *ctx) {
    for (int i = 0; i < CONIC_MAX_LISTENERS; i++) {
        if (!c->listeners[i].fn) {
            c->listeners[i].fn = fn;
            c->listeners[i].ctx = ctx;
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------- 表 */

const conic_table_desc *conic_table_find(uint8_t table) {
    for (int i = 0; i < CONIC_TABLE_COUNT; i++) {
        if (conic_table_descs[i].id == table) return &conic_table_descs[i];
    }
    return NULL;
}

static uint8_t *entry_ptr(conic_core *c, const conic_table_desc *t, uint16_t index) {
    return c->table_data + t->data_offset + (uint32_t)index * t->entry_max;
}

static bool dirty_get(const conic_core *c, uint32_t n) { return (c->table_dirty[n / 8] >> (n % 8)) & 1; }
static void dirty_set(conic_core *c, uint32_t n, bool v) {
    if (v) c->table_dirty[n / 8] |= (uint8_t)(1u << (n % 8));
    else c->table_dirty[n / 8] &= (uint8_t)~(1u << (n % 8));
}

conic_binding conic_read_binding(const uint8_t *p) {
    conic_binding b;
    b.behavior = conic_get_u16(p);
    b.param1 = conic_get_u32(p + 2);
    b.param2 = conic_get_u32(p + 6);
    return b;
}

void conic_write_binding(uint8_t *p, const conic_binding *b) {
    conic_put_u16(p, b->behavior);
    conic_put_u32(p + 2, b->param1);
    conic_put_u32(p + 6, b->param2);
}

static int64_t read_scalar(const uint8_t *p, uint8_t type) {
    switch (type) {
    case CONIC_FT_U8: return p[0];
    case CONIC_FT_I8: return (int8_t)p[0];
    case CONIC_FT_U16: return conic_get_u16(p);
    case CONIC_FT_I16: return (int16_t)conic_get_u16(p);
    case CONIC_FT_U32: return conic_get_u32(p);
    case CONIC_FT_I32: return (int32_t)conic_get_u32(p);
    default: return 0;
    }
}

static bool name_is(const char *name, const char *want) {
    if (!name) return false;
    size_t n = strlen(want);
    return strlen(name) == n && memcmp(name, want, n) == 0;
}

void conic_behaviors_refresh(conic_core *c) {
    c->behavior_ids_valid = false;
    c->behavior_id_count = 0;
    c->beh_macro = c->beh_tap_dance = c->beh_mod_morph = CONIC_BEHAVIOR_NONE;
    if (!c->hal || !c->hal->behavior_count || !c->hal->behavior_info) return;
    int total = c->hal->behavior_count(c->hal->ctx);
    if (total < 0) return;
    uint8_t n = 0;
    bool fits = true;
    for (int i = 0; i < total && i <= 0xFFFF; i++) {
        conic_behavior_info bi;
        memset(&bi, 0, sizeof(bi));
        if (c->hal->behavior_info(c->hal->ctx, (uint16_t)i, &bi) < 0) continue; /* 欠けている index は飛ばす */
        /* 表の中で同じ仲間を呼ばせないため、名前で id を覚える */
        if (name_is(bi.name, "conic_macro")) c->beh_macro = bi.id;
        if (name_is(bi.name, "conic_tap_dance")) c->beh_tap_dance = bi.id;
        if (name_is(bi.name, "conic_mod_morph")) c->beh_mod_morph = bi.id;
        if (n >= CONIC_BEHAVIOR_CACHE) fits = false; /* 入り切らない: 写さない（名前は最後まで見る） */
        else c->behavior_ids[n++] = bi.id;
    }
    c->behavior_id_count = n;
    c->behavior_ids_valid = fits;
}

bool conic_behavior_exists(const conic_core *c, uint16_t id) {
    if (!c->hal || !c->hal->behavior_count || !c->hal->behavior_info) return true;
    if (c->behavior_ids_valid) {
        for (uint8_t i = 0; i < c->behavior_id_count; i++) {
            if (c->behavior_ids[i] == id) return true;
        }
        return false;
    }
    int total = c->hal->behavior_count(c->hal->ctx);
    for (int i = 0; i < total && i <= 0xFFFF; i++) {
        conic_behavior_info bi;
        memset(&bi, 0, sizeof(bi));
        if (c->hal->behavior_info(c->hal->ctx, (uint16_t)i, &bi) >= 0 && bi.id == id) return true;
    }
    return false;
}

static int check_fields(const conic_core *c, const conic_table_desc *t, const uint8_t *base, int parent, size_t len,
                        const uint8_t *entry) {
    for (int fi = 0; fi < t->field_count; fi++) {
        const conic_field_desc *f = &conic_field_descs[t->field_first + fi];
        if (f->parent != parent) continue;
        uint16_t n = f->count;
        if (f->count_field >= 0) {
            const conic_field_desc *cf = &conic_field_descs[t->field_first + f->count_field];
            int64_t cv = read_scalar(entry + cf->offset, cf->type);
            if (cv < 0 || cv > f->count) return CONIC_ST_OUT_OF_RANGE;
            n = (uint16_t)cv;
            if ((size_t)(f->offset + n * f->stride) != len) return CONIC_ST_BAD_ARGS;
        }
        for (uint16_t k = 0; k < n; k++) {
            const uint8_t *p = base + f->offset + (size_t)k * f->stride;
            if (f->type == CONIC_FT_STRUCT) {
                int st = check_fields(c, t, p, fi, len, entry);
                if (st) return st;
            } else if (f->type == CONIC_FT_BINDING) {
                uint16_t beh = conic_get_u16(p);
                if (beh != CONIC_BEHAVIOR_NONE && !conic_behavior_exists(c, beh)) return CONIC_ST_OUT_OF_RANGE;
                conic_binding b = conic_read_binding(p);
                int vs = conic_binding_check_hal(c, &b);
                if (vs) return vs;
            } else {
                int64_t v = read_scalar(p, f->type);
                if (v < f->min || v > f->max) return CONIC_ST_OUT_OF_RANGE;
            }
        }
    }
    return CONIC_ST_OK;
}

/* マクロから別のマクロを呼ぶ: 呼ぶ先の番号を集める（cand_index の中身は cand に置き換えて見る） */
static uint8_t macro_calls(const conic_core *c, uint16_t m, uint16_t cand_index, const uint8_t *cand, size_t cand_len,
                           uint32_t out[CONIC_MACRO_MAX_STEPS]) {
    const uint8_t *e = cand;
    int len = (int)cand_len;
    if (m != cand_index) len = conic_table_get(c, CONIC_TABLE_MACRO, m, &e);
    if (len < CONIC_T_MACRO_STEPS_OFF) return 0;
    uint8_t steps = e[CONIC_T_MACRO_STEP_COUNT_OFF], n = 0;
    for (uint8_t k = 0; k < steps && k < CONIC_MACRO_MAX_STEPS; k++) {
        const uint8_t *st = e + CONIC_T_MACRO_STEPS_OFF + k * CONIC_T_MACRO_STEPS_STRIDE;
        if (st[CONIC_T_MACRO_STEPS_KIND_OFF] != CONIC_MACRO_STEP_CALL) continue;
        out[n++] = conic_get_u32(st + CONIC_T_MACRO_STEPS_BINDING_OFF + 2); /* 32 ビット全部（下だけ見ない） */
    }
    return n;
}

/* m から呼ぶ段の数（輪があれば -1）。stack は今たどっている途中のマクロ */
static int macro_depth(const conic_core *c, uint16_t m, uint16_t cand_index, const uint8_t *cand, size_t cand_len,
                       uint8_t *stack, int sp) {
    for (int i = 0; i < sp; i++) {
        if (stack[i] == m) return -1;
    }
    if (sp > CONIC_MACRO_CALL_DEPTH) return sp; /* もう深すぎる（それ以上は見ない） */
    uint32_t calls[CONIC_MACRO_MAX_STEPS];
    uint8_t n = macro_calls(c, m, cand_index, cand, cand_len, calls);
    stack[sp] = (uint8_t)m;
    int best = 0;
    for (uint8_t k = 0; k < n; k++) {
        if (calls[k] >= CONIC_TABLE_MACRO_COUNT) return -1; /* 保存の中のおかしな番号も拒む */
        int d = macro_depth(c, (uint16_t)calls[k], cand_index, cand, cand_len, stack, sp + 1);
        if (d < 0) return -1;
        if (d + 1 > best) best = d + 1;
        if (best > CONIC_MACRO_CALL_DEPTH) return best; /* 深すぎると分かったら、残りは見ない */
    }
    return best;
}

static int check_macro_graph(const conic_core *c, uint16_t index, const uint8_t *data, size_t len) {
    uint32_t calls[CONIC_MACRO_MAX_STEPS];
    uint8_t n = macro_calls(c, index, index, data, len, calls);
    for (uint8_t k = 0; k < n; k++) {
        if (calls[k] >= CONIC_TABLE_MACRO_COUNT) return CONIC_ST_OUT_OF_RANGE; /* param1 < 32 を 32 ビット全部で */
    }
    /* 書き込んだ後の形で、どのマクロから始めても輪が無く、呼ぶ段が CONIC_MACRO_CALL_DEPTH 以下 */
    for (uint16_t m = 0; m < CONIC_TABLE_MACRO_COUNT; m++) {
        uint8_t stack[CONIC_MACRO_CALL_DEPTH + 2];
        int d = macro_depth(c, m, index, data, len, stack, 0);
        if (d < 0 || d > CONIC_MACRO_CALL_DEPTH) return CONIC_ST_BAD_ARGS;
    }
    return CONIC_ST_OK;
}

int conic_table_validate(const conic_core *c, uint8_t table, uint16_t index, const uint8_t *data, size_t len) {
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return CONIC_ST_NOT_FOUND;
    if (index >= t->count) return CONIC_ST_OUT_OF_RANGE;
    if (len < t->entry_min || len > t->entry_max) return CONIC_ST_BAD_ARGS;
    if (t->entry_min == t->entry_max && len != t->entry_max) return CONIC_ST_BAD_ARGS;
    int st = check_fields(c, t, data, -1, len, data);
    if (st) return st;
    if (table == CONIC_TABLE_COMBO) {
        uint8_t flags = data[CONIC_T_COMBO_FLAGS_OFF];
        uint8_t n = data[CONIC_T_COMBO_KEY_COUNT_OFF];
        const uint8_t *keys = data + CONIC_T_COMBO_KEYS_OFF;
        if ((flags & CONIC_T_COMBO_FLAGS_ENABLED) && n < 2) return CONIC_ST_BAD_ARGS;
        for (uint8_t i = 0; i < n; i++) {
            if (keys[i] >= CONIC_KEY_COUNT) return CONIC_ST_OUT_OF_RANGE;
            for (uint8_t j = 0; j < i; j++) {
                if (keys[j] == keys[i]) return CONIC_ST_BAD_ARGS;
            }
        }
    }
    /* 2回押しの中に2回押し・Shift で別の文字の中に Shift で別の文字を書かせない（conic_macro はよい） */
    if (table == CONIC_TABLE_TAP_DANCE && c->beh_tap_dance != CONIC_BEHAVIOR_NONE) {
        if (conic_get_u16(data + CONIC_T_TAP_DANCE_TAP1_OFF) == c->beh_tap_dance ||
            conic_get_u16(data + CONIC_T_TAP_DANCE_TAP2_OFF) == c->beh_tap_dance ||
            conic_get_u16(data + CONIC_T_TAP_DANCE_TAP3_OFF) == c->beh_tap_dance)
            return CONIC_ST_OUT_OF_RANGE;
    }
    if (table == CONIC_TABLE_MOD_MORPH && c->beh_mod_morph != CONIC_BEHAVIOR_NONE) {
        if (conic_get_u16(data + CONIC_T_MOD_MORPH_NORMAL_OFF) == c->beh_mod_morph ||
            conic_get_u16(data + CONIC_T_MOD_MORPH_MORPHED_OFF) == c->beh_mod_morph)
            return CONIC_ST_OUT_OF_RANGE;
    }
    if (table == CONIC_TABLE_MOD_MORPH) {
        if ((data[CONIC_T_MOD_MORPH_FLAGS_OFF] & CONIC_T_MOD_MORPH_FLAGS_ENABLED) && data[CONIC_T_MOD_MORPH_MODS_OFF] == 0)
            return CONIC_ST_BAD_ARGS;
    }
    if (table == CONIC_TABLE_MACRO) {
        uint8_t steps = data[CONIC_T_MACRO_STEP_COUNT_OFF];
        for (uint8_t k = 0; k < steps; k++) {
            const uint8_t *sp = data + CONIC_T_MACRO_STEPS_OFF + k * CONIC_T_MACRO_STEPS_STRIDE;
            uint8_t kind = sp[CONIC_T_MACRO_STEPS_KIND_OFF];
            conic_binding b = conic_read_binding(sp + CONIC_T_MACRO_STEPS_BINDING_OFF);
            /* マクロから別の物を呼ぶ道は CALL だけ: 押す手順に conic_macro・conic_tap_dance・conic_mod_morph を書かせない
             * （マクロ → 2回押し → マクロ のような輪を作らせない） */
            if (kind <= CONIC_MACRO_STEP_RELEASE && b.behavior != CONIC_BEHAVIOR_NONE &&
                (b.behavior == c->beh_macro || b.behavior == c->beh_tap_dance || b.behavior == c->beh_mod_morph))
                return CONIC_ST_OUT_OF_RANGE;
            if (kind == CONIC_MACRO_STEP_WAIT && b.param1 > CONIC_MACRO_WAIT_MAX_MS) return CONIC_ST_OUT_OF_RANGE;
        }
        st = check_macro_graph(c, index, data, len);
        if (st) return st;
    }
    return CONIC_ST_OK;
}

int conic_table_get(const conic_core *c, uint8_t table, uint16_t index, const uint8_t **data) {
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return -CONIC_ST_NOT_FOUND;
    if (index >= t->count) return -CONIC_ST_OUT_OF_RANGE;
    *data = c->table_data + t->data_offset + (uint32_t)index * t->entry_max;
    return c->table_len[t->entry_base + index];
}

static void table_put(conic_core *c, const conic_table_desc *t, uint16_t index, const uint8_t *data, size_t len) {
    uint8_t *p = entry_ptr(c, t, index);
    memset(p, 0, t->entry_max);
    memcpy(p, data, len);
    c->table_len[t->entry_base + index] = (uint16_t)len;
}

/* 板の既定の1件（無ければ定義の既定）の中身 */
static void default_entry_src(const conic_core *c, const conic_table_desc *t, uint16_t index, const uint8_t **out,
                              size_t *out_len) {
    const uint8_t *data = conic_table_blob + t->template_offset;
    size_t len = t->template_len;
    for (int i = 0; i < CONIC_TABLE_DEFAULT_COUNT; i++) {
        if (conic_table_defaults[i].table == t->id && conic_table_defaults[i].index == index) {
            data = conic_table_blob + conic_table_defaults[i].offset;
            len = conic_table_defaults[i].len;
        }
    }
    if (c->board) {
        for (size_t i = 0; i < c->board->table_count; i++) {
            const conic_table_init *bi = &c->board->tables[i];
            if (bi->table == t->id && bi->index == index && bi->len <= t->entry_max && bi->len >= t->entry_min) {
                data = bi->data;
                len = bi->len;
            }
        }
    }
    *out = data;
    *out_len = len;
}

static void table_default_entry(conic_core *c, const conic_table_desc *t, uint16_t index) {
    const uint8_t *data;
    size_t len;
    default_entry_src(c, t, index, &data, &len);
    table_put(c, t, index, data, len);
}

/* 書いて「変わった」の印を付ける。保存と同じ（印なし）で中身も同じなら、印を付けない */
static void table_write(conic_core *c, const conic_table_desc *t, uint16_t index, const uint8_t *data, size_t len) {
    uint32_t n = t->entry_base + index;
    if (!dirty_get(c, n) && c->table_len[n] == len && memcmp(entry_ptr(c, t, index), data, len) == 0) return;
    table_put(c, t, index, data, len);
    dirty_set(c, n, true);
    if (c->hal && c->hal->table_changed) c->hal->table_changed(c->hal->ctx, t->id, index);
}

int conic_table_set(conic_core *c, uint8_t table, uint16_t index, const uint8_t *data, size_t len) {
    int st = conic_table_validate(c, table, index, data, len);
    if (st) return st;
    table_write(c, conic_table_find(table), index, data, len);
    return CONIC_ST_OK;
}

static uint8_t empty_entry[CONIC_MAX_PAYLOAD];

int conic_table_clear(conic_core *c, uint8_t table, uint16_t index) {
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return CONIC_ST_NOT_FOUND;
    if (index != 0xFFFF && index >= t->count) return CONIC_ST_OUT_OF_RANGE;
    uint16_t first = index == 0xFFFF ? 0 : index;
    uint16_t last = index == 0xFFFF ? (uint16_t)(t->count - 1) : index;
    for (uint16_t i = first; i <= last; i++) {
        /* 空 = 1件の既定の形（表の定義の既定）。板の既定は入れない */
        memcpy(empty_entry, conic_table_blob + t->template_offset, t->template_len);
        table_write(c, t, i, empty_entry, t->template_len);
    }
    return CONIC_ST_OK;
}

bool conic_table_is_empty_entry(uint8_t table, const uint8_t *data, size_t len) {
    const conic_table_desc *t = conic_table_find(table);
    return t && len == t->template_len && memcmp(data, conic_table_blob + t->template_offset, len) == 0;
}

int conic_table_reset(conic_core *c, uint8_t table, uint16_t index) {
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return CONIC_ST_NOT_FOUND;
    if (index != 0xFFFF && index >= t->count) return CONIC_ST_OUT_OF_RANGE;
    uint16_t first = index == 0xFFFF ? 0 : index;
    uint16_t last = index == 0xFFFF ? (uint16_t)(t->count - 1) : index;
    for (uint16_t i = first; i <= last; i++) {
        const uint8_t *data;
        size_t len;
        default_entry_src(c, t, i, &data, &len);
        memcpy(empty_entry, data, len); /* 板の既定は呼んだ側の物なので写してから書く */
        table_write(c, t, i, empty_entry, len);
    }
    return CONIC_ST_OK;
}

bool conic_stick_key_binding(const conic_core *c, uint8_t layer, uint8_t dir, conic_binding *out) {
    const uint8_t *e;
    if (dir > 7 || conic_table_get(c, CONIC_TABLE_STICK_KEYS, layer, &e) < 0) return false;
    *out = conic_read_binding(e + CONIC_T_STICK_KEYS_DIRS_OFF + dir * CONIC_T_STICK_KEYS_DIRS_STRIDE);
    return out->behavior != CONIC_BEHAVIOR_NONE;
}

bool conic_encoder_binding(const conic_core *c, uint8_t enc, uint32_t layer_state, int8_t direction,
                           conic_binding *out) {
    if (enc >= CONIC_ENCODERS) return false;
    uint8_t ids[CONIC_LAYER_CAPACITY];
    uint8_t n = conic_layers_top_down(c, layer_state, ids);
    for (uint8_t i = 0; i < n; i++) {
        const uint8_t *e;
        if (conic_table_get(c, CONIC_TABLE_ENCODER_LAYER, (uint16_t)(enc * CONIC_LAYER_CAPACITY + ids[i]), &e) < 0)
            return false;
        conic_binding b = conic_read_binding(e + (direction >= 0 ? CONIC_T_ENCODER_LAYER_CW_OFF : CONIC_T_ENCODER_LAYER_CCW_OFF));
        if (b.behavior != CONIC_BEHAVIOR_NONE) {
            *out = b;
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------- レイヤーの並び */

void conic_on_layer_order_changed(conic_core *c) {
    uint8_t n = 0;
    if (c->hal && c->hal->layer_count && c->hal->layer_info) {
        int total = c->hal->layer_count(c->hal->ctx);
        if (total > CONIC_LAYER_CAPACITY) total = CONIC_LAYER_CAPACITY;
        for (int i = 0; i < total; i++) {
            conic_layer_info li;
            memset(&li, 0, sizeof(li));
            if (c->hal->layer_info(c->hal->ctx, (uint8_t)i, &li) < 0 || li.id >= CONIC_LAYER_CAPACITY) continue;
            bool dup = false;
            for (uint8_t k = 0; k < n; k++) dup |= c->layer_order[k] == li.id;
            if (!dup) c->layer_order[n++] = li.id;
        }
    } else {
        for (uint8_t i = 0; i < CONIC_LAYER_CAPACITY; i++) c->layer_order[n++] = i;
    }
    c->layer_order_count = n;
}

int conic_layer_index_of(const conic_core *c, uint8_t id) {
    for (uint8_t i = 0; i < c->layer_order_count; i++) {
        if (c->layer_order[i] == id) return i;
    }
    return -1;
}

bool conic_layer_exists(const conic_core *c, uint8_t id) { return conic_layer_index_of(c, id) >= 0; }

uint8_t conic_layers_top_down(const conic_core *c, uint32_t ls, uint8_t out[CONIC_LAYER_CAPACITY]) {
    int bottom = conic_layer_index_of(c, 0);
    if (bottom < 0) bottom = 0;
    uint8_t n = 0;
    for (int i = c->layer_order_count - 1; i >= bottom; i--) {
        uint8_t id = c->layer_order[i];
        if (id == 0 || (ls & (1u << id))) out[n++] = id;
    }
    return n;
}

/* KM_LAYER_REMOVE の後始末: 消したレイヤーの id に付いた表7〜9を空にし、コンボの効くレイヤーの印から外す。
 * ZMK は消した id を次の KM_LAYER_ADD で使い回すため、残すと新しいレイヤーに前の設定が付く */
void conic_tables_layer_removed(conic_core *c, uint8_t id) {
    if (id >= CONIC_LAYER_CAPACITY) return;
    for (uint8_t d = 0; d < CONIC_POINTER_DEVICES; d++)
        conic_table_clear(c, CONIC_TABLE_DEVICE_LAYER, (uint16_t)(d * CONIC_LAYER_CAPACITY + id));
    conic_table_clear(c, CONIC_TABLE_STICK_KEYS, id);
    for (uint8_t e = 0; e < CONIC_ENCODERS; e++)
        conic_table_clear(c, CONIC_TABLE_ENCODER_LAYER, (uint16_t)(e * CONIC_LAYER_CAPACITY + id));
    for (uint16_t i = 0; i < CONIC_TABLE_COMBO_COUNT; i++) {
        const uint8_t *e;
        int len = conic_table_get(c, CONIC_TABLE_COMBO, i, &e);
        if (len <= 0) continue;
        uint32_t layers = conic_get_u32(e + CONIC_T_COMBO_LAYERS_OFF);
        if (!(layers & (1u << id))) continue;
        uint8_t buf[CONIC_TABLE_COMBO_ENTRY_MAX];
        memcpy(buf, e, (size_t)len);
        layers &= ~(1u << id);
        conic_put_u32(buf + CONIC_T_COMBO_LAYERS_OFF, layers);
        /* そのレイヤーだけで効くコンボだった: 0 は「全部」なので、切って残す */
        if (layers == 0) buf[CONIC_T_COMBO_FLAGS_OFF] &= (uint8_t)~CONIC_T_COMBO_FLAGS_ENABLED;
        conic_table_set(c, CONIC_TABLE_COMBO, i, buf, (size_t)len);
    }
}

/* ---------------------------------------------------------------- 始める・保存 */

void conic_init(conic_core *c, const conic_hal *hal, const conic_board_defaults *board) {
    memset(c, 0, sizeof(*c));
    c->hal = hal;
    c->board = board;
    for (int i = 0; i < CONIC_LINK_COUNT; i++) conic_frame_reader_init(&c->readers[i]);
    c->peer_link = CONIC_LINK_NONE; /* HELLO が来るまで、知らせの行き先なし */
    c->stick_rc.armed = true;       /* スティックの真ん中の取り直し: 最初の値から始める */
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) c->param_cur[i] = c->param_saved[i] = conic_param_descs[i].def;
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) table_default_entry(c, t, i);
    }
    for (int d = 0; d < CONIC_POINTER_DEVICES; d++) {
        c->ptr[d].stick_dir = CONIC_DIR_NONE;
        conic_pointing_reset(c, (uint8_t)d);
    }
    c->telem_interval = 16;
    conic_behaviors_refresh(c);
    conic_on_layer_order_changed(c);
    conic_load(c);
}

static bool storage_put_one(conic_core *c, uint32_t kind, uint32_t key, const uint8_t *data, size_t len);

/* 今の値と保存の写しを全部既定に戻す（保存は消さない） */
static void reset_to_defaults(conic_core *c) {
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        int32_t def = conic_param_descs[i].def;
        c->param_saved[i] = def;
        if (c->param_cur[i] != def) {
            c->param_cur[i] = def;
            notify_param(c, conic_param_descs[i].id, def);
        }
    }
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) {
            table_default_entry(c, t, i);
            dirty_set(c, t->entry_base + i, false);
        }
    }
}

bool conic_storage_put(conic_core *c, uint32_t key, const uint8_t *data, size_t len) {
    uint32_t kind = CONIC_STORAGE_KEY_KIND(key);
    if (key == CONIC_STORAGE_KEY_VERSION) {
        if (len == 2 && conic_get_u16(data) == CONIC_STORAGE_VERSION) {
            c->storage_version_written = true;
            return true;
        }
        if (!c->storage_version_bad) {
            c->storage_version_bad = true;
            c->load_dropped = true;
            reset_to_defaults(c);
        }
        return false;
    }
    if (c->storage_version_bad) return false; /* 版が違う保存は読まない */
    bool ok = storage_put_one(c, kind, key, data, len);
    if (!ok) c->load_dropped = true;
    return ok;
}

static bool storage_put_one(conic_core *c, uint32_t kind, uint32_t key, const uint8_t *data, size_t len) {
    if (kind == 1) {
        uint16_t id = (uint16_t)(key & 0xFFFF);
        int i = conic_param_index(id);
        if (i < 0 || len != 4) return false;
        int32_t v = (int32_t)conic_get_u32(data);
        if (!conic_param_check(id, v)) return false;
        c->param_saved[i] = v;
        if (c->param_cur[i] != v) {
            c->param_cur[i] = v;
            notify_param(c, id, v);
        }
        return true;
    }
    if (kind == 2) {
        uint8_t table = (uint8_t)((key >> 16) & 0xFF);
        uint16_t index = (uint16_t)(key & 0xFFFF);
        const conic_table_desc *t = conic_table_find(table);
        if (!t || conic_table_validate(c, table, index, data, len) != CONIC_ST_OK) return false;
        table_put(c, t, index, data, len);
        dirty_set(c, t->entry_base + index, false);
        return true;
    }
    return false;
}

static uint8_t load_buf[CONIC_MAX_PAYLOAD];
static bool km_unsaved(const conic_core *c);

int conic_table_get_saved(conic_core *c, uint8_t table, uint16_t index, const uint8_t **data) {
    const conic_table_desc *t = conic_table_find(table);
    if (!t) return -CONIC_ST_NOT_FOUND;
    if (index >= t->count) return -CONIC_ST_OUT_OF_RANGE;
    /* 印が無ければ今の中身が保存と同じ（保存を読まずに済む） */
    if (!dirty_get(c, t->entry_base + index)) return conic_table_get(c, table, index, data);
    int len = -1;
    if (c->hal && c->hal->storage_read && !c->storage_version_bad)
        len = c->hal->storage_read(c->hal->ctx, CONIC_STORAGE_KEY_TABLE(t->id, index), load_buf, sizeof(load_buf));
    if (len > 0 && conic_table_validate(c, table, index, load_buf, (size_t)len) == CONIC_ST_OK) {
        *data = load_buf;
        return len;
    }
    size_t dlen;
    default_entry_src(c, t, index, data, &dlen);
    return (int)dlen;
}

int32_t conic_param_saved(const conic_core *c, uint16_t id) {
    int i = conic_param_index(id);
    return i < 0 ? 0 : c->param_saved[i];
}

uint16_t conic_unsaved_list(const conic_core *c, uint16_t start, conic_unsaved_item *out, uint16_t cap,
                            uint16_t *total) {
    uint16_t k = 0, n = 0;
#define CONIC_UNSAVED_PUT(kd, tb, ident)                                                                \
    do {                                                                                              \
        if (k >= start && n < cap) {                                                                  \
            out[n].kind = (kd);                                                                       \
            out[n].table = (tb);                                                                      \
            out[n].id = (ident);                                                                      \
            n++;                                                                                      \
        }                                                                                             \
        k++;                                                                                          \
    } while (0)
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        if (c->param_cur[i] != c->param_saved[i]) CONIC_UNSAVED_PUT(CONIC_UNSAVED_KIND_PARAM, 0, conic_param_descs[i].id);
    }
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) {
            if (dirty_get(c, t->entry_base + i)) CONIC_UNSAVED_PUT(CONIC_UNSAVED_KIND_TABLE, t->id, i);
        }
    }
    if (km_unsaved(c)) CONIC_UNSAVED_PUT(CONIC_UNSAVED_KIND_KEYMAP, 0, 0);
#undef CONIC_UNSAVED_PUT
    if (total) *total = k;
    return n;
}

void conic_load(conic_core *c) {
    if (!c->hal || !c->hal->storage_read) return;
    /* 版を先に読む（無い = 版を書く前の保存。今の版として読む） */
    int vn = c->hal->storage_read(c->hal->ctx, CONIC_STORAGE_KEY_VERSION, load_buf, sizeof(load_buf));
    if (vn > 0) conic_storage_put(c, CONIC_STORAGE_KEY_VERSION, load_buf, (size_t)vn);
    if (c->storage_version_bad) return;
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        uint32_t key = CONIC_STORAGE_KEY_PARAM(conic_param_descs[i].id);
        int n = c->hal->storage_read(c->hal->ctx, key, load_buf, sizeof(load_buf));
        if (n > 0) conic_storage_put(c, key, load_buf, (size_t)n);
    }
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) {
            uint32_t key = CONIC_STORAGE_KEY_TABLE(t->id, i);
            int n = c->hal->storage_read(c->hal->ctx, key, load_buf, sizeof(load_buf));
            if (n > 0) conic_storage_put(c, key, load_buf, (size_t)n);
        }
    }
}

static bool km_unsaved(const conic_core *c) {
    return c->hal && c->hal->km_has_unsaved && c->hal->km_has_unsaved(c->hal->ctx);
}

bool conic_lock_dirty(const conic_core *c) {
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        if (c->param_cur[i] != c->param_saved[i] && conic_param_needs_unlock(conic_param_descs[i].id)) return true;
    }
    for (uint32_t i = 0; i < CONIC_TABLE_ENTRY_TOTAL; i++) {
        if (dirty_get(c, i)) return true;
    }
    return km_unsaved(c);
}

uint16_t conic_unsaved_count(const conic_core *c) {
    uint16_t n = 0;
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) n += c->param_cur[i] != c->param_saved[i];
    for (uint32_t i = 0; i < CONIC_TABLE_ENTRY_TOTAL; i++) n += dirty_get(c, i);
    if (km_unsaved(c)) n++;
    return n;
}

bool conic_has_unsaved(const conic_core *c) { return conic_unsaved_count(c) > 0; }

int conic_save(conic_core *c, uint16_t *written) {
    uint16_t n = 0;
    int st = CONIC_ST_OK;
    if (!c->hal || !c->hal->storage_write) return CONIC_ST_UNSUPPORTED;
    if (c->storage_version_bad) {
        /* 版の違う古い保存を消してから書く（消さないと、次の起動でまた読みに行く） */
        if (c->hal->storage_delete) {
            for (int i = 0; i < CONIC_PARAM_COUNT; i++)
                c->hal->storage_delete(c->hal->ctx, CONIC_STORAGE_KEY_PARAM(conic_param_descs[i].id));
            for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
                const conic_table_desc *t = &conic_table_descs[ti];
                for (uint16_t i = 0; i < t->count; i++) c->hal->storage_delete(c->hal->ctx, CONIC_STORAGE_KEY_TABLE(t->id, i));
            }
        }
        c->storage_version_bad = false;
        c->storage_version_written = false;
    }
    if (!c->storage_version_written) {
        uint8_t v[2];
        conic_put_u16(v, CONIC_STORAGE_VERSION);
        if (c->hal->storage_write(c->hal->ctx, CONIC_STORAGE_KEY_VERSION, v, 2) == 0) c->storage_version_written = true;
        else st = CONIC_ST_STORAGE;
    }
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        if (c->param_cur[i] == c->param_saved[i]) continue;
        uint8_t b[4];
        conic_put_u32(b, (uint32_t)c->param_cur[i]);
        if (c->hal->storage_write(c->hal->ctx, CONIC_STORAGE_KEY_PARAM(conic_param_descs[i].id), b, 4) != 0) {
            st = CONIC_ST_STORAGE;
            continue;
        }
        c->param_saved[i] = c->param_cur[i];
        n++;
    }
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) {
            if (!dirty_get(c, t->entry_base + i)) continue;
            if (c->hal->storage_write(c->hal->ctx, CONIC_STORAGE_KEY_TABLE(t->id, i), entry_ptr(c, t, i),
                                      c->table_len[t->entry_base + i]) != 0) {
                st = CONIC_ST_STORAGE;
                continue;
            }
            dirty_set(c, t->entry_base + i, false);
            n++;
        }
    }
    if (km_unsaved(c) && c->hal->km_save) {
        if (c->hal->km_save(c->hal->ctx) < 0) st = CONIC_ST_STORAGE;
        else n++;
    }
    if (written) *written = n;
    return st;
}

int conic_discard(conic_core *c, uint16_t *restored) {
    uint16_t n = 0;
    bool locked = conic_is_locked(c);
    for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
        if (c->param_cur[i] == c->param_saved[i]) continue;
        /* ロック中はロックの下のパラメーターを始めから対象にしない（通知を1度も出さない） */
        if (locked && conic_param_needs_unlock(conic_param_descs[i].id)) continue;
        c->param_cur[i] = c->param_saved[i];
        notify_param(c, conic_param_descs[i].id, c->param_cur[i]);
        n++;
    }
    for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
        const conic_table_desc *t = &conic_table_descs[ti];
        for (uint16_t i = 0; i < t->count; i++) {
            if (!dirty_get(c, t->entry_base + i)) continue;
            int len = -1;
            if (c->hal && c->hal->storage_read && !c->storage_version_bad)
                len = c->hal->storage_read(c->hal->ctx, CONIC_STORAGE_KEY_TABLE(t->id, i), load_buf, sizeof(load_buf));
            if (len <= 0 || conic_table_validate(c, t->id, i, load_buf, (size_t)len) != CONIC_ST_OK)
                table_default_entry(c, t, i);
            else
                table_put(c, t, i, load_buf, (size_t)len);
            dirty_set(c, t->entry_base + i, false);
            if (c->hal && c->hal->table_changed) c->hal->table_changed(c->hal->ctx, t->id, i);
            n++;
        }
    }
    if (km_unsaved(c) && c->hal->km_discard) {
        c->hal->km_discard(c->hal->ctx);
        conic_on_layer_order_changed(c);
        n++;
    }
    if (restored) *restored = n;
    return CONIC_ST_OK;
}

int conic_factory_reset(conic_core *c, uint32_t scope) {
    int st = CONIC_ST_OK;
    bool can_delete = c->hal && c->hal->storage_delete;
    if (scope & CONIC_FACTORY_SCOPE_PARAMS) {
        for (int i = 0; i < CONIC_PARAM_COUNT; i++) {
            int32_t def = conic_param_descs[i].def;
            if (can_delete && c->hal->storage_delete(c->hal->ctx, CONIC_STORAGE_KEY_PARAM(conic_param_descs[i].id)) != 0)
                st = CONIC_ST_STORAGE;
            c->param_saved[i] = def;
            if (c->param_cur[i] != def) {
                c->param_cur[i] = def;
                notify_param(c, conic_param_descs[i].id, def);
            }
        }
    }
    if (scope & CONIC_FACTORY_SCOPE_TABLES) {
        for (int ti = 0; ti < CONIC_TABLE_COUNT; ti++) {
            const conic_table_desc *t = &conic_table_descs[ti];
            for (uint16_t i = 0; i < t->count; i++) {
                if (can_delete && c->hal->storage_delete(c->hal->ctx, CONIC_STORAGE_KEY_TABLE(t->id, i)) != 0)
                    st = CONIC_ST_STORAGE;
                table_default_entry(c, t, i);
                dirty_set(c, t->entry_base + i, false);
                if (c->hal && c->hal->table_changed) c->hal->table_changed(c->hal->ctx, t->id, i);
            }
        }
    }
    if (scope & CONIC_FACTORY_SCOPE_KEYMAP) {
        if (!c->hal || !c->hal->km_factory_reset) st = st ? st : CONIC_ST_UNSUPPORTED;
        else if (c->hal->km_factory_reset(c->hal->ctx) < 0) st = CONIC_ST_STORAGE;
        conic_on_layer_order_changed(c);
    }
    if (scope & CONIC_FACTORY_SCOPE_BLUETOOTH) {
        if (!c->hal || !c->hal->bt_clear) st = st ? st : CONIC_ST_UNSUPPORTED;
        else c->hal->bt_clear(c->hal->ctx, 0xFF);
    }
    return st;
}
