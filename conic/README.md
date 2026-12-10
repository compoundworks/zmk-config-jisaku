# conic — 設定をその場で変える仕組みの芯

キーボード（右手・nRF52840・ZMK v0.3）の中で、Mac のアプリから届く頼み（Conic Link）に答え、割り当て・表・ポインティングの値をその場で効かせる部分。
ZMK にも Zephyr にも頼らない C11 で書いてあり、同じソースが (1) ファームウェアに組み込まれ、(2) Mac の上で単体テストされ、(3) WebAssembly になってアプリの「練習の相手」になる。
全体の設計 = `~/ClaudeCodeH/docs/kanagata/_incubator/jisaku-keymap-editor/architecture.md`（4 と 8）。

## 置き場

| 場所 | 中身 |
|---|---|
| `schema/conic_link.json` | 定義の正（命令・status・パラメーター・表・知らせ・機能の印） |
| `tools/gen.py` | 定義から C のヘッダー・TypeScript・この README の下半分を作る（Python 3 の標準ライブラリだけ） |
| `tools/keymap_to_c.py` | `config/jisaku.keymap` を読み、練習の相手の初期の割り当てを C の表にする |
| `tools/templates/codec.ts` | TypeScript の符号化と復号の元（gen.py が `gen/ts/codec.ts` へ写す） |
| `core/include/conic/conic.h` `frame.h` | 芯の公開ヘッダー（HAL もここ） |
| `core/src/*.c` | 芯の実装（枠・命令・置き場・ポインティング・知らせ・固定小数点） |
| `core/gen/conic_schema.h` | 作った物（コミットする） |
| `gen/ts/conic_schema.ts` `codec.ts` | 作った TypeScript（型・番号・範囲・命令の payload と表の1件の符号化と復号） |
| `gen/ts/sim.ts` | 練習の相手を読み込む小さな TypeScript（手で書いた物・`open/close/send/onBytes`）。wasm のバイトは外から渡す: `ConicSim.load(bytes \| WebAssembly.Module \| Response)`。ブラウザでは `ConicSim.load(await fetch(wasmUrl))`（サーバーが application/wasm で返さない時は中でバイトにして読み直す）か、`await (await fetch(wasmUrl)).arrayBuffer()` を渡す。中でファイルや URL を読まない |
| `sim/` | 練習の相手（芯＋偽物のキーボード）。`sim/gen/keymap_default.c` は作った物 |
| `tests/` | Mac の上の単体テスト（C）と、wasm を Node で読む往復のテスト |

## 使い方

```
make gen     定義から作り直す（keymap の表も）
make check   作った物が定義・keymap と合っているかだけ確かめる
make test    C の単体テスト ＋ wasm の往復のテスト（Node 22）
make sim     build/conic-sim を作り、見本の台本 sim/scripts/demo.txt を流す
make wasm    build/conic-core.wasm
make typecheck TSC=<アプリ>/node_modules/.bin/tsc TS_TYPES=<アプリ>/node_modules/@types
             gen/ts と往復のテストを、アプリと同じ strict の設定で型の検査をする
```

- C のコンパイラ = `cc`（警告は `-Wall -Wextra -Wpedantic -Werror`）。wasm = `/opt/homebrew/opt/llvm/bin/clang --target=wasm32`（`wasm-ld` は `brew install lld`）。
- `keymap_to_c.py` は ZMK のヘッダーを使う（`ZMK_APP`、無ければ `~/conic-fw/zmk/app`。Zephyr は `ZEPHYR_BASE`、無ければその隣の `zephyr`）。作った `sim/gen/keymap_default.c` はコミットする前提なので、普段の `make test` には ZMK は要らない。
- 定義を変えたら `make gen`。番号は一度決めたら変えない・使い回さない。消す時は残して使わない。

## 練習の相手

- `build/conic-sim` … 標準入力から枠を読み、標準出力へ枠を書く（時刻は実時間）。`--script FILE` で、時刻つきの偽の入力（`ball dx dy`・`pad dx dy`・`stick x y`・`enc 0|1 steps`・`key pos down|up`・`layer n on|off`・`param 0xID value`・`tick`）を流し、出た物を文字で書く。
- `build/conic-core.wasm` … libc 無し。外へ出す関数は下の通り。受け渡しは `conic_sim_buffer()` が返す番地の置き場（256 KiB）を通す。

| 関数 | 中身 |
|---|---|
| `conic_sim_init()` | 初め（保存は空・既定の値） |
| `conic_sim_buffer()` `conic_sim_buffer_size()` | 受け渡しの置き場 |
| `conic_sim_rx(len)` | 置き場の先頭 len バイトを相手に入れる |
| `conic_sim_tx_take()` | 相手が送り出したバイトを置き場へ写し、長さを返す |
| `conic_sim_advance(ms)` `conic_sim_now()` | 時刻を進める（10ms ごとに tick）・今の時刻 |
| `conic_sim_ball(dx,dy)` `conic_sim_pad(dx,dy)` `conic_sim_stick(x,y)` | 偽の入力（スティックは真ん中からのずれ mV） |
| `conic_sim_key(pos,pressed)` `conic_sim_encoder(i,steps)` `conic_sim_layer(n,on)` | キー・エンコーダー（返す値 = (向き+1)<<8 \| 回数）・レイヤー |
| `conic_sim_layer_state()` `conic_sim_last_out(dev)` | 今のレイヤー・最後のポインティングの結果 |
| `conic_sim_storage_export()` `conic_sim_storage_import(len)` | 保存の中身の書き出しと読み込み（ページを開き直しても残すため。形 = `"CNS1"` + 件数 u16 + {key u32, len u16, data}） |

偽物のキーボード: 62キー・レイヤー8枚＋空き4枚（`jisaku.keymap` と同じ割り当て・名前）・コンボ3つ・マクロ3つ・behavior 31個・右手 USB・左手つながっている・電池 右 80%／左 65%・Bluetooth の0番を覚えている。再起動の命令は 100ms 後に「保存から立ち上げ直す」まねをする。

**練習の相手がキーの動きをどこまで真似るか**: キーを押すと、並び順で一番上の効いているレイヤーから割り当てを読み（`&trans` は下へたどる）、その behavior を「文字など・クリック・修飾キー・レイヤーのキー」に分けて芯に渡す。これで動くのは、オートマウスレイヤー（入る・クリックの間は戻らない・文字のキーで戻る）、EV_KEY の知らせ、`&conic_aim`・`&conic_boost`（押している間カーソルを遅く・速くする）だけ。レイヤーの切り替えは、割り当て（`&lt`・`&mo`・`&tog`・`&to`・`&sl`）を押しても起きない。変わるのは `conic_sim_layer(id, on)`（台本の `layer n on|off`）とオートマウスレイヤーだけ。キーの出力（`&kp` の文字・`&mkp` のクリック・修飾キー）は作らず、記録もしない。コンボ・マクロ（呼ぶ手順も）・長押し・2回押し・Shift で別の文字・`&key_repeat`・`&caps_word`・Bluetooth や出し先の behavior も動かさない（表の中身を検査して持つだけ）。ポインティング（ボール・パッド・スティック）とエンコーダーは芯の計算そのままで、カーソル・スクロール・向きのキー・回した数が出る。ただし表9のエンコーダーの割り当ては `conic_encoder_binding` で引けるだけで、引いた behavior は実行しない。アプリの「試す」画面で練習の相手が答えられるのは、ポインティングの計算と、どのキーにどの割り当てが当たるか（`conic_sim_resolve`）まで。

## ZMK につなぐ人へ

芯を呼ぶ所:

