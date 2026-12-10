// 練習の相手（conic-core.wasm）を読み込み、通信路と同じ形（open / close / send / onBytes）で話す。
// 手で書いた物（定義から作った物ではない）。node --experimental-strip-types でも、ブラウザでも動く。

export interface Transport {
  open(): Promise<void>;
  close(): Promise<void>;
  send(bytes: Uint8Array): void;
  onBytes(cb: (bytes: Uint8Array) => void): () => void;
}

interface SimExports {
  memory: WebAssembly.Memory;
  conic_sim_buffer(): number;
  conic_sim_buffer_size(): number;
  conic_sim_init(): void;
  conic_sim_rx(len: number): void;
  conic_sim_tx_take(): number;
  conic_sim_advance(ms: number): void;
  conic_sim_now(): number;
  conic_sim_ball(dx: number, dy: number): void;
  conic_sim_pad(dx: number, dy: number): void;
  conic_sim_key(pos: number, pressed: number): void;
  conic_sim_stick(x: number, y: number): void;
  conic_sim_encoder(enc: number, steps: number): number;
  conic_sim_layer(layer: number, on: number): void;
  conic_sim_layer_state(): number;
  conic_sim_set_locked(locked: number): void;
  conic_sim_locked(): number;
  conic_sim_last_out(dev: number): number;
  conic_sim_storage_export(): number;
  conic_sim_storage_import(len: number): number;
}

export interface PointingOut { mode: number; dx: number; dy: number; wheel: number; hwheel: number }

export interface ConicSimOptions {
  /** true なら open の間、実時間で時刻を進める（10ms ごと）。テストでは false にして advance() で進める */
  realtime?: boolean;
}

export class ConicSim implements Transport {
  private x: SimExports;
  private listeners = new Set<(b: Uint8Array) => void>();
  private timer: ReturnType<typeof setInterval> | null = null;
  private last = 0;
  private realtime: boolean;

  static async load(source: BufferSource | WebAssembly.Module | Response, opts: ConicSimOptions = {}): Promise<ConicSim> {
    let instance: WebAssembly.Instance;
    if (source instanceof WebAssembly.Module) {
      instance = await WebAssembly.instantiate(source, {});
    } else if (typeof Response !== 'undefined' && source instanceof Response) {
      // サーバーが Content-Type: application/wasm で返さないと instantiateStreaming は失敗するので、バイトで読み直す
      const copy = source.clone();
      try {
        instance = (await WebAssembly.instantiateStreaming(source, {})).instance;
      } catch {
        instance = (await WebAssembly.instantiate(await copy.arrayBuffer(), {})).instance;
      }
    } else {
      instance = (await WebAssembly.instantiate(source as BufferSource, {})).instance;
    }
    return new ConicSim(instance, opts);
  }

  constructor(instance: WebAssembly.Instance, opts: ConicSimOptions = {}) {
    this.x = instance.exports as unknown as SimExports;
    this.realtime = opts.realtime ?? true;
    this.x.conic_sim_init();
  }

  private buf(len: number): Uint8Array {
    return new Uint8Array(this.x.memory.buffer, this.x.conic_sim_buffer(), len);
  }

  /** 相手が送り出したバイトを取り出して、聞いている人に渡す */
  pump(): void {
    for (;;) {
      const n = this.x.conic_sim_tx_take();
      if (n === 0) return;
      const bytes = this.buf(n).slice();
      for (const cb of this.listeners) cb(bytes);
    }
  }

  async open(): Promise<void> {
    if (this.realtime && !this.timer) {
      this.last = Date.now();
      this.timer = setInterval(() => {
        const now = Date.now();
        this.advance(now - this.last);
        this.last = now;
      }, 10);
    }
  }

  async close(): Promise<void> {
    if (this.timer) clearInterval(this.timer);
    this.timer = null;
  }

  send(bytes: Uint8Array): void {
    const cap = this.x.conic_sim_buffer_size();
    for (let off = 0; off < bytes.length; off += cap) {
      const part = bytes.subarray(off, Math.min(bytes.length, off + cap));
      this.buf(part.length).set(part);
      this.x.conic_sim_rx(part.length);
      this.pump();
    }
  }

  onBytes(cb: (bytes: Uint8Array) => void): () => void {
    this.listeners.add(cb);
    return () => this.listeners.delete(cb);
  }

  // ---------------------------------------------------------------- 偽の入力

  advance(ms: number): void { if (ms > 0) { this.x.conic_sim_advance(ms >>> 0); this.pump(); } }
  now(): number { return this.x.conic_sim_now(); }
  ball(dx: number, dy: number): PointingOut { this.x.conic_sim_ball(dx, dy); this.pump(); return this.lastOut(0); }
  pad(dx: number, dy: number): PointingOut { this.x.conic_sim_pad(dx, dy); this.pump(); return this.lastOut(1); }
  stick(x: number, y: number): PointingOut { this.x.conic_sim_stick(x, y); this.pump(); return this.lastOut(2); }
  key(position: number, pressed: boolean): void { this.x.conic_sim_key(position, pressed ? 1 : 0); this.pump(); }
  encoder(index: number, steps: number): { direction: number; count: number } {
    const r = this.x.conic_sim_encoder(index, steps);
    this.pump();
    return { direction: (r >> 8) - 1, count: r & 0xff };
  }
  layer(layer: number, on: boolean): void { this.x.conic_sim_layer(layer, on ? 1 : 0); this.pump(); }
  layerState(): number { return this.x.conic_sim_layer_state() >>> 0; }
  /** ロックを閉じる・外す（テストと画面の撮影のため。実機ではキーボードの上の決まったキー）。HELLO を送ると実機と同じく閉じるので、書き込みを試す時は HELLO の後に setLocked(false) */
  setLocked(locked: boolean): void { this.x.conic_sim_set_locked(locked ? 1 : 0); this.pump(); }
  locked(): boolean { return this.x.conic_sim_locked() !== 0; }

  lastOut(dev: number): PointingOut {
    const n = this.x.conic_sim_last_out(dev);
    const dv = new DataView(this.x.memory.buffer, this.x.conic_sim_buffer(), n);
    return { mode: dv.getUint8(0), dx: dv.getInt16(1, true), dy: dv.getInt16(3, true), wheel: dv.getInt16(5, true), hwheel: dv.getInt16(7, true) };
  }

  // ---------------------------------------------------------------- 保存（ページを開き直しても残すため）

  exportStorage(): Uint8Array {
    const n = this.x.conic_sim_storage_export();
    return this.buf(n).slice();
  }

  importStorage(bytes: Uint8Array): boolean {
    if (bytes.length > this.x.conic_sim_buffer_size()) return false;
    this.buf(bytes.length).set(bytes);
    const ok = this.x.conic_sim_storage_import(bytes.length) === 1;
    this.pump();
    return ok;
  }
}
