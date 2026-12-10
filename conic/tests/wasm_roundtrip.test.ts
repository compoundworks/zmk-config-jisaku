// conic-core.wasm を Node で読み込み、作った TypeScript の符号化で HELLO から表の読み書きまで往復する。
//   node --experimental-strip-types tests/wasm_roundtrip.test.ts build/conic-core.wasm
import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
import { ConicSim } from '../gen/ts/sim.ts';
import { FrameReader, request, decodePayload, encodeEntry, decodeEntry, commandDef, emptyEntry, rangeEntryData } from '../gen/ts/codec.ts';
import type { Packet, Binding } from '../gen/ts/codec.ts';
import { SCHEMA_HASH, PARAMS, TABLES, ParamId, TableId, Status, Kind, Op, Telemetry, COMMANDS } from '../gen/ts/conic_schema.ts';

const wasmPath = process.argv[2] ?? 'build/conic-core.wasm';
let checks = 0;
const ok = (cond: unknown, msg: string) => { checks++; assert.ok(cond, msg); };
const eq = (a: unknown, b: unknown, msg: string) => { checks++; assert.deepEqual(a, b, msg); };

class Client {
  sim: ConicSim;
  reader = new FrameReader();
  seq = 0;
  responses = new Map<number, Packet>();
  events: Packet[] = [];
  constructor(sim: ConicSim) {
    this.sim = sim;
    sim.onBytes((b) => {
      for (const p of this.reader.push(b)) {
        if (p.kind === Kind.RESPONSE) this.responses.set(p.seq, p);
        else if (p.kind === Kind.EVENT) this.events.push(p);
      }
    });
  }
  call(op: string, obj: Record<string, unknown> = {}): { status: number; body: Record<string, unknown>; raw: Packet } {
    this.seq = (this.seq % 255) + 1;
    this.sim.send(request(op, this.seq, obj));
    const p = this.responses.get(this.seq);
    assert.ok(p, `${op} に返事が無い`);
    this.responses.delete(this.seq);
    const body = p.status === Status.OK || p.payload.length ? decodePayload(op, 'resp', p.payload) : {};
    return { status: p.status, body, raw: p };
  }
  must(op: string, obj: Record<string, unknown> = {}) {
    const r = this.call(op, obj);
    eq(r.status, Status.OK, `${op} の status`);
    return r.body;
  }
}

async function newClient(): Promise<Client> {
  const sim = await ConicSim.load(readFileSync(wasmPath), { realtime: false });
  await sim.open();
  return new Client(sim);
}

const c = await newClient();

// ---- あいさつ
const hello = c.must('HELLO');
eq(hello.schema_hash, SCHEMA_HASH, 'HELLO の定義のハッシュが TypeScript と同じ');
eq(hello.param_count, PARAMS.length, 'パラメーターの数');
eq(hello.table_count, TABLES.length, '表の数');
eq(hello.key_count, 62, 'キーの数');
{
  // 機器ごとの番号: 生の "CONICSIM" を FNV-1a 64 で混ぜた物（生の番号は出さない・毎回同じ）
  let h = 0xCBF29CE484222325n;
  for (const ch of new TextEncoder().encode('CONICSIM')) h = ((h ^ BigInt(ch)) * 0x100000001B3n) & 0xFFFFFFFFFFFFFFFFn;
  const want = Array.from({ length: 8 }, (_, i) => Number((h >> BigInt(8 * i)) & 0xFFn));
  eq(Array.from(hello.device_uid as Uint8Array), want, '機器ごとの番号（8 バイト・混ぜた物）');
  eq(Array.from(c.must('HELLO').device_uid as Uint8Array), want, '機器ごとの番号は毎回同じ');
}
// HELLO でロックが閉じる（実機と同じ）。この後の書き込みのテストのため、人がキーボードの上で外した事にする
ok(c.sim.locked(), 'HELLO でロックが閉じる');
ok((c.must('STATUS_GET').flags as number) & 32, 'HELLO の後の STATUS は「ロック中」');
c.sim.setLocked(false);
const status = c.must('STATUS_GET');
const firstBehaviors = c.must('KM_BEHAVIORS', { start: 0 }).items as { id: number; name: string }[];
const kpId = firstBehaviors.find((b) => b.name === 'key_press')!.id;
ok(kpId !== 0, 'key_press の id は続き番号の 0 ではない');
eq(status.battery_right, 80, '右の電池');
eq(status.battery_left, 65, '左の電池');
ok((status.flags as number) & 16, '練習の相手の印');