| 何が起きたら | 呼ぶ物 |
|---|---|
| 起動 | `conic_init(&core, &hal, &board_defaults)`（`hal.storage_read` があれば中で保存を読む。Zephyr の settings のように読めた物が届く形なら `conic_storage_put()` を1件ずつ） |
| USB CDC-ACM／GATT からバイトが来た | `conic_rx_from(link)`（`CONIC_LINK_USB`／`CONIC_LINK_BLE`。前からの `conic_rx()` は USB の分） |
| トラックボール・トラックパッドの動き | `conic_pointing_input()` → 出た `dx dy wheel hwheel` と向きのキーを送る |
| トラックパッドのドライバーのスクロール | `conic_pointing_scroll_input()` |
| スティック（左手から届く） | `conic_stick_input()` |
| ローラー・横回しホイール | `conic_encoder_input()` → `conic_encoder_binding()` で割り当てを引いて n 回押す |
| キーの押し離し | `conic_on_key(pos, pressed, key_class)`（key_class = 文字など／クリック／修飾キー／レイヤー） |
| レイヤーが変わった | `conic_on_layer_state()` |
| 10ms ごと（`conic_next_tick_ms()` が 0 なら止めてよい） | `conic_tick()` → 慣性スクロールの出力を送る |
| AIM・速くするキー | `conic_pointing_set_modifiers()` |
| ロックが閉じた・外れた（`&studio_unlock`・自動で閉じた・HAL の `lock_close` で閉じた） | `conic_on_lock_changed()` |
| 通信路が閉じた（USB の DTR が落ちた・Bluetooth が切れた・GATT の通知の購読が止まった） | `conic_link_closed_on(link)`（その通信路の読みかけの枠・送り直しの覚えを消す。今の相手なら知らせも止める。前からの `conic_link_closed()` は USB の分） |
| 割り当てに `&studio_unlock` が無いのでロックを使わない／また有る | `conic_set_lock_unavailable(true／false)` |
| 左手がつながった・つながり直した | `conic_stick_recenter_arm(now)`（スティックの真ん中の取り直しを始める） |
| レイヤーの変わり目などで押しているキーを離した | `conic_stick_keys_forget()`（スティックのキー入力の向きを忘れ、次に倒した時に押し直す） |

HAL（`conic_hal`・NULL の関数は「この版には無い機能」と答える）:
`tx`・`now_ms`（必須）／`storage_read`・`storage_write`・`storage_delete`／`behavior_count`・`behavior_info`・`km_get`・`km_set`・`layer_count`・`layer_info`・`layer_set_name`・`layer_move`・`layer_add`・`layer_remove`・`km_save`・`km_discard`・`km_has_unsaved`・`km_factory_reset`／`layer_state`・`layer_activate`・`layer_deactivate`／`device_status`・`reboot`・`bt_select`・`bt_clear`・`bt_info`・`output_select`／`param_changed`・`table_changed`／（後から最後に足した物）`device_uid`・`is_unlocked`・`lock_touch`・`binding_validate`・`lock_close`。ほかに `caps`（機能の印）。HAL の構造体には、足す時は並びの最後に足す（名前付きの初期化で書いている側を壊さないため）。

決まり:
- 保存の鍵: パラメーター = `0x01000000 | 番号`（4 バイト）、表 = `0x02000000 | 表 << 16 | 位置`、保存の形の版 = `0x04000000`（u16 = `CONIC_STORAGE_VERSION`。Zephyr の settings では `conic/ver` にして、ほかの物と同じく `conic_storage_put()` に渡す。glue の `key_name`・`load_all_cb` はまだこの鍵を知らない）。SAVE は変わったパラメーターと変わった1件だけを書く。割り当ては `km_save` に任せる。
- `reboot` は返事を送り終えてから行うよう、少し遅らせて予約する（芯は `reboot` を呼んだ後に返事を送る）。
- 左手のスティックのドライバーは、芯が遊び・範囲・反転・割り算を受け持つので「真ん中からのずれ（mV）をそのまま」送る設定にする（`mv-deadzone = <0>`・`scale-multiplier = <1>`・`scale-divisor = <1>`・`invert` 無し・`mv-min-max` は大きく）。反転は芯のパラメーター（既定で入）。
- 1つの `conic_core` は1つのスレッドから呼ぶ。RAM は約 15 KB（Cortex-M4 で `sizeof(conic_core)` = 15048。うち通信路ごとの読み手 = 544 バイト × 2）、コードと定数は約 26 KB（`-Os`）。

## 自分で決めた事（設計書に書いていない細部）

