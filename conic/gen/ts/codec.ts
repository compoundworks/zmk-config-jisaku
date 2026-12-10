// 作った物（tools/gen.py が tools/templates/codec.ts を写した）。手で直さない。
// Conic Link の符号化と復号（枠・packet・命令の payload・表の1件）。
// 中身の決まりは conic_schema.ts（定義から作った物）を読んで動く。
// node --experimental-strip-types でそのまま走るよう、enum・namespace・引数のプロパティは使わない。
import { COMMANDS, TABLES, Kind, CONST } from './conic_schema.ts';
import type { CommandDef, PayloadField, TableDef, TableField } from './conic_schema.ts';

export interface Binding { behavior: number; param1: number; param2: number }
export const EMPTY_BINDING: Binding = { behavior: 0xffff, param1: 0, param2: 0 };

export interface Packet { kind: number; seq: number; op: number; status: number; payload: Uint8Array }

// ---------------------------------------------------------------- CRC と COBS

export function crc16(data: Uint8Array): number {
  let crc = 0xffff;
  for (let i = 0; i < data.length; i++) {
    crc ^= data[i] << 8;
    for (let b = 0; b < 8; b++) {
      crc = crc & 0x8000 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
    }
  }
  return crc;
}

export function cobsEncode(src: Uint8Array): Uint8Array {
  const out = new Uint8Array(src.length + Math.ceil(src.length / 254) + 1);
  let codeIdx = 0;
  let o = 1;
  let code = 1;
  for (let i = 0; i < src.length; i++) {
    if (src[i] === 0) {
      out[codeIdx] = code;
      codeIdx = o++;
      code = 1;
    } else {
      out[o++] = src[i];
      code++;
      if (code === 0xff) {
        out[codeIdx] = code;
        codeIdx = o++;
        code = 1;
      }
    }
  }
  out[codeIdx] = code;
  return out.slice(0, o);
}

export function cobsDecode(src: Uint8Array): Uint8Array | null {
  const out = new Uint8Array(src.length);
  let i = 0;
  let o = 0;
  while (i < src.length) {
    const code = src[i];
    if (code === 0 || i + code > src.length) return null;
    i++;
    for (let k = 1; k < code; k++) out[o++] = src[i++];
    if (code !== 0xff && i < src.length) out[o++] = 0;
  }
  return out.slice(0, o);
}

// ---------------------------------------------------------------- packet

export function encodePacket(p: Packet): Uint8Array {
  if (p.payload.length > CONST.MAX_PAYLOAD) throw new Error('payload が大きすぎる');
  const raw = new Uint8Array(4 + p.payload.length + 2);
  raw[0] = p.kind; raw[1] = p.seq; raw[2] = p.op; raw[3] = p.status;
  raw.set(p.payload, 4);
  const crc = crc16(raw.subarray(0, 4 + p.payload.length));
  raw[raw.length - 2] = crc & 0xff;
  raw[raw.length - 1] = crc >> 8;
  const enc = cobsEncode(raw);
  const frame = new Uint8Array(enc.length + 1);
  frame.set(enc, 0);
  return frame;
}

export function decodePacket(cobs: Uint8Array): Packet | null {
  const raw = cobsDecode(cobs);
  if (!raw || raw.length < 6 || raw.length > 6 + CONST.MAX_PAYLOAD) return null;
  const crc = raw[raw.length - 2] | (raw[raw.length - 1] << 8);
  if (crc16(raw.subarray(0, raw.length - 2)) !== crc) return null;
  return { kind: raw[0], seq: raw[1], op: raw[2], status: raw[3], payload: raw.slice(4, raw.length - 2) };
}

/** 流れてくるバイトから packet を取り出す（壊れた枠・長すぎる枠は捨てる）。 */
export class FrameReader {
  buf: number[] = [];
  overflow = false;
  dropped = 0;
  push(bytes: Uint8Array): Packet[] {
    const out: Packet[] = [];
    const max = (6 + CONST.MAX_PAYLOAD) + 4;
    for (const b of bytes) {
      if (b === 0) {
        if (!this.overflow && this.buf.length > 0) {
          const p = decodePacket(Uint8Array.from(this.buf));
          if (p) out.push(p); else this.dropped++;
        } else if (this.overflow) this.dropped++;
        this.buf = [];
        this.overflow = false;
      } else if (!this.overflow) {
        this.buf.push(b);
        if (this.buf.length > max) this.overflow = true;
      }
    }
    return out;
  }
}

// ---------------------------------------------------------------- 読み書きの道具

class Writer {
  bytes: number[] = [];
  u8(v: number) { this.bytes.push(v & 0xff); }
  u16(v: number) { this.u8(v); this.u8(v >> 8); }
  u32(v: number) { this.u16(v & 0xffff); this.u16((v >>> 16) & 0xffff); }
  binding(b: Binding) { this.u16(b.behavior); this.u32(b.param1 >>> 0); this.u32(b.param2 >>> 0); }
  raw(b: Uint8Array) { for (const x of b) this.bytes.push(x); }
  done(): Uint8Array { return Uint8Array.from(this.bytes); }
}