// ---- パラメーターの記述が定義と同じ（C と TypeScript の食い違いが無い）
const descs: Record<string, number>[] = [];
for (let start = 0; start < PARAMS.length;) {
  const r = c.must('PARAM_DESC', { start });
  const items = r.items as Record<string, number>[];
  ok(items.length > 0, 'PARAM_DESC が進む');
  descs.push(...items);
  start += items.length;
}
PARAMS.forEach((p, i) => {
  const d = descs[i];
  eq([d.id, d.min, d.max, d.default], [p.id, p.min, p.max, p.default], `パラメーター ${p.name}`);
});

// ---- 全部を読む
const values = new Map<number, number>();
for (let first = 0; ;) {
  const r = c.must('PARAM_GET_RANGE', { first, last: 0xffff });
  for (const it of r.items as { id: number; value: number }[]) values.set(it.id, it.value);
  if (r.next === 0xffff) break;
  first = r.next as number;
}
eq(values.size, PARAMS.length, 'PARAM_GET_RANGE で全部');
for (const p of PARAMS) eq(values.get(p.id), p.default, `既定の値 ${p.name}`);

// ---- 書く・範囲の外・負の数
let r = c.call('PARAM_SET', { items: [{ id: ParamId.trackball_cpi, value: 1600 }, { id: ParamId.trackball_rotation_deg, value: -45 }] });
eq(r.status, Status.OK, 'PARAM_SET');
eq((r.body.items as { value: number }[]).map((x) => x.value), [1600, -45], 'PARAM_SET の返事の値');
r = c.call('PARAM_SET', { items: [{ id: ParamId.trackball_cpi, value: 1700 }] });
eq(r.status, Status.OUT_OF_RANGE, 'CPI の刻みの外');
const got = c.must('PARAM_GET', { ids: [ParamId.trackball_cpi, ParamId.trackball_rotation_deg, 0x7777] });
eq((got.items as { id: number; status: number; value: number }[]).map((x) => [x.status, x.value]),
  [[0, 1600], [0, -45], [Status.NOT_FOUND, 0]], 'PARAM_GET');

// ---- 表の一覧が定義と同じ
const info = c.must('TABLE_INFO');
eq((info.tables as Record<string, number>[]).map((t) => [t.id, t.count, t.entry_min, t.entry_max]),
  TABLES.map((t) => [t.id, t.count, t.entryMin, t.entryMax]), 'TABLE_INFO');

// ---- 既定の表の中身（今の keymap のコンボとマクロ）
const combo0 = decodeEntry('combo', c.must('TABLE_GET', { table: TableId.combo, index: 0 }).data as Uint8Array);
eq((combo0.keys as number[]).slice(0, 2), [20, 21], 'コンボ0 のキー');
eq((combo0.binding as Binding).param1, 0x70029, 'コンボ0 = ESC');
const macro0 = decodeEntry('macro', c.must('TABLE_GET', { table: TableId.macro, index: 0 }).data as Uint8Array);
eq((macro0.steps as unknown[]).length, 3, 'マクロ0 は3手順');

// ---- 全部の表で、1件を読んで復号して符号化し直すとバイトが同じ
for (const t of TABLES) {
  for (const index of [0, t.count - 1]) {
    const raw = c.must('TABLE_GET', { table: t.id, index }).data as Uint8Array;
    eq(Array.from(encodeEntry(t.id, decodeEntry(t.id, raw))), Array.from(raw), `表 ${t.name} #${index} の往復`);
  }
}

// ---- 書いて読み戻す
const newMacro = { wait_ms: 10, tap_ms: 20, step_count: 2, steps: [
  { kind: 0, binding: { behavior: kpId, param1: 0x7000b, param2: 0 } },
  { kind: 3, binding: { behavior: 0xffff, param1: 100, param2: 0 } }] };