- **命令の番号**: まとまりごとに 16 ずつ空ける（あいさつ 0x01〜・パラメーター 0x10〜・保存 0x20〜・割り当て 0x30〜・表 0x40〜・知らせ 0x50〜〔知らせ自体は 0x58〜〕・本体 0x60〜）。
- **1回に運ぶ数**: PARAM_GET／SET は最大 32 件、KM_GET／SET は最大 24 個、PARAM_DESC と KM_BEHAVIORS は「start 番目から入るだけ」で、続きは start を進めて頼む。KM_LAYER_INFO は 1 枚ずつ（日本語の名前が長いと 256 バイトに入らないため）。
- **失敗した時の返事**: payload を付けない。ただし PARAM_SET・PARAM_RESET・SAVE は項目ごとの結果を付け、全体の status は最初の失敗。
- **空の割り当て** = behavior 0xFFFF。**マクロ**は1件に最大 20 手順（1件 = 5 + 11×手順 ≦ 225 バイト・長さが変わる）。待つ手順は種類 3 で param1 が ms。
- **マクロから別のマクロを呼ぶ**: 手順の種類 4（CALL）で、param1 = 呼ぶマクロの番号（behavior は使わない・0xFFFF を入れる）。呼ぶ段は 2 段まで（A → B → C はよい。C がさらに呼ぶと拒む）。自分を呼ぶ・輪になる・3 段以上になる書き込みは、書き込んだ後の形で全部のマクロから調べて BAD_ARGS で拒む（後から途中のマクロを書き換えて段が増える場合も拒む）。番号が 32 以上は OUT_OF_RANGE。呼んだマクロは、その中の待つ間・押す間の設定で動く（動かすのは ZMK につなぐ側）。
- **レイヤーは全部 id で持つ**（ZMK v0.3 と同じ。id は並べ替えても変わらない番号）: KM_GET・KM_SET の layer・表7〜9の位置・コンボの効くレイヤーの印・オートマウスレイヤーの番号・STATUS の top_layer と layer_state・`conic_stick_key_binding`・`conic_encoder_binding`・HAL の `km_get`・`km_set`・`layer_state`・`layer_activate`・`layer_deactivate`。並び順（index）を使うのは KM_LAYER_INFO・SET_NAME・MOVE・ADD・REMOVE と HAL の `layer_info`・`layer_set_name`・`layer_move`・`layer_add`・`layer_remove` だけ。
- **上のレイヤーが勝つ順**は並び順で決める。芯は並び順の写し（index → id）を持ち、`conic_on_layer_order_changed()` で HAL の `layer_count`・`layer_info` から作り直す（起動・KM_LAYER_MOVE／ADD／REMOVE・DISCARD・FACTORY_RESET の後は芯が自分で呼ぶ。ZMK Studio などで並びが変わった時は ZMK につなぐ人が呼ぶ）。HAL が無い時は id の順。既定のレイヤー（id 0）はいつも効いていて、それより下に並べたレイヤーは見ない（ZMK の `zmk_keymap_highest_layer_active` と同じ）。
- **KM_LAYER_REMOVE**: id 0（既定のレイヤー）は消せない（BUSY）。消したレイヤーの id に付いた表7（3台分）・表8・表9（2つ分）は空にし、コンボの効くレイヤーの印からその id を外す（外して印が 0 になったコンボは、0 が「全部」になってしまうので「入」を外す）。ZMK は消した id を次の KM_LAYER_ADD で使い回すため、残すと新しいレイヤーに前の設定が付くから。オートマウスレイヤーがそのレイヤーを指していれば、出てから「入／切」を切にする（番号は残る）。どれも保存していない変更になり、DISCARD で全部戻る。無いレイヤーを指すオートマウスレイヤーは入らない。
- **KM_LAYER_ADD** は一番上に足し、index と id を返す（練習の相手は、使っていない一番小さい id を使う）。
- **TABLE_CLEAR** は定義の「空の1件」にする（板の既定には戻さない）。板の既定（今のコンボ・マクロ・エンコーダー・表7の既定）へ1件ずつ戻すのは **TABLE_RESET**（0xFFFF = その表を全部。PARAM_RESET と対）。
- **表の「変わった」の印**: 書いた時に付く。ただし印が無い（= 保存と同じ）1件に、今と同じ中身を書いた時は付けない。印がある1件に、保存と同じ中身を書き戻した時は、保存を読みに行かないので印は残る（UNSAVED_LIST に出る）。
- **保存してある値を読む**: PARAM_GET の形は変えず、別の命令 **PARAM_GET_SAVED**・**TABLE_GET_SAVED**（同じ形）にした（今ある命令の payload を変えないため）。パラメーターは芯の写し（`param_saved`）から返す。表は RAM に保存の写しを持たない: 印が無ければ今の中身、印があれば HAL の `storage_read` で読み、無い・壊れていれば板の既定を返す。RAM は増えない（読み込みに使う一時の置き場 256 バイトを使い回す）。
- **UNSAVED_LIST**: 1件 = 種類 u8（1 パラメーター／2 表の1件／3 割り当て）・表の番号 u8・番号 u16。1回に 62 件まで、続きは next から。並びはパラメーター（定義の順）→ 表（表の番号順・位置順）→ 割り当て。割り当ては ZMK が有無しか返さないので、HAL の `km_has_unsaved` が真の時に1件だけ。
- **TABLE_GET_RANGE**: 1件 = 位置 u16・長さ u8・中身。定義の空の1件と同じ中身は長さ 0（アプリは `emptyEntry(table)` で中身に直す。`rangeEntryData()`）。count 0 = 入るだけ。next = 続きの start（0xFFFF = 表の終わりまで読んだ）。コンボ 32 件は既定で 1 回（184 バイト）、マクロの長い1件（225 バイト）は1回に1件。
- **送り直し（同じ seq）**: 直前の頼みと seq・op・中身（CRC-16）が同じなら、実行せず前の status と payload を送り直す。返事の写しは新しく持たず、芯の返事の置き場（`resp` 256 バイト・前からある）に残っている物をそのまま使う。増えた RAM は 8 バイト（seq・op・status・中身の CRC・返事の長さ・印）。全部の命令が対象（ADD・MOVE・REMOVE・REBOOT・FACTORY_RESET・TABLE_CLEAR などを含む）。seq 0 は見ない。HELLO はいつも実行し、覚えを消す（つなぎ直した後は最初に HELLO を送る決まりにする）。ZMK につなぐ人は、USB・Bluetooth をつなぎ直した時に `conic_forget_last_request()` も呼ぶ。覚えるのは直前の1件だけ（間に別の頼みが入った古い送り直しは、もう一度実行される）。
- **HELLO の device_uid**: 最後に 8 バイト足した（HELLO の返事は 30 バイト）。HAL の `device_uid` の8バイト（nRF52840 なら FICR の番号）をそのまま出さず、FNV-1a 64（初めの値 0xCBF29CE484222325・掛ける数 0x100000001B3・下の桁から並べる）で混ぜて返す。キーボードごとに違い、毎回同じ。HAL の `device_uid` が NULL・失敗なら全部 0。練習の相手の元は "CONICSIM"。秘密ではなく、アプリがキーボードを見分けるための値（混ぜるのは、チップの番号をそのまま外に出さないため）。
- **KM_LAYER_SET_NAME** はレイヤーの id で指す（無い id は NOT_FOUND）。芯の中で id → index に直して HAL の `layer_set_name(index)` を呼ぶ。
- **定義のハッシュ** = 定義の JSON を「鍵の順に並べ・空白なし・UTF-8」にした物の FNV-1a 32。
- **パラメーターの印**: bit0 = 左手にも届ける、bit1 = 再起動が要る（今は無し）、bit2 = 予約（定義の `"reserved": true`・生成物の `conic_param_is_reserved()`・TypeScript の `ParamDef.reserved`。受けて覚えるが、ファームウェアは使っていない）。今の予約は `system_idle_timeout_s`（0x0101）だけ: ZMK v0.3 の「何もしないと idle に入るまで」は組み立ての時に決まる `CONFIG_ZMK_IDLE_TIMEOUT`（`app/src/activity.c` の `MAX_IDLE_MS`）で、その場で変える公開の口が無いため。
- **既定の値**（今のファームウェアと同じ動き）: トラックボール 等倍・CPI 800・オートマウスレイヤー 入（レイヤー7・700ms）・スクロールは 8 カウントで1目盛り（レイヤー6だけ、表7で）。スティック 普段スクロール・レイヤー6でカーソル・反転 入・範囲 1600mV・内側の遊び 75‰（= 120/1600）。スリープ 30 分・省電力 30 秒・2回押し 200ms・コンボ 50ms・ワンショット 1000ms・長押し `&mt` = balanced 200/150・`&lt` = tap-preferred 200/150。
- **ポインティングの順**: 入／切 → 入れ替え → 反転 → 回転 → 左右上下の倍率 → なめらかさ → 加速 → 使い道（表7で一番上の効いているレイヤーの上書き）→ カーソルの速さ／スクロール／キー入力。中は Q8（1/256 カウント）で持ち、出す時に余りを持ち越す。トラックボールの既定は ZMK の scaler（track-remainders）とビット単位で同じ結果。
- **なめらかさ** 1〜3 = 溜めた分の 1/2・1/3・1/4 ずつ出す（合計は変わらない。残りは止めて 20ms 後の tick で出す）。
- **加速の曲線**の8点の速さ = 0・250・500・1000・2000・4000・8000・16000 カウント/秒。間は直線でつなぐ。
- **縦か横だけにする**はスクロールの時だけ効く。AIM と速くするキーはカーソル・スクロール・キー入力の全部に掛かる。
- **トラックボールのキー入力**: 「スクロールの量」のカウントごとに上下左右のキーを1回押して離す（1回の動きで最大4回）。
- **慣性スクロール**: 止めてから 50〜150ms の間に、毎秒 15 目盛り以上で動いていたら始まる。10ms ごとに 0.85／0.92／0.96 倍（滑る長さ 0／1／2）。毎秒 4 目盛りを切るか、キーを押すか、また動かすと止まる。
- **スティック**: 入力は左手のドライバーの「真ん中からのずれ mV」（EV_STICK の raw も同じ）。ドライバーが引いている真ん中の値（devicetree の定数）は知らせない。合わせ直しはずれの上で計算し、真ん中の補正は `stick_center_x_mv`・`stick_center_y_mv`（ずれから引く）で持つ。軸ごとに `(|ずれ| − 範囲×内側の遊び) ÷ (範囲 − 範囲×外側の遊び)` で 0〜1000 にし（今のドライバーと同じ計算）、曲線（指数）を掛ける。範囲の左右上下は「カーソルがそちらへ動く側」。いっぱいに倒すと 50ms ごとに 1600/300 カウント（今と同じ速さ）。時間で割るので読み取りの間が変わっても速さは同じ。
- **スティックのキー入力**: 倒し具合（縦横の大きい方）がしきい値を越えたら押し、しきい値 −100‰ を下回ったら離す。向きは境目から 8 度越えるまで変えない。
- **エンコーダー**: ばたつき止め = 前の1カチから ms 以内の逆向きを捨てる。速く回す = 80ms 以内に続いたカチを数え、1 + 続いた数/2 倍（上限は「増える上限」）。逆向きにしたら溜まりを捨てる。
- **オートマウスレイヤー**（トラックボールとトラックパッドで別々）: しきい値 = 200ms 以内の動きの合計（|dx|+|dy|）がこれを越えたら入る（0 = 少しでも動けば）。「打った直後は入らない」と「文字のキーですぐ戻る」は文字などのキーだけを数える（修飾キー・レイヤーのキー・クリックは数えない）。クリックのキーを押している間は戻らず、押した時と離した時から数え直す。使い道がスクロールの時は入らない（今の ZMK の設定でもレイヤー6の上書きでは temp_layer を通らない）。
- **知らせ**: EV_INPUT は間（既定と最短 16ms）の分を足し合わせて送る（スティックは最後の値）。EV_STATUS は中身が変わった時だけ（起動からの時間は比べない）、命令の後と tick で見る。EV_KEY・EV_ENCODER はすぐ送る。EV_LOG は 251 文字まで。EV_LOG の時刻は HAL の `now_ms`（無ければ芯が最後に受け取った時刻）。
- **HELLO の機能の印**: TABLES と TELEMETRY はいつも立つ。KEYMAP・LAYER_EDIT・BLUETOOTH は HAL に関数があれば立つ。残りは `hal.caps`。
- **練習の相手の behavior**（名前は実機と同じ devicetree のノード名・この順が index）: key_press key_toggle transparent none mod_tap layer_tap grave_escape sticky_key sticky_layer momentary_layer toggle_layer to_layer sysreset bootload bluetooth output caps_word key_repeat mouse_key_press mouse_move mouse_scroll studio_unlock conic_aim conic_boost conic_enc conic_sl、続けて打鍵の conic の behavior conic_macro conic_tap_dance conic_mod_morph conic_mod_tap conic_layer_tap conic_aim_tap conic_boost_tap conic_sticky_key conic_sticky_layer（`conic/zmk/dts/conic_typing.dtsi` と同じ名前）。id は実機の local id と同じく続き番号にせず、0x20 から 5 ずつ飛ばした（key_press = 0x20 … conic_layer_tap = 0xB6・conic_sticky_layer = 0xCA）。一覧と `CONIC_SIM_BEH_*` は `tools/keymap_to_c.py` が `sim/gen/sim_behaviors.h` に作る。keymap の `&m_paren` などは `conic_macro`（param1 = マクロの位置）にした。
- **behavior の id の確かめ方**: 「その id があるか」で確かめる（KM_SET と表の中の binding。無ければ OUT_OF_RANGE）。芯は `conic_init` の時に HAL の `behavior_info(index)` を `behavior_count` まで回して id を写して持つ（最大 64 個。`conic_core` が 128 バイト増える。失敗する index は飛ばす）。64 個を越えたら写さず、確かめる度に HAL を回す。HAL は変えていない。`behavior_count` は「index の数」として使う（KM_BEHAVIORS の total と、回す上限）。

