#!/usr/bin/env python3
"""Conic Link の定義（schema/conic_link.json）から C のヘッダーと TypeScript を作る。

使い方:
  python3 tools/gen.py            作る（core/gen/conic_schema.h・gen/ts/conic_schema.ts・gen/ts/codec.ts）
  python3 tools/gen.py --check    作った物が定義と合っているかだけ確かめる（違えば 1 で終わる）

Python 3 の標準ライブラリだけを使う。ほかの道具（keymap_to_c.py）からは load() と encode_entry() を使う。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCHEMA_PATH = ROOT / "schema" / "conic_link.json"
OUT_C = ROOT / "core" / "gen" / "conic_schema.h"
OUT_TS = ROOT / "gen" / "ts" / "conic_schema.ts"
OUT_CODEC = ROOT / "gen" / "ts" / "codec.ts"
README = ROOT / "README.md"
README_START = "<!-- gen.py: ここから下は定義から作る。手で直さない -->"
README_END = "<!-- gen.py: ここまで -->"
CODEC_TEMPLATE = ROOT / "tools" / "templates" / "codec.ts"

TYPE_SIZE = {"u8": 1, "i8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4, "binding": 10}
TYPE_RANGE = {
    "u8": (0, 0xFF), "i8": (-0x80, 0x7F), "u16": (0, 0xFFFF), "i16": (-0x8000, 0x7FFF),
    "u32": (0, 0xFFFFFFFF), "i32": (-0x80000000, 0x7FFFFFFF),
}
C_FIELD_TYPE = {"u8": 1, "i8": 2, "u16": 3, "i16": 4, "u32": 5, "i32": 6, "binding": 7, "struct": 8}
PARAM_TYPE = {"int": 0, "bool": 1, "enum": 2}


class SchemaError(Exception):
    pass


# ---------------------------------------------------------------- 読み込みと展開

def fnv1a32(data: bytes) -> int:
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def resolve(value, consts):
    """"KEY_COUNT" や "POINTER_DEVICES*LAYER_CAPACITY" を数にする。"""
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        result = 1
        for part in value.split("*"):
            part = part.strip()
            if part in consts:
                result *= consts[part]
            else:
                result *= int(part, 0)
        return result
    raise SchemaError(f"数にできない: {value!r}")


def expand_params(schema):
    templates = schema["param_templates"]
    params = []
    for group in schema["param_groups"]:
        items = []
        for tname in group.get("templates", []):
            items.extend(dict(p) for p in templates[tname])
        items.extend(dict(p) for p in group.get("params", []))
        overrides = group.get("defaults", {})
        seen = set()
        for p in items:
            if p["item"] in seen:
                raise SchemaError(f"{group['name']}: 項目 {p['item']} が重なっている")
            seen.add(p["item"])
            if not 0 <= p["item"] <= 255:
                raise SchemaError(f"{group['name']}: 項目 {p['item']} が 0..255 の外")
            ptype = p["type"]
            if ptype == "bool":
                p.setdefault("min", 0)
                p.setdefault("max", 1)
            if p["name"] in overrides:
                p["default"] = overrides[p["name"]]
            pid = (group["id"] << 8) | p["item"]
            full = f"{group['name']}_{p['name']}"
            step = p.get("step", 1)
            if not p["min"] <= p["default"] <= p["max"]:
                raise SchemaError(f"{full}: 既定 {p['default']} が範囲の外")
            if (p["default"] - p["min"]) % step:
                raise SchemaError(f"{full}: 既定 {p['default']} が刻み {step} に合わない")
            flags = 0
            if group.get("device") in ("left", "both"):
                flags |= 1  # 左手にも届ける
            if "reboot" in p.get("flags", []):
                flags |= 2
            if p.get("reserved"):
                flags |= 4  # 予約（ファームウェアが使っていない）
            params.append({
                "id": pid, "name": full, "group": group["name"], "group_id": group["id"],
                "item": p["item"], "item_name": p["name"], "type": ptype,
                "min": p["min"], "max": p["max"], "default": p["default"], "step": step,
                "scale": p.get("scale", 1), "unit": p.get("unit", ""), "label": p.get("label", ""),
                "enum": p.get("enum"), "device": group.get("device", "right"), "flags": flags,
                "lock": bool(p.get("lock")), "reserved": bool(p.get("reserved")),
            })
    params.sort(key=lambda x: x["id"])
    ids = [p["id"] for p in params]
    if len(ids) != len(set(ids)):
        raise SchemaError("パラメーターの番号が重なっている")
    return params


def layout_fields(fields, consts, base=0):
    """表の1件の並び。offset と大きさを決める。"""
    out = []
    off = base
    for f in fields:
        f = dict(f)
        count = resolve(f.get("array", 1), consts)
        if f["type"] == "struct":
            sub, stride = layout_fields(f["fields"], consts, 0)
            f["fields"] = sub
            f["stride"] = stride
        else:
            if f["type"] not in TYPE_SIZE:
                raise SchemaError(f"知らない型 {f['type']}")
            f["stride"] = TYPE_SIZE[f["type"]]
            if f["type"] != "binding":
                lo, hi = TYPE_RANGE[f["type"]]
                f["min"] = resolve(f.get("min", lo), consts)
                f["max"] = resolve(f.get("max", hi), consts)
        f["count"] = count
        f["is_array"] = "array" in f
        f["offset"] = off
        off += f["stride"] * count
        out.append(f)
    return out, off - base


def expand_tables(schema, consts):
    tables = []
    for t in schema["tables"]:
        fields, size = layout_fields(t["fields"], consts)
        names = [f["name"] for f in fields]
        var = None
        for f in fields:
            if "count_field" in f:
                if f is not fields[-1]:
                    raise SchemaError(f"{t['name']}: 長さの変わる並びは最後に置く")
                if f["count_field"] not in names:
                    raise SchemaError(f"{t['name']}: count_field が無い")
                var = f
        entry_max = size
        entry_min = var["offset"] if var else size
        tables.append({
            "id": t["id"], "name": t["name"], "label": t.get("label", ""),
            "count": resolve(t["count"], consts), "fields": fields,
            "entry_min": entry_min, "entry_max": entry_max,
            "entry_default": t.get("entry_default", {}), "defaults": t.get("defaults", []),
            "index_note": t.get("index_note", ""),
        })
    if any(tb["entry_max"] + 3 > consts["MAX_PAYLOAD"] for tb in tables):
        raise SchemaError("表の1件が payload に入り切らない")
    return tables


def load():
    raw = SCHEMA_PATH.read_bytes()
    schema = json.loads(raw)
    canonical = json.dumps(schema, sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode()
    consts = dict(schema["constants"])
    model = {
        "schema": schema,
        "hash": fnv1a32(canonical),
        "consts": consts,
        "params": expand_params(schema),
        "tables": expand_tables(schema, consts),
    }
    ops = [c["op"] for c in schema["commands"]]
    if len(ops) != len(set(ops)):
        raise SchemaError("命令の番号が重なっている")
    return model


# ---------------------------------------------------------------- 表の1件の符号化（ほかの道具からも使う）

def _put(buf, off, ftype, value):
    if ftype == "binding":
        if value is None:
            value = (0xFFFF, 0, 0)
        if isinstance(value, dict):
            value = (value["behavior"], value.get("param1", 0), value.get("param2", 0))
        beh, p1, p2 = value
        buf[off:off + 10] = (beh & 0xFFFF).to_bytes(2, "little") + (p1 & 0xFFFFFFFF).to_bytes(4, "little") \
            + (p2 & 0xFFFFFFFF).to_bytes(4, "little")
        return
    size = TYPE_SIZE[ftype]
    signed = ftype.startswith("i")
    buf[off:off + size] = int(value).to_bytes(size, "little", signed=signed)


def _default_of(f):
    if f["type"] == "binding":
        return None
    if f["type"] == "struct":
        return []
    return f.get("default", 0)


def _encode_fields(buf, base, fields, values):
    for f in fields:
        v = values.get(f["name"], _default_of(f) if not f["is_array"] else None)
        if f["type"] == "struct":
            items = v or []
            for i, item in enumerate(items):
                _encode_fields(buf, base + f["offset"] + i * f["stride"], f["fields"], item)
            continue
        if f["is_array"]:
            arr = v if v is not None else [_default_of(f)] * f["count"]
            arr = list(arr) + [_default_of(f)] * (f["count"] - len(arr))
            for i in range(f["count"]):
                _put(buf, base + f["offset"] + i * f["stride"], f["type"], arr[i])
        else:
            _put(buf, base + f["offset"], f["type"], v)


def encode_entry(model, table, values):
    t = table if isinstance(table, dict) else next(x for x in model["tables"] if x["name"] == table or x["id"] == table)
    merged = dict(t["entry_default"])
    merged.update(values)
    buf = bytearray(t["entry_max"])
    _encode_fields(buf, 0, t["fields"], merged)
    var = next((f for f in t["fields"] if "count_field" in f), None)
    if var is not None:
        n = merged.get(var["count_field"], 0)
        return bytes(buf[: var["offset"] + n * var["stride"]])
    return bytes(buf)


# ---------------------------------------------------------------- C

def cname(s):
    return s.upper().replace("-", "_")


def c_header(model):
    s = model["schema"]
    consts = model["consts"]
    L = []
    a = L.append
    a("/* 作った物（tools/gen.py）。手で直さない。定義 = conic/schema/conic_link.json */")
    a("#ifndef CONIC_SCHEMA_H")
    a("#define CONIC_SCHEMA_H")
    a("")
    a("#include <stdbool.h>")
    a("#include <stdint.h>")
    a("")
    a(f"#define CONIC_PROTOCOL_VERSION {s['protocol_version']}")
    a(f"#define CONIC_SCHEMA_HASH 0x{model['hash']:08X}u")
    for k, v in consts.items():
        a(f"#define CONIC_{k} {v}")
    a("")
    a("/* kind */")
    for k in s["kinds"]:
        a(f"#define CONIC_KIND_{k['name']} {k['value']}")
    a("")
    a("/* status */")
    for st in s["status"]:
        a(f"#define CONIC_ST_{st['name']} {st['value']}")
    a("")
    a("/* 命令 */")
    for c in s["commands"]:
        a(f"#define CONIC_OP_{c['name']} 0x{c['op']:02X}")
    a("")
    a("/* ロックの下の命令（定義の \"lock\": true）。ロック中は実行せず CONIC_ST_LOCKED を返す */")
    a("static inline bool conic_op_needs_unlock(uint8_t op) {")
    a("    switch (op) {")
    for c in s["commands"]:
        if c.get("lock") is True:
            a(f"    case CONIC_OP_{c['name']}:")
    a("        return true;")
    a("    default:")
    a("        return false;")
    a("    }")
    a("}")
    a("")
    a("/* ロック中、保存していない「ロックの下の変更」がある時だけ止める命令（定義の \"lock\": \"dirty\"） */")
    a("static inline bool conic_op_locked_when_dirty(uint8_t op) {")
    a("    switch (op) {")
    for c in s["commands"]:
        if c.get("lock") == "dirty":
            a(f"    case CONIC_OP_{c['name']}:")
    a("        return true;")
    a("    default:")
    a("        return false;")
    a("    }")
    a("}")
    a("")
    a("/* 機能の印 */")
    for c in s["capabilities"]:
        a(f"#define CONIC_CAP_{c['name']} (1u << {c['bit']})")
    a("")
    a("/* 知らせの印 */")
    for c in s["telemetry"]:
        a(f"#define CONIC_TELEM_{c['name']} (1u << {c['bit']})")
    a("")
    for ename, vals in s["enums"].items():
        a(f"/* {ename} */")
        for v in vals:
            a(f"#define CONIC_{cname(ename)}_{v['name']} {v['value']}")
        a("")
    a("/* パラメーターの型と印 */")
    for k, v in PARAM_TYPE.items():
        a(f"#define CONIC_PTYPE_{k.upper()} {v}")
    a("#define CONIC_PFLAG_LEFT (1u << 0)")
    a("#define CONIC_PFLAG_REBOOT (1u << 1)")
    a("")
    a("/* パラメーターのまとまり */")
    for g in s["param_groups"]:
        a(f"#define CONIC_PGROUP_{cname(g['name'])} 0x{g['id']:02X}")
    a("")
    a("/* 共通の並びの項目（まとまりの番号 << 8 と足す） */")
    for tname, items in s["param_templates"].items():
        for p in items:
            a(f"#define CONIC_PITEM_{cname(tname)}_{cname(p['name'])} {p['item']}")
    a("")
    a(f"#define CONIC_PARAM_COUNT {len(model['params'])}")
    a("/* パラメーターの番号（PID）と並びの位置（PIX） */")
    for i, p in enumerate(model["params"]):
        a(f"#define CONIC_PID_{cname(p['name'])} 0x{p['id']:04X}")
        a(f"#define CONIC_PIX_{cname(p['name'])} {i}")
    a("")
    a("typedef struct {")
    a("    uint16_t id;")
    a("    uint8_t type;")
    a("    uint8_t flags;")
    a("    int32_t min;")
    a("    int32_t max;")
    a("    int32_t def;")
    a("    int32_t step;")
    a("} conic_param_desc;")
    a("")
    a("/* 表 */")
    a(f"#define CONIC_TABLE_COUNT {len(model['tables'])}")
    total_bytes = 0
    total_entries = 0
    for t in model["tables"]:
        n = cname(t["name"])
        a(f"#define CONIC_TABLE_{n} {t['id']}")
        a(f"#define CONIC_TABLE_{n}_COUNT {t['count']}")
        a(f"#define CONIC_TABLE_{n}_ENTRY_MIN {t['entry_min']}")
        a(f"#define CONIC_TABLE_{n}_ENTRY_MAX {t['entry_max']}")
        for f in t["fields"]:
            a(f"#define CONIC_T_{n}_{cname(f['name'])}_OFF {f['offset']}")
            if f["is_array"]:
                a(f"#define CONIC_T_{n}_{cname(f['name'])}_STRIDE {f['stride']}")
            for sf in f.get("fields", []) if f["type"] == "struct" else []:
                a(f"#define CONIC_T_{n}_{cname(f['name'])}_{cname(sf['name'])}_OFF {sf['offset']}")
            for bname, bit in f.get("bits", {}).items():
                a(f"#define CONIC_T_{n}_{cname(f['name'])}_{bname} (1u << {bit})")
        total_bytes += t["count"] * t["entry_max"]
        total_entries += t["count"]
    a(f"#define CONIC_TABLE_DATA_BYTES {total_bytes}")
    a(f"#define CONIC_TABLE_ENTRY_TOTAL {total_entries}")
    a("")
    for k, v in C_FIELD_TYPE.items():
        a(f"#define CONIC_FT_{k.upper()} {v}")
    a("")
    a("typedef struct {")
    a("    uint16_t offset;   /* 1件の先頭から（親が struct ならその1つ分の先頭から） */")
    a("    uint8_t type;      /* CONIC_FT_* */")
    a("    int8_t parent;     /* 親の struct の位置（-1 = 上の段） */")
    a("    uint16_t count;    /* 並びの数（並びでなければ 1） */")
    a("    uint16_t stride;   /* 並びの1つ分の大きさ */")
    a("    int8_t count_field;/* 長さを決める項目の位置（-1 = 決まった長さ） */")
    a("    int64_t min;")
    a("    int64_t max;")
    a("} conic_field_desc;")
    a("")
    a("typedef struct {")
    a("    uint8_t id;")
    a("    uint16_t count;")
    a("    uint16_t entry_min;")
    a("    uint16_t entry_max;")
    a("    uint32_t data_offset;   /* 表の置き場の中の先頭 */")
    a("    uint16_t entry_base;    /* 全部の表を通した1件目の通し番号 */")
    a("    uint8_t field_first;")
    a("    uint8_t field_count;")
    a("    uint16_t template_offset; /* conic_table_blob の中の1件の既定 */")
    a("    uint16_t template_len;")
    a("} conic_table_desc;")
    a("")
    a("typedef struct {")
    a("    uint8_t table;")
    a("    uint16_t index;")
    a("    uint16_t offset; /* conic_table_blob の中 */")
    a("    uint16_t len;")
    a("} conic_table_default;")
    a("")
    a("#ifdef CONIC_SCHEMA_DEFINE_TABLES")
    a("static const conic_param_desc conic_param_descs[CONIC_PARAM_COUNT] = {")
    for p in model["params"]:
        a(f"    {{0x{p['id']:04X}, {PARAM_TYPE[p['type']]}, {p['flags']}, {p['min']}, {p['max']}, {p['default']}, {p['step']}}}, /* {p['name']} */")
    a("};")
    a("#endif")
    a("")
    a("/* ロックの下のパラメーター（定義の \"lock\": true）。ロック中は値を変えられない */")
    a("static inline bool conic_param_needs_unlock(uint16_t id) {")
    a("    switch (id) {")
    for p in model["params"]:
        if p["lock"]:
            a(f"    case 0x{p['id']:04X}: /* {p['name']} */")
    a("        return true;")
    a("    default:")
    a("        return false;")
    a("    }")
    a("}")
    a("")
    a("/* 予約のパラメーター（定義の \"reserved\": true・PARAM_DESC の flags の bit 2）。受けて覚えるが、ファームウェアは使っていない */")
    a("static inline bool conic_param_is_reserved(uint16_t id) {")
    a("    switch (id) {")
    for p in model["params"]:
        if p["reserved"]:
            a(f"    case 0x{p['id']:04X}: /* {p['name']} */")
    a("        return true;")
    a("    default:")
    a("        return false;")
    a("    }")
    a("}")
    a("")
    a("#ifdef CONIC_SCHEMA_DEFINE_TABLES")
    # 表の記述
    fdescs = []
    blob = bytearray()
    tdescs = []
    defaults = []
    data_off = 0
    entry_base = 0
    for t in model["tables"]:
        first = len(fdescs)

        def add_fields(fields, parent):
            for f in fields:
                idx = len(fdescs)
                cf = -1
                if "count_field" in f:
                    cf = next(i for i in range(first, len(fdescs)) if fdescs[i]["name"] == f["count_field"] and fdescs[i]["parent"] == -1)
                fdescs.append({"name": f["name"], "offset": f["offset"], "type": C_FIELD_TYPE[f["type"]], "parent": parent,
                               "count": f["count"], "stride": f["stride"], "count_field": cf - first if cf >= 0 else -1,
                               "min": f.get("min", 0), "max": f.get("max", 0)})
                if f["type"] == "struct":
                    add_fields(f["fields"], idx - first)
        add_fields(t["fields"], -1)
        tmpl = encode_entry(model, t, {})
        toff = len(blob)
        blob += tmpl
        for d in t["defaults"]:
            data = encode_entry(model, t, d["values"])
            defaults.append((t["id"], d["index"], len(blob), len(data)))
            blob += data
        tdescs.append((t, data_off, entry_base, first, len(fdescs) - first, toff, len(tmpl)))
        data_off += t["count"] * t["entry_max"]
        entry_base += t["count"]
    a(f"#define CONIC_FIELD_DESC_COUNT {len(fdescs)}")
    a("static const conic_field_desc conic_field_descs[CONIC_FIELD_DESC_COUNT] = {")
    for f in fdescs:
        a(f"    {{{f['offset']}, {f['type']}, {f['parent']}, {f['count']}, {f['stride']}, {f['count_field']}, {f['min']}LL, {f['max']}LL}}, /* {f['name']} */")
    a("};")
    a("")
    a("static const conic_table_desc conic_table_descs[CONIC_TABLE_COUNT] = {")
    for t, doff, ebase, ff, fc, toff, tlen in tdescs:
        a(f"    {{{t['id']}, {t['count']}, {t['entry_min']}, {t['entry_max']}, {doff}, {ebase}, {ff}, {fc}, {toff}, {tlen}}}, /* {t['name']} */")
    a("};")
    a("")
    a(f"#define CONIC_TABLE_BLOB_BYTES {len(blob)}")
    a("static const uint8_t conic_table_blob[CONIC_TABLE_BLOB_BYTES] = {")
    for i in range(0, len(blob), 16):
        a("    " + ", ".join(f"0x{b:02X}" for b in blob[i:i + 16]) + ",")
    a("};")
    a("")
    a(f"#define CONIC_TABLE_DEFAULT_COUNT {len(defaults)}")
    a("static const conic_table_default conic_table_defaults[CONIC_TABLE_DEFAULT_COUNT] = {")
    for tid, idx, off, ln in defaults:
        a(f"    {{{tid}, {idx}, {off}, {ln}}},")
    a("};")
    a("#endif /* CONIC_SCHEMA_DEFINE_TABLES */")
    a("")
    a("#endif /* CONIC_SCHEMA_H */")
    return "\n".join(L) + "\n"


# ---------------------------------------------------------------- TypeScript

def ts_field(f):
    d = {"name": f["name"], "type": f["type"], "offset": f["offset"], "count": f["count"],
         "isArray": f["is_array"], "stride": f["stride"]}
    if "min" in f:
        d["min"] = f["min"]
        d["max"] = f["max"]
    if "count_field" in f:
        d["countField"] = f["count_field"]
    if f["type"] == "struct":
        d["fields"] = [ts_field(x) for x in f["fields"]]
    if "default" in f:
        d["default"] = f["default"]
    for k in ("enum", "bits", "note"):
        if k in f:
            d[k] = f[k]
    return d


def js_rows(o):
    """並びは1件1行、それ以外は1行の JSON にする"""
    if isinstance(o, list):
        return "[\n" + "".join("  " + json.dumps(x, ensure_ascii=False) + ",\n" for x in o) + "]"
    if isinstance(o, dict) and len(json.dumps(o, ensure_ascii=False)) > 100:
        return "{\n" + "".join(f"  {json.dumps(k, ensure_ascii=False)}: {json.dumps(v, ensure_ascii=False)},\n" for k, v in o.items()) + "}"
    return json.dumps(o, ensure_ascii=False)


def ts_schema(model):
    s = model["schema"]
    js = js_rows
    L = []
    a = L.append
    a("// 作った物（tools/gen.py）。手で直さない。定義 = conic/schema/conic_link.json")
    a("/* eslint-disable */")
    a("")
    a(f"export const PROTOCOL_VERSION = {s['protocol_version']};")
    a(f"export const SCHEMA_HASH = 0x{model['hash']:08x};")
    a(f"export const CONST = {js(model['consts'])} as const;")
    a("")
    a(f"export const Kind = {js({k['name']: k['value'] for k in s['kinds']})} as const;")
    a(f"export const Status = {js({k['name']: k['value'] for k in s['status']})} as const;")
    a(f"export const STATUS_LABEL: Record<number, string> = {js({k['value']: k['label'] for k in s['status']})};")
    a(f"export const Op = {js({c['name']: c['op'] for c in s['commands']})} as const;")
    a("export type OpName = keyof typeof Op;")
    a(f"export const Capability = {js({c['name']: 1 << c['bit'] for c in s['capabilities']})} as const;")
    a(f"export const Telemetry = {js({c['name']: 1 << c['bit'] for c in s['telemetry']})} as const;")
    a(f"export const ENUMS = {js(s['enums'])} as const;")
    a("")
    a("export type FieldType = 'u8' | 'i8' | 'u16' | 'i16' | 'u32' | 'i32' | 'binding' | 'struct' | 'str8' | 'bytes' | 'bytes8' | 'list';")
    a("export interface PayloadField { name: string; type: FieldType; count?: 'u8'; len?: number; fields?: PayloadField[]; enum?: string; note?: string; bits?: Record<string, number>; bits_from?: string }")
    a("export interface CommandDef { op: number; name: string; group: string; label: string; event?: boolean; lock?: boolean | 'dirty'; req?: PayloadField[]; resp: PayloadField[]; note?: string }")
    cmds = []
    by_name = {c["name"]: c for c in s["commands"]}
    for c in s["commands"]:
        c = dict(c)
        if isinstance(c.get("resp"), str):
            c["resp"] = by_name[c["resp"]]["resp"]
        cmds.append(c)
    a(f"export const COMMANDS: CommandDef[] = {js(cmds)};")
    a("")
    a("export interface ParamDef { id: number; name: string; group: string; groupId: number; item: number; itemName: string; type: 'int' | 'bool' | 'enum'; min: number; max: number; default: number; step: number; scale: number; unit: string; label: string; enum?: string | null; device: string; flags: number; lock: boolean; reserved: boolean }")
    params = [{"id": p["id"], "name": p["name"], "group": p["group"], "groupId": p["group_id"], "item": p["item"],
               "itemName": p["item_name"], "type": p["type"], "min": p["min"], "max": p["max"], "default": p["default"],
               "step": p["step"], "scale": p["scale"], "unit": p["unit"], "label": p["label"], "enum": p["enum"],
               "device": p["device"], "flags": p["flags"], "lock": p["lock"], "reserved": p["reserved"]} for p in model["params"]]
    a(f"export const PARAMS: ParamDef[] = {js(params)};")
    a(f"export const ParamId = {js({p['name']: p['id'] for p in model['params']})} as const;")
    a("export type ParamName = keyof typeof ParamId;")
    a(f"export const PARAM_GROUPS = {js([{'id': g['id'], 'name': g['name'], 'label': g['label'], 'device': g.get('device', 'right')} for g in s['param_groups']])};")
    a("")
    a("export interface TableField { name: string; type: FieldType; offset: number; count: number; isArray: boolean; stride: number; min?: number; max?: number; countField?: string; fields?: TableField[]; default?: number; enum?: string; bits?: Record<string, number>; note?: string }")
    a("export interface TableDef { id: number; name: string; label: string; count: number; entryMin: number; entryMax: number; indexNote: string; fields: TableField[]; entryDefault: Record<string, unknown> }")
    tables = [{"id": t["id"], "name": t["name"], "label": t["label"], "count": t["count"], "entryMin": t["entry_min"],
               "entryMax": t["entry_max"], "indexNote": t["index_note"], "fields": [ts_field(f) for f in t["fields"]],
               "entryDefault": t["entry_default"]} for t in model["tables"]]
    a(f"export const TABLES: TableDef[] = {js(tables)};")
    a(f"export const TableId = {js({t['name']: t['id'] for t in model['tables']})} as const;")
    a("export type TableName = keyof typeof TableId;")
    return "\n".join(L) + "\n"


def codec_ts():
    body = CODEC_TEMPLATE.read_text()
    return "// 作った物（tools/gen.py が tools/templates/codec.ts を写した）。手で直さない。\n" + body


# ---------------------------------------------------------------- README の早見

def readme_section(model):
    s = model["schema"]
    L = [README_START, "", f"定義のハッシュ `0x{model['hash']:08X}`・決まりの版 {s['protocol_version']}・"
         f"命令 {len(s['commands'])}・パラメーター {len(model['params'])}・表 {len(model['tables'])}", ""]
    L += ["### 命令", "", "ロックの列が「要」の命令は、キーボードのロックが外れている時だけ受ける（ロック中は LOCKED）。「変更あり」の命令は、ロック中に、ロックの下の物（キーの割り当て・レイヤー・表・ロックの下のパラメーター）に保存していない変更がある時だけ LOCKED。", "",
          "| 番号 | 名前 | 意味 | ロック | 頼み | 返事 |", "|---|---|---|---|---|---|"]
    by_name = {c["name"]: c for c in s["commands"]}

    def fields(fs):
        if isinstance(fs, str):
            return f"{fs} と同じ"
        if not fs:
            return "なし"
        out = []
        for f in fs:
            if f["type"] == "list":
                out.append(f"{f['name']}[u8 個]{{" + ", ".join(f"{x['name']} {x['type']}" for x in f["fields"]) + "}")
            else:
                note = f"（{f['note']}）" if f.get("note") else ""
                ln = f"[{f['len']}]" if f.get("len") else ""
                out.append(f"{f['name']} {f['type']}{ln}{note}")
        return ", ".join(out)
    for c in s["commands"]:
        req = "（知らせ）" if c.get("event") else fields(c.get("req", []))
        lk = {True: "要", "dirty": "変更あり"}.get(c.get("lock"), "")
        L.append(f"| 0x{c['op']:02X} | {c['name']} | {c['label']} | {lk} | {req} | {fields(c.get('resp', []))} |")
    L += ["", "### status", "", " / ".join(f"{x['value']} {x['name']}" for x in s["status"]), ""]
    L += ["### パラメーター", "", "ロックの列が「要」のパラメーターは、ロック中に値を変えられない（PARAM_SET・PARAM_RESET が LOCKED）。", "",
          "| 番号 | 名前 | 意味 | ロック | 最小 | 最大 | 既定 | 単位 |", "|---|---|---|---|---|---|---|---|"]
    for p in model["params"]:
        unit = p["unit"] + (f"（刻み {p['step']}）" if p["step"] > 1 else "")
        L.append(f"| 0x{p['id']:04X} | {p['name']} | {('（予約）' if p['reserved'] else '') + p['label']} | {'要' if p['lock'] else ''} | {p['min']} | {p['max']} | {p['default']} | {unit} |")
    L += ["", "### 表", "", "| 番号 | 名前 | 意味 | 件数 | 1件のバイト | 1件の並び（offset:名前 型） |", "|---|---|---|---|---|---|"]
    for t in model["tables"]:
        parts = []
        for f in t["fields"]:
            if f["type"] == "struct":
                sub = " ".join(f"{x['name']} {x['type']}" for x in f["fields"])
                parts.append(f"{f['offset']}:{f['name']}[{f['count_field']}]{{{sub}}}")
            else:
                arr = f"[{f['count']}]" if f["is_array"] else ""
                parts.append(f"{f['offset']}:{f['name']} {f['type']}{arr}")
        size = f"{t['entry_min']}〜{t['entry_max']}" if t["entry_min"] != t["entry_max"] else str(t["entry_max"])
        cnt = f"{t['count']}" + (f"（{t['index_note']}）" if t["index_note"] else "")
        L.append(f"| {t['id']} | {t['name']} | {t['label']} | {cnt} | {size} | {' / '.join(parts)} |")
    L += ["", README_END]
    return "\n".join(L) + "\n"


def readme_text(model):
    head = README.read_text() if README.exists() else "# conic\n\n"
    if README_START in head:
        before = head.split(README_START)[0]
        after = head.split(README_END, 1)[1] if README_END in head else ""
    else:
        before, after = head.rstrip("\n") + "\n\n", ""
    return before + readme_section(model) + after.lstrip("\n")


# ---------------------------------------------------------------- main

def outputs(model):
    return {OUT_C: c_header(model), OUT_TS: ts_schema(model), OUT_CODEC: codec_ts(), README: readme_text(model)}


def main(argv):
    try:
        model = load()
    except SchemaError as e:
        print(f"定義のエラー: {e}", file=sys.stderr)
        return 2
    outs = outputs(model)
    if "--check" in argv:
        bad = [p for p, text in outs.items() if not p.exists() or p.read_text() != text]
        for p in bad:
            print(f"定義と合わない: {p.relative_to(ROOT)}（make gen で作り直す）", file=sys.stderr)
        if not bad:
            print(f"gen --check: 合っている（hash 0x{model['hash']:08X}・パラメーター {len(model['params'])}・表 {len(model['tables'])}・命令 {len(model['schema']['commands'])}）")
        return 1 if bad else 0
    for p, text in outs.items():
        p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_text() != text:
            p.write_text(text)
    print(f"gen: hash 0x{model['hash']:08X}・パラメーター {len(model['params'])}・表 {len(model['tables'])}・命令 {len(model['schema']['commands'])}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