eq(c.call('TABLE_SET', { table: TableId.macro, index: 5, data: encodeEntry('macro', newMacro) }).status, Status.OK, 'マクロを書く');
eq(decodeEntry('macro', c.must('TABLE_GET', { table: TableId.macro, index: 5 }).data as Uint8Array), newMacro, 'マクロを読み戻す');
const badCombo = encodeEntry('combo', { flags: 1, key_count: 2, keys: [3, 99], binding: { behavior: kpId, param1: 4, param2: 0 } });
eq(c.call('TABLE_SET', { table: TableId.combo, index: 3, data: badCombo }).status, Status.OUT_OF_RANGE, '範囲の外のキー');
const dl = encodeEntry('device_layer', { mode: 3, speed: 0 });
eq(c.call('TABLE_SET', { table: TableId.device_layer, index: 2, data: dl }).status, Status.OK, '表7 を書く');

// ---- 割り当て
const behaviors: { id: number; name: string }[] = [];
for (let start = 0; ;) {
  const b = c.must('KM_BEHAVIORS', { start });
  behaviors.push(...(b.items as { id: number; name: string }[]));
  if (behaviors.length >= (b.total as number)) break;
  start = behaviors.length;
}
ok(behaviors.some((b) => b.name === 'key_press') && behaviors.some((b) => b.name === 'conic_macro'), 'behavior の名前');
eq(c.call('KM_SET', { layer: 1, start: 3, bindings: [{ behavior: kpId + 1, param1: 4, param2: 0 }] }).status, Status.OUT_OF_RANGE, '無い behavior の id は拒む');
const km = c.must('KM_GET', { layer: 0, start: 0, count: 24 });
eq((km.bindings as Binding[])[0], { behavior: kpId, param1: 0x70014, param2: 0 }, 'レイヤー0 の 0番 = Q');
eq(c.call('KM_SET', { layer: 1, start: 3, bindings: [{ behavior: kpId, param1: 0x7001e, param2: 0 }] }).status, Status.OK, 'KM_SET');
eq((c.must('KM_GET', { layer: 1, start: 3, count: 1 }).bindings as Binding[])[0].param1, 0x7001e, 'KM_SET を読み戻す');
const li = c.must('KM_LAYER_INFO', { index: 0 });
eq(li.name, '基本（大西配列）', 'レイヤーの名前（UTF-8）');
eq(c.call('KM_LAYER_SET_NAME', { id: 4, name: 'アプリ' }).status, Status.OK, 'レイヤーの名前を書く');
eq(c.must('KM_LAYER_INFO', { index: 4 }).name, 'アプリ', 'レイヤーの名前を読み戻す');
const added = c.must('KM_LAYER_ADD');
eq([added.index, added.id], [8, 8], 'レイヤーを足す（index と id）');

// ---- レイヤーの id と並び順: 並べ替えても表は id に付いたまま、上のレイヤーが勝つ順は変わる
const dl6 = c.must('TABLE_GET', { table: TableId.device_layer, index: 6 }).data;
eq(decodeEntry('device_layer', dl6 as Uint8Array).mode, 2, 'トラックボール × id 6 = スクロール');
c.sim.layer(2, true);
c.sim.layer(6, true);
eq(c.must('STATUS_GET').top_layer, 6, '一番上は id 6');
eq(c.sim.ball(3, 0).mode, 1, 'id 6 が勝ってスクロール');
eq(c.call('KM_LAYER_MOVE', { from: 2, to: 8 }).status, Status.OK, 'id 2 を一番上へ');
eq(c.must('KM_LAYER_INFO', { index: 8 }).id, 2, 'index 8 = id 2');
eq(c.must('STATUS_GET').top_layer, 2, '一番上は id 2');
eq(c.sim.ball(3, 0).mode, 2, 'id 2（表7 = キー入力）が勝つ');
eq(decodeEntry('device_layer', c.must('TABLE_GET', { table: TableId.device_layer, index: 2 }).data as Uint8Array).mode, 3, '表7 は id 2 に付いたまま');
eq(c.call('KM_LAYER_MOVE', { from: 8, to: 2 }).status, Status.OK, '並びを戻す');
c.sim.layer(2, false);
c.sim.layer(6, false);

// ---- マクロから別のマクロを呼ぶ
const callMacro = { wait_ms: 15, tap_ms: 30, step_count: 1, steps: [{ kind: 4, binding: { behavior: 0xffff, param1: 5, param2: 0 } }] };
eq(c.call('TABLE_SET', { table: TableId.macro, index: 6, data: encodeEntry('macro', callMacro) }).status, Status.OK, 'マクロ6 → 5 を呼ぶ');
const loopMacro = { wait_ms: 15, tap_ms: 30, step_count: 1, steps: [{ kind: 4, binding: { behavior: 0xffff, param1: 6, param2: 0 } }] };
eq(c.call('TABLE_SET', { table: TableId.macro, index: 5, data: encodeEntry('macro', loopMacro) }).status, Status.BAD_ARGS, '5 → 6 は輪なので拒む');
c.must('TABLE_CLEAR', { table: TableId.macro, index: 6 });