class Reader {
  dv: DataView;
  pos = 0;
  data: Uint8Array;
  constructor(data: Uint8Array) {
    this.data = data;
    this.dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
  }
  need(n: number) { if (this.pos + n > this.data.length) throw new Error('payload が短い'); }
  u8() { this.need(1); return this.dv.getUint8(this.pos++); }
  i8() { this.need(1); return this.dv.getInt8(this.pos++); }
  u16() { this.need(2); const v = this.dv.getUint16(this.pos, true); this.pos += 2; return v; }
  i16() { this.need(2); const v = this.dv.getInt16(this.pos, true); this.pos += 2; return v; }
  u32() { this.need(4); const v = this.dv.getUint32(this.pos, true); this.pos += 4; return v; }
  i32() { this.need(4); const v = this.dv.getInt32(this.pos, true); this.pos += 4; return v; }
  binding(): Binding { return { behavior: this.u16(), param1: this.u32(), param2: this.u32() }; }
  rest(): Uint8Array { const r = this.data.slice(this.pos); this.pos = this.data.length; return r; }
  left() { return this.data.length - this.pos; }
}

function writeScalar(w: Writer, type: string, v: unknown) {
  switch (type) {
    case 'u8': case 'i8': w.u8(Number(v ?? 0)); break;
    case 'u16': case 'i16': w.u16(Number(v ?? 0)); break;
    case 'u32': case 'i32': w.u32(Number(v ?? 0)); break;
    case 'binding': w.binding((v as Binding) ?? EMPTY_BINDING); break;
    default: throw new Error(`型 ${type} は書けない`);
  }
}

function readScalar(r: Reader, type: string): unknown {
  switch (type) {
    case 'u8': return r.u8();
    case 'i8': return r.i8();
    case 'u16': return r.u16();
    case 'i16': return r.i16();
    case 'u32': return r.u32();
    case 'i32': return r.i32();
    case 'binding': return r.binding();
    default: throw new Error(`型 ${type} は読めない`);
  }
}

// ---------------------------------------------------------------- 命令の payload

const utf8e = new TextEncoder();
const utf8d = new TextDecoder();

export function commandDef(op: number | string): CommandDef {
  const c = COMMANDS.find((x) => x.op === op || x.name === op);
  if (!c) throw new Error(`知らない命令 ${op}`);
  return c;
}

function writeFields(w: Writer, fields: PayloadField[], obj: Record<string, unknown>) {
  for (const f of fields) {
    const v = obj[f.name];
    if (f.type === 'list') {
      const items = (v as Record<string, unknown>[]) ?? [];
      w.u8(items.length);
      for (const it of items) {
        if (f.fields!.length === 1 && (typeof it !== 'object' || it === null || !(f.fields![0].name in it))) {
          writeFields(w, f.fields!, { [f.fields![0].name]: it });
        } else writeFields(w, f.fields!, it);
      }
    } else if (f.type === 'str8') {
      const b = utf8e.encode(String(v ?? ''));
      w.u8(b.length); w.raw(b);
    } else if (f.type === 'bytes8') {
      const b = (v as Uint8Array) ?? new Uint8Array(0);
      if (b.length > 255) throw new RangeError(`${f.name}: 255 バイトまで`);
      w.u8(b.length); w.raw(b);
    } else if (f.type === 'bytes' && f.len !== undefined) {
      const b = (v as Uint8Array) ?? new Uint8Array(0);
      const fixed = new Uint8Array(f.len);
      fixed.set(b.subarray(0, f.len));
      w.raw(fixed);
    } else if (f.type === 'bytes') {
      w.raw((v as Uint8Array) ?? new Uint8Array(0));
    } else writeScalar(w, f.type, v);
  }
}

function readFields(r: Reader, fields: PayloadField[]): Record<string, unknown> {
  const o: Record<string, unknown> = {};
  for (const f of fields) {
    if (f.type === 'list') {
      const n = r.u8();
      const arr: unknown[] = [];
      for (let i = 0; i < n; i++) {
        const it = readFields(r, f.fields!);
        arr.push(f.fields!.length === 1 ? it[f.fields![0].name] : it);
      }
      o[f.name] = arr;
    } else if (f.type === 'str8') {
      const n = r.u8(); r.need(n);
      o[f.name] = utf8d.decode(r.data.slice(r.pos, r.pos + n)); r.pos += n;
    } else if (f.type === 'bytes8') {
      const n = r.u8(); r.need(n);
      o[f.name] = r.data.slice(r.pos, r.pos + n); r.pos += n;
    } else if (f.type === 'bytes' && f.len !== undefined) {
      r.need(f.len);
      o[f.name] = r.data.slice(r.pos, r.pos + f.len); r.pos += f.len;
    } else if (f.type === 'bytes') {
      o[f.name] = r.rest();
    } else o[f.name] = readScalar(r, f.type);
  }
  return o;
}