## 通信路

キーボードは2本の通信路で同じバイトの流れ（COBS + 0x00 の枠）を受ける: `CONIC_LINK_USB`（0・USB のシリアル）と `CONIC_LINK_BLE`（1・Bluetooth の GATT のサービス）。`CONIC_LINK_COUNT` = 2（定義の constants）。

- **読み手**（枠を組み立てる所）と**送り直しの覚え**は通信路ごとに持つ。片方の読みかけの枠が、もう片方の枠と混ざらない。同じ seq でも、別の通信路の頼みは送り直しと見なさない。
- **返事は、頼みが来た通信路へ返す。**
- **知らせ（EV_・テレメトリー）は「今の相手」だけへ送る。** 今の相手 = 最後に HELLO を送った通信路。起動の直後は「なし」（HELLO が来るまで知らせは出さない）。別の通信路から HELLO が来たら、今の相手はそちらへ移り、テレメトリーの印は 0 に戻る。今の相手の通信路が閉じたら「なし」になり、印も 0 に戻る。今の相手でない通信路が閉じても、知らせは止まらない。
- **ロックは通信路によらず1つ。** どの通信路の HELLO でも閉じる。
- **Bluetooth からの書き換えは、ロックが働いている時だけ受ける**（下の「ロック」の節の「ロックが働いていない時の Bluetooth」）。USB の動きは変わらない。
- **返事の置き場は1つ**（256 バイト・RAM を増やさないため）。送り直しの頼みが来た時、その間に別の通信路の頼みで置き場が上書きされていたら、中身のある返事は送り直せない: 実行し直さず BUSY を返す（アプリは新しい seq で頼み直す）。中身の無い返事（status だけ）はそのまま送り直す。
- **HAL**: `tx_link(ctx, link, data, len)` を足した（構造体の最後）。あれば全部これで送る。NULL なら USB の分だけ前からの `tx` で送り、Bluetooth の分は捨てる。HELLO の caps の bit 12（`LINK_BLE`）は `tx_link` がある時だけ立つ。
- **STATUS に通信路の番号は足していない**: flags の空きは bit 7 の1つだけで、それを「ロックを外すキーが無い」に使ったため。ほかの欄（output など）の空きのビットに入れると、今ある欄の意味が変わるので避けた。アプリは HELLO の caps の `LINK_BLE` で「この版は Bluetooth でもつなげる」事だけが分かり、自分がどの通信路でつないでいるかは自分で知っている。
- 練習の相手は1本（USB = 0。`tx` だけ）。

## ロック

ZMK Studio の `&studio_unlock` と同じ考え: キーの動きを変える物と危ない物は、キーボードの上でロックを外した時だけ受ける（パソコンの中の別のアプリが、人の知らないうちにキーの割り当てを書き換えたり、出荷時に戻したり、つなぎ先を変えたりできないように）。

**ロックの下の命令**（定義の `"lock": true`・生成物の `conic_op_needs_unlock()`）。ロック中は中身を見ずに実行せず LOCKED（11）:

| 命令 | 理由 |
|---|---|
| KM_SET・KM_LAYER_SET_NAME・KM_LAYER_MOVE・KM_LAYER_ADD・KM_LAYER_REMOVE | キーの割り当てとレイヤー |
| TABLE_SET・TABLE_CLEAR・TABLE_RESET | コンボ・マクロ・2回押しなど、キーの動きそのもの |
| FACTORY_RESET・REBOOT | 危ない |
| BT_CLEAR・BT_SELECT | 空きのプロファイルを選ぶと、誰でもつなげる広告が始まる |
| OUTPUT_SELECT | 出力を BLE に変えると、打鍵が別の機器へ流れ得る |

**保存していない変更がある時だけロックの下の命令**（定義の `"lock": "dirty"`・`conic_op_locked_when_dirty()`）: SAVE・DISCARD。ロック中で、キーの割り当て・レイヤー・表・ロックの下のパラメーターのどれかに保存していない変更がある時は LOCKED（ロックが閉じた後に、別のプログラムがその編集を確定・破棄できないように）。普通のパラメーターだけが変わっている時は、ロック中でも通る（つまみの調整を保存するたびに外させない）。

**ロックの下のパラメーター**（定義のパラメーターの `"lock": true`・`conic_param_needs_unlock()`・TypeScript の `ParamDef.lock`）。ロック中は、値が変わる PARAM_SET・PARAM_RESET を LOCKED にする（同じ値はよい。1つの頼みの中では、その件だけ LOCKED で、ほかの件は通る）:

| 番号 | 名前 | 理由 |
|---|---|---|
| 0x0102 | system_security_lock | ロックそのものを切れないように。0 → 1 はいつでもよい（0 の時は全部「外れている」扱いなので） |
| 0x1029・0x1129・0x1229 | trackball_mode・trackpad_mode・stick_mode | KEYS にすると、動きが表 8 の割り当てを実行する |
| 0x1031・0x1131 | trackball_am_layer・trackpad_am_layer | オートマウスレイヤーを「F キーと Bluetooth」のレイヤーにすると、動かした直後の普通のキーが `&studio_unlock`・`&sys_reset`・`&bootloader` になる |

- 普通のパラメーター（速さ・曲線・`am_enabled`・`am_timeout_ms`・`am_threshold` など）はロックの外: 決まった範囲の数で、キーの意味を変えられない。アプリの調整の画面で、つまみを動かす度にロックを外させない。
- PARAM_RESET の「全部」（cnt = 0）は、ロック中で、ロックの下のパラメーターのどれかが既定と違う時は、全体を LOCKED にして何も変えない。1件ずつの時は、その件だけ変えずに LOCKED を返す（返事の done に数えない）。
- DISCARD（と芯の `conic_discard()`）は、ロック中はロックの下のパラメーターを始めから戻す対象にしない。`param_changed` の通知が1度も出ないので、ZMK につなぐ側が `security_lock` = 0 の通知で Studio のロックを開ける事が起きない。
- **HELLO でロックを閉じる**: 新しくつないだアプリは必ず HELLO を送るので、HELLO を受けたら（`security_lock` = 1 の時）HAL の `lock_close` を呼ぶ。ポートの開け閉め（DTR）だけを見ると、1 秒より短い開け閉めを見逃すため。HELLO の後の STATUS の flags は「ロック中」。HELLO の返事の形は変えていない（返事にロックの状態は無い）。
- **自動で閉じるまでを延ばす**（HAL の `lock_touch`）のは、ロックが外れている間に、ロックの下の命令が通った時と、ロックの下のパラメーターを変える PARAM_SET・PARAM_RESET が通った時だけ。HELLO・STATUS_GET・読む命令・TELEMETRY_SET・普通の PARAM_SET・SAVE では延ばさない（別のプログラムが STATUS_GET を送り続けるだけで、外れたままにできないように）。
- ロックの状態が変わった時（`conic_on_lock_changed()`）は、送り直しの覚えを消す（ロックの判定より前の返事を、同じ seq で送り直さない）。
- **ロック中の変わり方**: TELEMETRY_SET は受けるが KEY の印を落とす（押したキーの位置を流さない）。ロックが閉じた時にも KEY を落とす。BT_INFO はつなぎ先の番地を 0 で返す。STATUS_GET の flags の bit 5 = ロック中。**押したキーの位置以外の知らせ（今のレイヤー・ボールの動き・電池など）は、ロック中も出る**。
- **ロックが働いていない時の Bluetooth**: 「ロックが働いている」= HAL に `is_unlocked` があり、`security_lock` が 1 で、`lock_unavailable`（STATUS の bit 7）でない時。働いていない時に Bluetooth（`CONIC_LINK_BLE`）から来た「ロックの下の物」は、実行せずに **NEEDS_USB（12）** で断る: ロックの下の命令（`conic_op_needs_unlock`）・ロックの下のパラメーターの値が変わる PARAM_SET（その件だけ）と PARAM_RESET（1件ずつはその件だけ・全部リセットはロックの下の物が1つでも既定と違えば全体）・ロックの下に保存していない変更がある時の SAVE／DISCARD。USB は机の上のケーブルだが、Bluetooth はペアリング済みの相手なら離れた所からも届くため。読む命令・ロックの下でないパラメーター・HELLO・STATUS・TELEMETRY は Bluetooth からも受ける。`security_lock` を 0 → 1 にする PARAM_SET も、ロックの下のパラメーターの変更なので Bluetooth からは断る（USB で入れる）。ロック中は、どちらの通信路も今までどおり LOCKED。
  - アプリが先に判定する式（STATUS と HELLO に新しい物は足していない。flags の空きが無いため）: `needsUsb = transport == BLE && !((hello.capabilities & LOCKING) && security_lock == 1 && !(status.flags & LOCK_UNAVAILABLE))`。真なら、ロックの下の物の画面に「USB でつないでください」を出す（NEEDS_USB が返った時も同じ）。