// ---- 保存と違う物・保存してある値
const unsaved = c.must('UNSAVED_LIST', { start: 0 });
const items = unsaved.items as { kind: number; table: number; id: number }[];
eq(unsaved.total, items.length, '一覧は1回に入る');
ok(items.some((x) => x.kind === 1 && x.id === ParamId.trackball_cpi), '一覧に CPI');
ok(items.some((x) => x.kind === 2 && x.table === TableId.macro && x.id === 5), '一覧にマクロ5');
ok(items.some((x) => x.kind === 3), '一覧に割り当て');
eq((c.must('PARAM_GET_SAVED', { ids: [ParamId.trackball_cpi] }).items as { value: number }[])[0].value, 800, '保存してある CPI は 800');
const savedMacro = c.must('TABLE_GET_SAVED', { table: TableId.macro, index: 5 }).data as Uint8Array;
ok(savedMacro.length >= 5, '保存してあるマクロ5（板の既定）');

// ---- 表をまとめて読む: TABLE_GET と同じ中身になる
for (const t of TABLES) {
  for (let start = 0; start !== 0xffff;) {
    const rg = c.must('TABLE_GET_RANGE', { table: t.id, start, count: 0 });
    const ents = rg.entries as { index: number; data: Uint8Array }[];
    ok(ents.length > 0 || rg.next === 0xffff, `${t.name} は進む`);
    for (const en of ents) {
      const one = c.must('TABLE_GET', { table: t.id, index: en.index }).data as Uint8Array;
      eq(Array.from(rangeEntryData(t.id, en.data)), Array.from(one), `${t.name}[${en.index}] がまとめて読んでも同じ`);
    }
    start = rg.next as number;
  }
}
eq(Array.from(emptyEntry('combo')).length, 28, '空のコンボは 28 バイト');

// ---- 板の既定に戻す
c.must('TABLE_CLEAR', { table: TableId.combo, index: 0 });
eq(Array.from(c.must('TABLE_GET', { table: TableId.combo, index: 0 }).data as Uint8Array), Array.from(emptyEntry('combo')), 'TABLE_CLEAR は定義の空');
c.must('TABLE_RESET', { table: TableId.combo, index: 0 });
eq((decodeEntry('combo', c.must('TABLE_GET', { table: TableId.combo, index: 0 }).data as Uint8Array).flags as number) & 1, 1, 'TABLE_RESET で板の既定のコンボに戻る');

// ---- 同じ seq の送り直しは2回効かない
const countBefore = c.must('KM_LAYER_INFO', { index: 0 }).count as number;
const answers: Packet[] = [];
const off = c.sim.onBytes((b) => { for (const p of new FrameReader().push(b)) if (p.op === Op.KM_LAYER_ADD) answers.push(p); });
c.sim.send(request('KM_LAYER_ADD', 200, {}));
c.sim.send(request('KM_LAYER_ADD', 200, {}));
off();
eq(answers.length, 2, '送り直しにも答える');
eq(Array.from(answers[1].payload), Array.from(answers[0].payload), '同じ返事');
eq(c.must('KM_LAYER_INFO', { index: 0 }).count, countBefore + 1, 'レイヤーは1枚だけ増えた');
eq(c.call('KM_LAYER_REMOVE', { index: countBefore }).status, Status.OK, '足した分を消す');

// ---- 保存 → 書き出し → 新しい相手に入れる
eq(c.must('STATUS_GET').unsaved_count as number > 0, true, '保存していない変更がある');
ok((c.must('SAVE').written as number) >= 5, 'SAVE');
eq(c.must('STATUS_GET').unsaved_count, 0, '保存したら変更なし');
const blob = c.sim.exportStorage();
const c2 = await newClient();
eq(c2.sim.importStorage(blob), true, '保存の中身を入れる');
eq(c2.call('HELLO').status, Status.OK, '新しい相手にもあいさつ（知らせの行き先 = 今の相手が決まる）');
c2.sim.setLocked(false);
eq((c2.must('PARAM_GET', { ids: [ParamId.trackball_cpi] }).items as { value: number }[])[0].value, 1600, '入れた後も CPI 1600');
eq(decodeEntry('macro', c2.must('TABLE_GET', { table: TableId.macro, index: 5 }).data as Uint8Array), newMacro, '入れた後もマクロ');
eq(c2.must('KM_LAYER_INFO', { index: 4 }).name, 'アプリ', '入れた後もレイヤーの名前');
eq(c2.must('KM_LAYER_INFO', { index: 0 }).count, 9, '入れた後もレイヤー9枚');