export function encodePayload(op: number | string, dir: 'req' | 'resp', obj: Record<string, unknown> = {}): Uint8Array {
  const c = commandDef(op);
  const w = new Writer();
  writeFields(w, (dir === 'req' ? c.req : c.resp) ?? [], obj);
  return w.done();
}

export function decodePayload(op: number | string, dir: 'req' | 'resp', data: Uint8Array): Record<string, unknown> {
  const c = commandDef(op);
  return readFields(new Reader(data), (dir === 'req' ? c.req : c.resp) ?? []);
}

export function request(op: number | string, seq: number, obj: Record<string, unknown> = {}): Uint8Array {
  const c = commandDef(op);
  return encodePacket({ kind: Kind.REQUEST, seq, op: c.op, status: 0, payload: encodePayload(c.op, 'req', obj) });
}

// ---------------------------------------------------------------- 表の1件

export function tableDef(t: number | string): TableDef {
  const d = TABLES.find((x) => x.id === t || x.name === t);
  if (!d) throw new Error(`知らない表 ${t}`);
  return d;
}

function fieldDefault(f: TableField): unknown {
  if (f.type === 'binding') return EMPTY_BINDING;
  if (f.type === 'struct') return [];
  return f.default ?? 0;
}

function putAt(buf: Uint8Array, off: number, type: string, v: unknown) {
  const w = new Writer();
  writeScalar(w, type, v);
  buf.set(w.bytes, off);
}

function encodeFieldsAt(buf: Uint8Array, base: number, fields: TableField[], obj: Record<string, unknown>) {
  for (const f of fields) {
    const v = obj[f.name];
    if (f.type === 'struct') {
      const items = (v as Record<string, unknown>[]) ?? [];
      items.forEach((it, i) => encodeFieldsAt(buf, base + f.offset + i * f.stride, f.fields!, it));
    } else if (f.isArray) {
      const arr = (v as unknown[]) ?? [];
      for (let i = 0; i < f.count; i++) putAt(buf, base + f.offset + i * f.stride, f.type, i < arr.length ? arr[i] : fieldDefault(f));
    } else putAt(buf, base + f.offset, f.type, v ?? fieldDefault(f));
  }
}

export function encodeEntry(table: number | string, obj: Record<string, unknown>): Uint8Array {
  const t = tableDef(table);
  const merged: Record<string, unknown> = { ...t.entryDefault, ...obj };
  const buf = new Uint8Array(t.entryMax);
  encodeFieldsAt(buf, 0, t.fields, merged);
  const v = t.fields.find((f) => f.countField);
  if (v) {
    const n = Number(merged[v.countField!] ?? 0);
    return buf.slice(0, v.offset + n * v.stride);
  }
  return buf;
}

function decodeFieldsAt(data: Uint8Array, base: number, fields: TableField[], out: Record<string, unknown>) {
  for (const f of fields) {
    if (f.type === 'struct') {
      const n = Number(out[f.countField!] ?? 0);
      const arr: Record<string, unknown>[] = [];
      for (let i = 0; i < n; i++) {
        const o: Record<string, unknown> = {};
        decodeFieldsAt(data, base + f.offset + i * f.stride, f.fields!, o);
        arr.push(o);
      }
      out[f.name] = arr;
    } else if (f.isArray) {
      const arr: unknown[] = [];
      for (let i = 0; i < f.count; i++) {
        const r = new Reader(data); r.pos = base + f.offset + i * f.stride;
        arr.push(readScalar(r, f.type));
      }
      out[f.name] = arr;
    } else {
      const r = new Reader(data); r.pos = base + f.offset;
      out[f.name] = readScalar(r, f.type);
    }
  }
}

export function decodeEntry(table: number | string, data: Uint8Array): Record<string, unknown> {
  const t = tableDef(table);
  if (data.length < t.entryMin || data.length > t.entryMax) throw new Error('1件の長さが合わない');
  const out: Record<string, unknown> = {};
  decodeFieldsAt(data, 0, t.fields, out);
  return out;
}

/** 定義の空の1件（TABLE_CLEAR の後の中身・TABLE_GET_RANGE で長さ 0 の時の中身） */
export function emptyEntry(table: number | string): Uint8Array {
  return encodeEntry(table, {});
}

/** TABLE_GET_RANGE の1件の data を中身に直す（長さ 0 = 定義の空の1件） */
export function rangeEntryData(table: number | string, data: Uint8Array): Uint8Array {
  return data.length === 0 ? emptyEntry(table) : data;
}