- **ロックを外すキーが無い時**: ZMK につなぐ側は、割り当てに `&studio_unlock` が1つも無い時、ロックを使わない扱いにする（`is_unlocked` がいつも true）。その時は `conic_set_lock_unavailable(c, true)` を呼び、STATUS の flags の bit 7（`LOCK_UNAVAILABLE`）が立つ（変わった時は EV_STATUS）。
- **残る危険**: ロックが外れている間は、Mac の上のどのプログラムでも（Conic のアプリでなくても）書き換えられる。ロックはキーボードの前にいる人が外した時だけ開く歯止めで、どのアプリが送ったかは見分けない。
- **HAL**: `is_unlocked`（NULL = いつも外れている・HELLO の LOCKING の印も立たない）・`lock_touch`（NULL = 何もしない）・`binding_validate`（0 = よい・負の数は CONIC_ST_* として返す・NULL = 検査なし。KM_SET と全部の表の binding を、受け取る時と保存から読む時に通す）・`lock_close`（NULL = 何もしない）。
- **パラメーター `security_lock`**（system・0x0102・0 = 使わない／1 = 使う・既定 1）。0 の時はロックの有無に関わらず全部通り、HELLO でも閉じない。
- 練習の相手は始めは外れていて、HELLO で閉じる（実機と同じ）。`conic_sim_set_locked(sim, false)`（wasm は `conic_sim_set_locked`・TypeScript は `ConicSim.setLocked()`）で、テストと画面の撮影のために後から外せる。

## スティックの真ん中の取り直し（`stick_recenter_on_boot`）

左手のドライバーは、devicetree の `mv-mid`（決まった値）を引いた「真ん中からのずれ（mV）」を送り、遊び（`CONIC_STICK_GATE_MV` = 30mV）の中では何も送らない。ZMK につなぐ側が遊びの分を足し戻して `conic_stick_input()` に渡す。なので計算部分には、真ん中のずれが遊びより大きい時だけ値が届く。

- 取り直すのは `stick_recenter_on_boot` = 1 の時。始まり = 起動の後の最初のスティックの値、または ZMK につなぐ側が左手がつながった（つながり直した）時に呼ぶ `conic_stick_recenter_arm(now)`。
- 始まりから 200ms（`CONIC_STICK_RECENTER_WINDOW_MS`）の間に届いた値の平均を、その起動の間の真ん中にする。間が過ぎた後の最初の値で決まる（1回きり。次に arm するまで取り直さない）。
- 取り直さない時（保存してある真ん中 `center_x_mv`・`center_y_mv` を使う）: 値が 3 個（`CONIC_STICK_RECENTER_MIN_SAMPLES`）に足りない（遊びの中にいて届かない = ずれは 30mV 以内なので取り直さなくてよい）・ゆれ（最大 - 最小）が範囲の 5% を越える（触っていた）・平均が保存してある真ん中から範囲の 15%（`CONIC_STICK_RECENTER_MAX_PERMILLE`・既定の範囲 1600mV なら 240mV）を越えて外れている（倒したまま電源を入れた）。範囲は左右・上下の短い方。
- 左手がつながり直して取り直せなかった時は、前に取り直した真ん中を使い続ける。
- 取り直した値は RAM だけ（保存しない・パラメーターの値は書き換えない）。`stick_recenter_on_boot` を 0 にすると、すぐ保存してある真ん中に戻る。EV_STICK の raw は届いた値のまま、nx・ny は取り直した真ん中で計算する。

## 知らせの期限・SAVE の間・表の中の呼び合い

- **知らせ**: TELEMETRY_SET を受けてから 60 秒（`CONIC_TELEMETRY_LEASE_MS`）で自分で止まる（mask = 0）。アプリは流し続けたい間、20 秒ごとに同じ TELEMETRY_SET を送り直す。HELLO と `conic_link_closed()` でも止まる。止まっている時、`conic_next_tick_ms()` は何も触っていなければ 0。流している時は、溜まった物がある時だけ間ごと・ほかは期限の時刻と（STATUS を選んでいれば）1 秒ごとだけ起こす。EV_STATUS は命令の後とレイヤーの変化の後に見るほか、tick では 1 秒ごと（電池など命令の外で変わる物のため）。
- **SAVE の最小の間** 2 秒（`CONIC_SAVE_MIN_INTERVAL_MS`）: 前の SAVE から 2 秒たたないうちの SAVE は何も書かず BUSY（written = 0）。フラッシュを書き続けさせないため。
- **表の中の呼び合い**: マクロの TAP・PRESS・RELEASE の binding に `conic_macro`・`conic_tap_dance`・`conic_mod_morph` を書けない（マクロから別の物を呼ぶ道は CALL だけ。マクロ → 2回押し → マクロ のような輪を作らせない）。2回押し（表5）の中に `conic_tap_dance`、Shift で別の文字（表6）の中に `conic_mod_morph` を書けない（`conic_macro` はよい）。名前は `conic_init` の時に HAL の `behavior_info` で引いて id を覚える（無ければ検査しない）。WAIT の時間は 10000ms まで。CALL の番号は 32 ビット全部で 32 未満か見る。
- **保存から読む時も同じ検査**: 検査に通らない1件は読まず板の既定のまま、STATUS の flags の bit 6（起動の時に捨てた保存がある）を立てる。
- **保存の形の版**: 保存の中身の意味を変えた時だけ `CONIC_STORAGE_VERSION`（定義の constants）を上げる（定義のハッシュは命令を足すだけで変わるので使わない）。起動の時に版が違えば conic の保存を1つも読まず既定で始め、bit 6 を立てる。次の SAVE で古い鍵を消してから今の版と中身を書く。版の鍵が無い保存（版を足す前の物）は今の版として読む。
- **左手の眠りの時間**（ZMK の側）: 左手は右手から受けた眠りの時間を、受けた時に自分の settings（`conic/l_sleep`）に書く。SAVE・DISCARD・出荷時に戻すの外（5 秒止まったら1度書く・`conic/zmk/NOTES.md`）。
- **保存の途中で電源が落ちた時**（直していない・今の動き）: SAVE は1件ずつ書く。1件の中は壊れない（Zephyr の settings が1件ずつ書くため）が、書き終わった件と書いていない件が混ざる事はある（例: マクロ 3 は新しく、マクロ 4 は古い）。次の起動で、混ざった結果が検査に通らない1件（例: CALL の先が呼ぶ段の上限を越える）は既定に戻り bit 6 が立つ。検査に通る混ざり方は、そのまま読む。
- **KM_SET**: 1つの頼みの binding を先に全部検査（behavior がある・`binding_validate`）してから書く。書く途中で HAL の `km_set` が失敗したら、その頼みで書いた分を `km_get` で覚えておいた前の値に戻してから失敗を返す（`km_get` が無い・失敗した時は戻せない。その時は今の返事の形では何番目まで書いたかを返せない）。
- **KM_BEHAVIORS**: 名前が長すぎて1件も入らない時は名前を 249 バイトで切る（同じ start を返し続けない）。

## テスト