// ---- 知らせ
c2.must('PARAM_RESET', { ids: [ParamId.trackball_rotation_deg] }); // 保存した -45 度を戻す
c2.must('TELEMETRY_SET', { mask: Telemetry.INPUT | Telemetry.KEY, input_interval_ms: 16 });
c2.events.length = 0;
c2.sim.advance(20);
const out = c2.sim.ball(4, -2);
eq([out.dx, out.dy], [4, -2], 'ボールは等倍');
c2.sim.key(25, true);
const evInput = c2.events.find((e) => e.op === Op.EV_INPUT);
ok(evInput, 'EV_INPUT が来る');
const ev = decodePayload('EV_INPUT', 'resp', evInput!.payload);
eq([ev.raw_x, ev.raw_y, ev.cursor_x, ev.cursor_y], [4, -2, 4, -2], 'EV_INPUT の中身');
const evKey = decodePayload('EV_KEY', 'resp', c2.events.find((e) => e.op === Op.EV_KEY)!.payload);
eq([evKey.position, evKey.pressed, evKey.key_class], [25, 1, 2], 'EV_KEY（Shift は修飾キー）');
ok(c2.sim.layerState() & (1 << 7), 'オートマウスレイヤーに入った');
c2.sim.advance(800);
ok(!(c2.sim.layerState() & (1 << 7)), '700ms で戻った');

// ---- ロック
{
  ok((c.must('HELLO').capabilities as number) & (1 << 11), 'HELLO の機能に LOCKING');
  const name = new TextEncoder().encode('x');
  ok(c.sim.locked(), '練習の相手がロック中（HELLO で閉じた）');
  ok((c.must('STATUS_GET').flags as number) & 32, 'STATUS の LOCKED の印');
  eq(c.call('KM_LAYER_ADD', { name }).status, Status.LOCKED, 'ロック中の KM_LAYER_ADD は LOCKED');
  eq(c.call('TABLE_RESET', { table: 1, index: 0 }).status, Status.LOCKED, 'ロック中の TABLE_RESET は LOCKED');
  eq(c.call('STATUS_GET').status, Status.OK, 'ロック中も読む命令は通る');
  eq(c.call('OUTPUT_SELECT', { output: 1 }).status, Status.LOCKED, 'ロック中の OUTPUT_SELECT は LOCKED');
  const amLayer = c.call('PARAM_SET', { items: [{ id: ParamId.trackball_am_layer, value: 5 }] });
  eq(amLayer.status, Status.LOCKED, 'ロック中にオートマウスレイヤーの番号は変えられない');
  eq(c.call('PARAM_SET', { items: [{ id: ParamId.trackball_am_enabled, value: 0 }] }).status, Status.OK, 'オートマウスの入切は変えられる');
  ok(PARAMS.filter((p) => p.lock).map((p) => p.name).join() === 'system_security_lock,trackball_mode,trackball_am_layer,trackpad_mode,trackpad_am_layer,stick_mode', 'ロックの下のパラメーターの一覧（定義）');
  c.sim.setLocked(false);
  eq(c.call('TABLE_RESET', { table: 1, index: 0 }).status, Status.OK, '外すと通る');
}

// ---- 知らない命令・壊れた枠
eq(c.call('HELLO').status, Status.OK, '前置き');
c.sim.send(Uint8Array.from([1, 2, 3, 0, 0, 9, 9, 0]));
eq(c.reader.dropped, 0, '相手は壊れた枠に答えない');
eq(c.call('BT_INFO').status, Status.OK, '壊れた枠の後も答える');
ok(COMMANDS.every((cmd) => commandDef(cmd.op).name === cmd.name), '命令の表');

await c.sim.close();
console.log(`wasm 往復のテスト: 確かめ ${checks} 回・全部 OK`);