`tests/test_*.c`（114 本）: 通信路2本・ロックを外すキーが無い印・予約のパラメーター・スティックの真ん中の取り直し（`test_link.c`）・ロック・知らせの期限・表の中の呼び合い・保存の版（`test_security.c`）・枠の往復と壊れた入力・全部の命令の正常と異常・パラメーターの範囲と保存と捨てると出荷時に戻す・表の検査・ポインティング（既定で等倍、レイヤー6で ZMK の scaler と同じ 1/8、回転・反転・加速・余りの持ち越し・縦か横だけ・慣性・なめらかさ）・スティック（今のドライバーとの一致・遊び・曲線・範囲の端・キー入力のばたつき）・エンコーダー・オートマウスレイヤー・知らせの間引き・レイヤーの id と並び順（並べ替えても表が id に付いたまま・上のレイヤーが勝つ順が変わる・消すと表が空になり id が使い回される・オートマウスレイヤーが切になる）・マクロから別のマクロを呼ぶ（2段まで・輪を拒む）・HELLO の機器の番号・同じ seq の送り直し・保存してある値と保存と違う物の一覧・表をまとめて読む・板の既定に戻す・レイヤーの名前を id で書く・EV_LOG の時刻。
`tests/wasm_roundtrip.test.ts`: wasm を Node で読み、作った TypeScript の符号化で HELLO から表の読み書き・レイヤーの並べ替え・マクロから別のマクロを呼ぶ・保存と違う物の一覧と保存してある値・全部の表をまとめて読んで1件ずつ読んだ物と比べる・板の既定に戻す・同じ seq の送り直し・保存の書き出しと読み込み・知らせまで往復する。

<!-- gen.py: ここから下は定義から作る。手で直さない -->

定義のハッシュ `0x4ECAF6F1`・決まりの版 1・命令 39・パラメーター 127・表 9

### 命令

ロックの列が「要」の命令は、キーボードのロックが外れている時だけ受ける（ロック中は LOCKED）。「変更あり」の命令は、ロック中に、ロックの下の物（キーの割り当て・レイヤー・表・ロックの下のパラメーター）に保存していない変更がある時だけ LOCKED。

| 番号 | 名前 | 意味 | ロック | 頼み | 返事 |
|---|---|---|---|---|---|
| 0x01 | HELLO | あいさつ |  | なし | protocol_version u16, schema_hash u32, fw_major u8, fw_minor u8, fw_patch u8, capabilities u32, param_count u16, table_count u8, key_count u8, layer_capacity u8, behavior_count u16, max_payload u16, device_uid bytes[8]（機器ごとの番号（HAL の device_uid の8バイトを FNV-1a 64 で混ぜた物・毎回同じ。無ければ全部 0）） |
| 0x02 | STATUS_GET | 状態 |  | なし | flags u8（LOCKED = ロック中。LOAD_DROPPED = 起動の時に検査を通らず捨てた保存がある。LOCK_UNAVAILABLE = 割り当てにロックを外すキー（&studio_unlock）が無いので、ロックを使っていない）, top_layer u8（並び順で一番上の効いているレイヤーの id）, layer_state u32（ビットの位置 = レイヤーの id）, output u8, bt_profile u8, battery_right u8, battery_left u8, unsaved_count u16, uptime_ms u32 |
| 0x10 | PARAM_DESC | パラメーターの記述（start 番目から入るだけ） |  | start u16 | total u16, items[u8 個]{id u16, type u8, flags u8, min i32, max i32, default i32} |
| 0x11 | PARAM_GET | パラメーターを読む（番号を並べる・最大 32） |  | ids[u8 個]{id u16} | items[u8 個]{id u16, status u8, value i32} |
| 0x12 | PARAM_GET_RANGE | 番号の範囲を読む（入り切らない分は next から） |  | first u16, last u16 | next u16（続きの番号。0xFFFF = 終わり）, items[u8 個]{id u16, value i32} |
| 0x13 | PARAM_SET | パラメーターを書く（すぐ効く・最大 32） |  | items[u8 個]{id u16, value i32} | items[u8 個]{id u16, status u8, value i32} |
| 0x15 | PARAM_GET_SAVED | 保存してある値を読む（PARAM_GET と同じ形・最大 32） |  | ids[u8 個]{id u16} | items[u8 個]{id u16, status u8, value i32} |
| 0x14 | PARAM_RESET | 既定の値に戻す（今の値だけ。0 件 = 全部） |  | ids[u8 個]{id u16} | count u16 |
| 0x20 | SAVE | キーボードに保存（変わった物だけ書く） | 変更あり | なし | written u16 |
| 0x21 | DISCARD | 保存した時の状態へ戻す | 変更あり | なし | restored u16 |
| 0x22 | FACTORY_RESET | 出荷時に戻す（範囲を選ぶ） | 要 | scope u32（ビットの和） | なし |
| 0x23 | UNSAVED_LIST | 保存と違う項目の一覧（start 番目から入るだけ） |  | start u16 | total u16, next u16（続きの start。0xFFFF = 終わり）, items[u8 個]{kind u8, table u8, id u16} |
| 0x30 | KM_BEHAVIORS | behavior の一覧（start 番目から入るだけ） |  | start u16 | total u16, items[u8 個]{id u16, param_count u8, name str8} |
| 0x31 | KM_GET | 割り当てを読む（最大 24 個） |  | layer u8（レイヤーの id（無い id は NOT_FOUND））, start u8, count u8 | layer u8, start u8, bindings[u8 個]{binding binding} |
| 0x32 | KM_SET | 割り当てを書く（すぐ効く・最大 24 個） | 要 | layer u8（レイヤーの id（無い id は NOT_FOUND））, start u8, bindings[u8 個]{binding binding} | なし |
| 0x33 | KM_LAYER_INFO | レイヤー1枚の情報（並び順の index → id と名前） |  | index u8（並び順（0 = 一番下・上のレイヤーが勝つ）） | count u8, capacity u8, index u8, id u8, name str8 |
| 0x34 | KM_LAYER_SET_NAME | レイヤーの名前 | 要 | id u8（レイヤーの id（無い id は NOT_FOUND））, name str8 | なし |
| 0x35 | KM_LAYER_MOVE | レイヤーの並びを変える（index。id と表の中身は変わらない） | 要 | from u8, to u8 | なし |
| 0x36 | KM_LAYER_ADD | レイヤーを足す（一番上に足す） | 要 | なし | index u8, id u8（ZMK は消した id を使い回す） |
| 0x37 | KM_LAYER_REMOVE | レイヤーを消す（index。id 0 は消せない。その id の表7〜9は空に、コンボの印から外し、オートマウスレイヤーが向いていれば切にする） | 要 | index u8 | なし |
| 0x40 | TABLE_INFO | 表の一覧 |  | なし | tables[u8 個]{id u8, count u16, entry_min u16, entry_max u16} |
| 0x41 | TABLE_GET | 表の1件を読む |  | table u8, index u16 | table u8, index u16, data bytes |
| 0x42 | TABLE_SET | 表の1件を書く（すぐ効く） | 要 | table u8, index u16, data bytes | なし |
| 0x43 | TABLE_CLEAR | 表の1件を定義の空の1件にする（板の既定には戻さない・0xFFFF = その表を全部） | 要 | table u8, index u16 | なし |
| 0x44 | TABLE_GET_SAVED | 保存してある1件を読む（TABLE_GET と同じ形・保存が無ければ板の既定） |  | table u8, index u16 | table u8, index u16, data bytes |
| 0x45 | TABLE_GET_RANGE | 表をまとめて読む（start から count 件・入るだけ） |  | table u8, start u16, count u16（0 = 入るだけ） | table u8, next u16（続きの start。0xFFFF = 表の終わりまで読んだ）, entries[u8 個]{index u16, data bytes8} |
| 0x46 | TABLE_RESET | 表の1件を板の既定に戻す（0xFFFF = その表を全部・PARAM_RESET と対） | 要 | table u8, index u16 | なし |
| 0x50 | TELEMETRY_SET | 流す知らせを選ぶ（受けてから 60 秒で自分で止まる・ロック中は KEY を落とす） |  | mask u32, input_interval_ms u16（EV_INPUT と EV_STICK の最短の間（0 = 16ms。16 未満は 16）） | mask u32, input_interval_ms u16 |
| 0x58 | EV_STATUS | 状態の変化（STATUS_GET と同じ形） |  | （知らせ） | STATUS_GET と同じ |
| 0x59 | EV_INPUT | 入力機器の生の動きと計算後（間の分を足し合わせる） |  | （知らせ） | device u8, t_ms u32, samples u8, raw_x i16, raw_y i16, cursor_x i16, cursor_y i16, wheel i16, hwheel i16, mode u8, speed u16（速さ（カウント/秒）） |
| 0x5A | EV_KEY | キーの押し離し |  | （知らせ） | t_ms u32, position u8, pressed u8, key_class u8 |
| 0x5B | EV_STICK | スティックの真ん中からのずれと正規化した値 |  | （知らせ） | t_ms u32, raw_x i16（左手のドライバーが送る真ん中からのずれ（mV））, raw_y i16（真ん中からのずれ（mV））, norm_x i16, norm_y i16 |
| 0x5C | EV_ENCODER | エンコーダー（生のカチと出した回数） |  | （知らせ） | t_ms u32, encoder u8, raw_steps i8, direction i8, count u8 |
| 0x5D | EV_LOG | 記録 |  | （知らせ） | t_ms u32, level u8, text bytes |
| 0x60 | REBOOT | 再起動・書き込み待ち | 要 | target u8, mode u8 | なし |
| 0x61 | BT_SELECT | Bluetooth のつなぎ先を選ぶ | 要 | profile u8 | なし |
| 0x62 | BT_CLEAR | Bluetooth のつなぎ先を消す（0xFF = 全部） | 要 | profile u8 | なし |
| 0x63 | BT_INFO | Bluetooth のつなぎ先の一覧（ロック中は番地を 0 で返す） |  | なし | active u8, profiles[u8 個]{connected u8, bonded u8, addr0 u8, addr1 u8, addr2 u8, addr3 u8, addr4 u8, addr5 u8} |
| 0x64 | OUTPUT_SELECT | 出し先（USB／Bluetooth） | 要 | output u8 | なし |

### status

0 OK / 1 UNKNOWN_OP / 2 BAD_ARGS / 3 OUT_OF_RANGE / 4 NOT_FOUND / 5 BUSY / 6 NO_SPACE / 7 UNSUPPORTED / 8 PERIPHERAL_UNREACHABLE / 9 INTERNAL / 10 STORAGE / 11 LOCKED / 12 NEEDS_USB

### パラメーター

ロックの列が「要」のパラメーターは、ロック中に値を変えられない（PARAM_SET・PARAM_RESET が LOCKED）。

| 番号 | 名前 | 意味 | ロック | 最小 | 最大 | 既定 | 単位 |
|---|---|---|---|---|---|---|---|
| 0x0100 | system_sleep_timeout_min | スリープまでの時間（0 = しない） |  | 0 | 240 | 30 | min |
| 0x0101 | system_idle_timeout_s | （予約）何もしないと省電力に入るまで（予約・使っていない: ZMK v0.3 では組み立ての時に決まる CONFIG_ZMK_IDLE_TIMEOUT） |  | 5 | 3600 | 30 | s |
| 0x0102 | system_security_lock | ロックを使う（0 = 使わない。変えるのはロックが外れている時だけ） | 要 | 0 | 1 | 1 |  |
| 0x0200 | typing_tap_dance_term_ms | 2回押しの間 |  | 50 | 1000 | 200 | ms |
| 0x0201 | typing_combo_timeout_ms | コンボの同時とみなす間の既定 |  | 10 | 500 | 50 | ms |
| 0x0202 | typing_sticky_release_ms | ワンショットが切れるまで |  | 100 | 10000 | 1000 | ms |
| 0x1000 | trackball_enabled | 入／切 |  | 0 | 1 | 1 |  |
| 0x1001 | trackball_swap_xy | 縦横の入れ替え |  | 0 | 1 | 0 |  |
| 0x1002 | trackball_invert_x | 左右の反転 |  | 0 | 1 | 0 |  |
| 0x1003 | trackball_invert_y | 上下の反転 |  | 0 | 1 | 0 |  |
| 0x1004 | trackball_rotation_deg | 回転（度） |  | -180 | 180 | 0 | deg |
| 0x1005 | trackball_scale_x | 左右の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1006 | trackball_scale_y | 上下の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1007 | trackball_smoothing | なめらかさ（0〜3） |  | 0 | 3 | 0 |  |
| 0x1008 | trackball_accel_enabled | 加速 |  | 0 | 1 | 0 |  |
| 0x1010 | trackball_accel_0 | 加速の曲線 0 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1011 | trackball_accel_1 | 加速の曲線 250 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1012 | trackball_accel_2 | 加速の曲線 500 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1013 | trackball_accel_3 | 加速の曲線 1000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1014 | trackball_accel_4 | 加速の曲線 2000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1015 | trackball_accel_5 | 加速の曲線 4000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1016 | trackball_accel_6 | 加速の曲線 8000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1017 | trackball_accel_7 | 加速の曲線 16000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1020 | trackball_cursor_speed | カーソルの速さ |  | 10 | 10000 | 1000 | permille |
| 0x1021 | trackball_scroll_counts | スクロールの量（何カウントで1目盛り） |  | 1 | 256 | 8 | count |
| 0x1022 | trackball_scroll_invert_v | スクロールの向き（縦） |  | 0 | 1 | 0 |  |
| 0x1023 | trackball_scroll_invert_h | スクロールの向き（横） |  | 0 | 1 | 0 |  |
| 0x1024 | trackball_axis_lock | 縦か横だけにする（スクロールの時） |  | 0 | 1 | 0 |  |
| 0x1025 | trackball_inertia | 慣性スクロール |  | 0 | 1 | 0 |  |
| 0x1026 | trackball_inertia_glide | 滑る長さ（0〜2） |  | 0 | 2 | 1 |  |
| 0x1027 | trackball_aim_speed | AIM の倍率 |  | 50 | 1000 | 250 | permille |
| 0x1028 | trackball_boost_speed | 速くするキーの倍率 |  | 1000 | 8000 | 2000 | permille |
| 0x1029 | trackball_mode | 普段の使い道 | 要 | 0 | 3 | 0 |  |
| 0x1030 | trackball_am_enabled | オートマウスレイヤー 入／切 |  | 0 | 1 | 1 |  |
| 0x1031 | trackball_am_layer | 入るレイヤー（id） | 要 | 0 | 11 | 7 |  |
| 0x1032 | trackball_am_timeout_ms | 止めてから戻るまで |  | 100 | 10000 | 700 | ms |
| 0x1033 | trackball_am_prior_idle_ms | 打った直後は入らない |  | 0 | 2000 | 0 | ms |
| 0x1034 | trackball_am_threshold | 動かす量のしきい値 |  | 0 | 1000 | 0 | count |
| 0x1035 | trackball_am_exit_on_key | 文字のキーを押すとすぐ戻る |  | 0 | 1 | 0 |  |
| 0x1040 | trackball_cpi | CPI |  | 200 | 3200 | 800 | cpi（刻み 200） |
| 0x1100 | trackpad_enabled | 入／切 |  | 0 | 1 | 1 |  |
| 0x1101 | trackpad_swap_xy | 縦横の入れ替え |  | 0 | 1 | 0 |  |
| 0x1102 | trackpad_invert_x | 左右の反転 |  | 0 | 1 | 0 |  |
| 0x1103 | trackpad_invert_y | 上下の反転 |  | 0 | 1 | 0 |  |
| 0x1104 | trackpad_rotation_deg | 回転（度） |  | -180 | 180 | 0 | deg |
| 0x1105 | trackpad_scale_x | 左右の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1106 | trackpad_scale_y | 上下の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1107 | trackpad_smoothing | なめらかさ（0〜3） |  | 0 | 3 | 0 |  |
| 0x1108 | trackpad_accel_enabled | 加速 |  | 0 | 1 | 0 |  |
| 0x1110 | trackpad_accel_0 | 加速の曲線 0 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1111 | trackpad_accel_1 | 加速の曲線 250 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1112 | trackpad_accel_2 | 加速の曲線 500 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1113 | trackpad_accel_3 | 加速の曲線 1000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1114 | trackpad_accel_4 | 加速の曲線 2000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1115 | trackpad_accel_5 | 加速の曲線 4000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1116 | trackpad_accel_6 | 加速の曲線 8000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1117 | trackpad_accel_7 | 加速の曲線 16000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1120 | trackpad_cursor_speed | カーソルの速さ |  | 10 | 10000 | 1000 | permille |
| 0x1121 | trackpad_scroll_counts | スクロールの量（何カウントで1目盛り） |  | 1 | 256 | 1 | count |
| 0x1122 | trackpad_scroll_invert_v | スクロールの向き（縦） |  | 0 | 1 | 0 |  |
| 0x1123 | trackpad_scroll_invert_h | スクロールの向き（横） |  | 0 | 1 | 0 |  |
| 0x1124 | trackpad_axis_lock | 縦か横だけにする（スクロールの時） |  | 0 | 1 | 0 |  |
| 0x1125 | trackpad_inertia | 慣性スクロール |  | 0 | 1 | 0 |  |
| 0x1126 | trackpad_inertia_glide | 滑る長さ（0〜2） |  | 0 | 2 | 1 |  |
| 0x1127 | trackpad_aim_speed | AIM の倍率 |  | 50 | 1000 | 250 | permille |
| 0x1128 | trackpad_boost_speed | 速くするキーの倍率 |  | 1000 | 8000 | 2000 | permille |
| 0x1129 | trackpad_mode | 普段の使い道 | 要 | 0 | 3 | 0 |  |
| 0x1130 | trackpad_am_enabled | オートマウスレイヤー 入／切 |  | 0 | 1 | 0 |  |
| 0x1131 | trackpad_am_layer | 入るレイヤー（id） | 要 | 0 | 11 | 7 |  |
| 0x1132 | trackpad_am_timeout_ms | 止めてから戻るまで |  | 100 | 10000 | 700 | ms |
| 0x1133 | trackpad_am_prior_idle_ms | 打った直後は入らない |  | 0 | 2000 | 0 | ms |
| 0x1134 | trackpad_am_threshold | 動かす量のしきい値 |  | 0 | 1000 | 0 | count |
| 0x1135 | trackpad_am_exit_on_key | 文字のキーを押すとすぐ戻る |  | 0 | 1 | 0 |  |
| 0x1140 | trackpad_tap_to_click | タップでクリック |  | 0 | 1 | 1 |  |
| 0x1141 | trackpad_typing_block_ms | 打っている間は止める（0 = 止めない） |  | 0 | 2000 | 0 | ms |
| 0x1142 | trackpad_two_finger_scroll | 2本指スクロールの速さ |  | 10 | 10000 | 1000 | permille |
| 0x1200 | stick_enabled | 入／切 |  | 0 | 1 | 1 |  |
| 0x1201 | stick_swap_xy | 縦横の入れ替え |  | 0 | 1 | 0 |  |
| 0x1202 | stick_invert_x | 左右の反転 |  | 0 | 1 | 1 |  |
| 0x1203 | stick_invert_y | 上下の反転 |  | 0 | 1 | 1 |  |
| 0x1204 | stick_rotation_deg | 回転（度） |  | -180 | 180 | 0 | deg |
| 0x1205 | stick_scale_x | 左右の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1206 | stick_scale_y | 上下の倍率 |  | 10 | 10000 | 1000 | permille |
| 0x1207 | stick_smoothing | なめらかさ（0〜3） |  | 0 | 3 | 0 |  |
| 0x1208 | stick_accel_enabled | 加速 |  | 0 | 1 | 0 |  |
| 0x1210 | stick_accel_0 | 加速の曲線 0 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1211 | stick_accel_1 | 加速の曲線 250 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1212 | stick_accel_2 | 加速の曲線 500 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1213 | stick_accel_3 | 加速の曲線 1000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1214 | stick_accel_4 | 加速の曲線 2000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1215 | stick_accel_5 | 加速の曲線 4000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1216 | stick_accel_6 | 加速の曲線 8000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1217 | stick_accel_7 | 加速の曲線 16000 カウント/秒 |  | 100 | 10000 | 1000 | permille |
| 0x1220 | stick_cursor_speed | カーソルの速さ |  | 10 | 10000 | 1000 | permille |
| 0x1221 | stick_scroll_counts | スクロールの量（何カウントで1目盛り） |  | 1 | 256 | 1 | count |
| 0x1222 | stick_scroll_invert_v | スクロールの向き（縦） |  | 0 | 1 | 0 |  |
| 0x1223 | stick_scroll_invert_h | スクロールの向き（横） |  | 0 | 1 | 0 |  |
| 0x1224 | stick_axis_lock | 縦か横だけにする（スクロールの時） |  | 0 | 1 | 0 |  |
| 0x1225 | stick_inertia | 慣性スクロール |  | 0 | 1 | 0 |  |
| 0x1226 | stick_inertia_glide | 滑る長さ（0〜2） |  | 0 | 2 | 1 |  |
| 0x1227 | stick_aim_speed | AIM の倍率 |  | 50 | 1000 | 250 | permille |
| 0x1228 | stick_boost_speed | 速くするキーの倍率 |  | 1000 | 8000 | 2000 | permille |
| 0x1229 | stick_mode | 普段の使い道 | 要 | 0 | 3 | 1 |  |
| 0x1240 | stick_center_x_mv | 真ん中の補正（横・真ん中からのずれから引く） |  | -800 | 800 | 0 | mV |
| 0x1241 | stick_center_y_mv | 真ん中の補正（縦・真ん中からのずれから引く） |  | -800 | 800 | 0 | mV |
| 0x1242 | stick_range_left_mv | 範囲（左・カーソルが左へ動く側。invert_x が入なら生の x がプラスの側） |  | 100 | 3300 | 1600 | mV |
| 0x1243 | stick_range_right_mv | 範囲（右） |  | 100 | 3300 | 1600 | mV |
| 0x1244 | stick_range_up_mv | 範囲（上・カーソルが上へ動く側。invert_y が入なら生の y がプラスの側） |  | 100 | 3300 | 1600 | mV |
| 0x1245 | stick_range_down_mv | 範囲（下） |  | 100 | 3300 | 1600 | mV |
| 0x1246 | stick_inner_deadzone | 内側の遊び（範囲に対して） |  | 0 | 500 | 75 | permille |
| 0x1247 | stick_outer_deadzone | 外側の遊び |  | 0 | 500 | 0 | permille |
| 0x1248 | stick_curve | 曲線（指数・1000 = まっすぐ） |  | 200 | 5000 | 1000 | permille |
| 0x1249 | stick_recenter_on_boot | 電源を入れた時に真ん中を取り直す（左手がつながった後の 200ms の平均。保存してある真ん中から 15% を越えて外れていれば取り直さない・保存しない） |  | 0 | 1 | 0 |  |
| 0x124A | stick_key_directions | キー入力の向きの数（4／8） |  | 4 | 8 | 4 | （刻み 4） |
| 0x124B | stick_key_threshold | キー入力になる倒し具合 |  | 100 | 1000 | 500 | permille |
| 0x2000 | roller_enabled | 入／切 |  | 0 | 1 | 1 |  |
| 0x2001 | roller_invert | 向きの反転 |  | 0 | 1 | 0 |  |
| 0x2002 | roller_debounce_ms | ばたつき止め |  | 0 | 100 | 0 | ms |
| 0x2003 | roller_detents | 何カチで1回出すか |  | 1 | 10 | 1 | count |
| 0x2004 | roller_accel | 速く回すと増える |  | 0 | 1 | 0 |  |
| 0x2005 | roller_accel_max | 増える上限（倍） |  | 1 | 10 | 4 |  |
| 0x2100 | wheel_enabled | 入／切 |  | 0 | 1 | 1 |  |
| 0x2101 | wheel_invert | 向きの反転 |  | 0 | 1 | 0 |  |
| 0x2102 | wheel_debounce_ms | ばたつき止め |  | 0 | 100 | 0 | ms |
| 0x2103 | wheel_detents | 何カチで1回出すか |  | 1 | 10 | 1 | count |
| 0x2104 | wheel_accel | 速く回すと増える |  | 0 | 1 | 0 |  |
| 0x2105 | wheel_accel_max | 増える上限（倍） |  | 1 | 10 | 4 |  |

### 表

| 番号 | 名前 | 意味 | 件数 | 1件のバイト | 1件の並び（offset:名前 型） |
|---|---|---|---|---|---|
| 1 | combo | コンボ | 32 | 28 | 0:flags u8 / 1:key_count u8 / 2:keys u8[8] / 10:binding binding / 20:timeout_ms u16 / 22:prior_idle_ms u16 / 24:layers u32 |
| 2 | macro | マクロ | 32 | 5〜225 | 0:wait_ms u16 / 2:tap_ms u16 / 4:step_count u8 / 5:steps[step_count]{kind u8 binding binding} |
| 3 | hold_tap | 長押しの設定 | 8 | 7 | 0:flavor u8 / 1:tapping_term_ms u16 / 3:quick_tap_ms u16 / 5:prior_idle_ms u16 |
| 4 | key_timing | キーごとの時間 | 62 | 2 | 0:tapping_term_ms u16 |
| 5 | tap_dance | 2回押し | 16 | 32 | 0:tap1 binding / 10:tap2 binding / 20:tap3 binding / 30:term_ms u16 |
| 6 | mod_morph | Shift で別の文字 | 16 | 22 | 0:flags u8 / 1:mods u8 / 2:normal binding / 12:morphed binding |
| 7 | device_layer | 入力機器×レイヤーの動き | 36（device * LAYER_CAPACITY + レイヤーの id） | 3 | 0:mode u8 / 1:speed u16 |
| 8 | stick_keys | スティックのキー入力 | 12（レイヤーの id） | 80 | 0:dirs binding[8] |
| 9 | encoder_layer | エンコーダー×レイヤー | 24（encoder * LAYER_CAPACITY + レイヤーの id） | 20 | 0:cw binding / 10:ccw binding |

<!-- gen.py: ここまで -->
