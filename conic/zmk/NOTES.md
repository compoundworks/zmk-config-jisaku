# conic/zmk の覚え書き（第1段・2026-12-10）

conic の ZMK 側（ZMK v0.3 につなぐ部分）。ZMK・Zephyr のソースは書き換えていない。
「確認」= ソースか組み立てた物で確かめた。「推測」= 確かめていない。「実機」= 実機が無いと確かめられない。

## 置いた物

| 場所 | 中身 |
|---|---|
| `zephyr/module.yml`（リポジトリの根） | `cmake: conic/zmk`・`kconfig: conic/zmk/Kconfig`・`dts_root: conic/zmk` を足した（`board_root: .` はそのまま） |
| `CMakeLists.txt` | ソースを ZMK 本体の `app` に `target_sources(app PRIVATE …)` で入れる。`conic_keys.c` を必ず先頭に置く。組み立ての後に listener の順番を調べる |
| `Kconfig` | `CONFIG_CONIC`（両手）・`CONFIG_CONIC_CENTRAL`（右手）・`CONIC_KEY_LISTENER`・`CONIC_LISTENER_ORDER_CHECK`・`CONIC_LINK_USB`（＋バッファの大きさなど）・`CONIC_BT_NAME_SYNC`・`CONIC_PERIPHERAL_CMD` |
| `include/conic/conic_zmk.h` | 外から呼ぶ関数 |
| `src/conic_keys.c` | `zmk_position_state_changed` の listener（第1段は何もせず `BUBBLE`） |
| `src/conic_zmk.c` | 起動時の初期化・起動時の順番の確かめ（ログ）・Bluetooth の名前を Kconfig の名前に合わせる |
| `src/reboot.c` | `conic_reboot(bool bootloader)` |
| `src/peripheral_cmd.c` | `conic_peripheral_bootloader()`・`conic_peripheral_reset()`（右手だけ） |
| `src/link_uart.c` | 2つ目の CDC-ACM の受け口・送り口（右手だけ） |
| `scripts/check_listener_order.py` | 組み立ての後に ELF を読み、順番が違えば組み立てを失敗にする |
| `dts/bindings/` | 空（第2段で conic の behavior・input processor の binding を置く） |

shield 側: `jisaku_right.conf`（`CONFIG_CONIC`・`CONFIG_CONIC_CENTRAL`・`CONFIG_CONIC_LINK_USB`・`CONFIG_USB_MAX_NUM_TRANSFERS=8`）、`jisaku_left.conf`（`CONFIG_CONIC`）、`jisaku_right.overlay`（`conic_link_uart` のノード）、`Kconfig.defconfig`（名前を `Conic` に）、`config/jisaku.keymap`（予備のレイヤー4枚）。

---

## 確かめ A: listener の順番 → conic が一番前（確認）

結果: 右手（`right`・`right_log`）で、`zmk_position_state_changed` を受け取る順番は
`conic_keys`(0) → `activity`(1) → `behavior_hold_tap`(2) → `combo`(3) → `keymap`(4)。
conic は hold-tap・combo・keymap の前に呼ばれる。

### なぜ前に並ぶか（ソースで確認）
1. ZMK は `.event_subscription` に並んだ順に listener を呼ぶ（`app/src/event_manager.c` の `zmk_event_manager_handle_from`）。並びはリンクの順。
2. `app` というライブラリは Zephyr が `find_package(Zephyr)` の中で作る（`zephyr/cmake/modules/kernel.cmake:211` `zephyr_library_named(app)`）。そのすぐ後の `add_subdirectory(${ZEPHYR_BASE})`（`:214`）の中で、追加モジュールの CMake が読まれる（`zephyr/CMakeLists.txt:610-620`）。
3. ZMK 本体の `target_sources(app …)` は `find_package(Zephyr)` が戻った後（`zmk/app/CMakeLists.txt:24-`）。だから conic が `target_sources(app …)` で足したソースは、ZMK の全部のソースより前に `libapp.a` に入る。
4. リンクは `-Wl,--whole-archive app/libapp.a zephyr/libzephyr.a … modules/…` の順（`build.ninja` の LINK_LIBRARIES）。`app` が一番前で、`zephyr_library()` で作るモジュールのライブラリ（例: `zmk_debounce`・`zmk-pmw3610-driver`）は全部その後ろ。
   → もし conic を `zephyr_library()` にしていたら、conic の listener は ZMK の後ろに並んでいた（推測。リンクの並びからの読み。組み立てては試していない）。
5. リンカの指定は `KEEP(*(".event_subscription"))`（ZMK の `include/linker/zmk-events.ld`）で、Zephyr 全体に `--sort-section=alignment` が掛かる（map では `*(SORT_BY_ALIGNMENT(.event_subscription))`）。購読の構造体はどれも同じ揃え（4 バイト）なので、元の順（アーカイブの順）のまま並ぶ。

### 調べ方（同じ事を後で確かめる時）
- `libapp.a` の中の順: `build/right/build.ninja` の `build app/libapp.a:` の行。先頭が `conic_keys.c.obj`。
- map: `build/right/zephyr/zmk.map` で `__event_subscriptions_start` を探す。直後が `app/libapp.a(conic_keys.c.obj)` の `zmk_event_sub_conic_keyszmk_position_state_changed`。
- シンボル: `~/conic-fw/zephyr-sdk-0.16.8/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm -n build/right/zephyr/zmk.elf | grep zmk_event_sub_`。`ZMK_SUBSCRIPTION(mod, ev)` は `zmk_event_sub_<mod><ev>` という名前を作るので、番地の順が呼ばれる順。
- 自動の確かめ（`CONFIG_CONIC_LISTENER_ORDER_CHECK`・右手で既定で有効）:
  - 組み立ての後に `scripts/check_listener_order.py` が上の nm を読み、`build/<名前>/zephyr/conic_listener_order.txt` に並びを書く。conic が hold-tap・combo・keymap（リンクされている物だけ）より後ろなら**組み立てを失敗にする**。ZMK を上げた時や CMake の書き方を変えた時の見張り。
  - 起動時にも `conic_zmk.c` が同じ事を調べてログに出す（`listener order: …`）。

### 第2段で気を付ける事（順番まわり）
- conic が預かって（`ZMK_EV_EVENT_CAPTURED`）後で戻す時、`ZMK_EVENT_RELEASE(ev)` なら conic の次（`activity`）から続く＝ hold-tap・combo・keymap には1回だけ届く。`ZMK_EVENT_RAISE(ev)` は先頭からやり直すので conic 自身にもう一度届く（自分で印を付けて見分ける必要がある）。
- 今の keymap には ZMK の combo が3つあり、combo.c は確定しなかった2つ目以降のキーを `ZMK_EVENT_RAISE`（先頭から）で出し直す（`combo.c:274`）。その時 conic は同じ押下を2回見る。**conic のコンボ（`typing_combo.c`）も同じく `ZMK_EVENT_RAISE` で出し直すので、置き換えても起きる**（前に「置き換えれば起きない」と書いたのは誤り）。2026-12-10 から `conic_keys.c` が、同じ位置・同じ状態・同じ時刻のイベントを2度数えない（クリックのキーを含むコンボで `mouse_held` が 1 残り、オートマウスレイヤーが戻らなかった。テスト `conic-keys-combo-click`）。
- hold-tap が預かったキーを戻す時は `ZMK_EVENT_RAISE_AT(…, behavior_hold_tap)`（hold-tap の位置から）なので conic には2回目は来ない。
- 購読の数は全部の型を合わせて 255 まで（`event_manager.c` の `uint8_t len`）。今は全部の型を合わせて 22（`right`）。
- conic のソースを足す時も `conic_keys.c` を `CMakeLists.txt` の最初に置いたままにする（同じ `.c` の中では `ZMK_SUBSCRIPTION` を書いた順）。

---

## 確かめ B: 2つ目の CDC-ACM

### 作った物
- `jisaku_right.overlay` に `&zephyr_udc0 { conic_link_uart: conic_link_uart { compatible = "zephyr,cdc-acm-uart"; }; };`（Studio の口 `snippet_studio_rpc_usb_uart` とは別）。
- `src/link_uart.c`: 割り込み駆動の UART API。
  - 受け: UART のコールバック（Zephyr の USB の work queue の上で動く）が `uart_fifo_read` でリングバッファ（`CONFIG_CONIC_LINK_RX_BUF_SIZE`・既定 1024）に溜め、セマフォで conic のスレッド（`conic_link_thread`・スタック 2048・優先度 10）を起こす。スレッドが `conic_link_on_bytes(const uint8_t *, size_t)` を呼ぶ。第1段は弱いシンボルで「何もしない」。第2段で同じ名前の関数を別の `.c` に書けば、そちらが使われる（`--whole-archive` なので弱いシンボルが正しく置き換わる）。溢れたバイトは数えて WRN を出す。
  - 送り: `conic_link_send(const uint8_t *, size_t)` が送りのリングバッファ（既定 1024）に入れて `uart_irq_tx_enable`。コールバックが `uart_fifo_fill` で CDC-ACM に渡す。満杯の時は `CONFIG_CONIC_LINK_TX_TIMEOUT_MS`（既定 100ms）まで待ち、入った分のバイト数を返す。複数のスレッドから呼べる（mutex）。ISR からは呼べない（`-EWOULDBLOCK`）。
  - Mac 側でポートを開いていない（DTR が立っていない）間は `-ENOTCONN` を返し、何も溜めない（USB を抜いている時・Bluetooth だけの時・アプリが閉じている時に古いバイトが溜まらないように）。
- `CONFIG_USB_MAX_NUM_TRANSFERS=8`（右手）: Zephyr の CDC-ACM は1組につき USB の転送の枠を最大2つ使う（受け待ちが常に1つ・送り中が1つ。`cdc_acm.c:268`・`:304` の `usb_transfer`）。既定の 4 は CDC-ACM 2組でちょうど使い切り、足りないと `usb_transfer` が `-ENOMEM`（"No transfer slot available"）で失敗し、送りはその分が捨てられ（`tx_work_handler` は失敗しても `ring_buf_get_finish` する）、受けは止まる。

### できた物の中身（確認）
- `build/right/zephyr/zephyr.dts`: `zephyr,cdc-acm-uart` が2つ（`conic_link_uart`・`snippet_studio_rpc_usb_uart`）。`devicetree_generated.h` で `DT_N_INST_0_zephyr_cdc_acm_uart` = conic、`INST_1` = Studio。
- ELF（`nm`）: `cdc_acm_cfg_0`・`cdc_acm_cfg_1`（記述子・各 0x42 バイト）、`cdc_acm_config_0`・`cdc_acm_config_1`、`cdc_acm_ep_data_0`・`_1`、`hid_cfg_0`。
- 記述子の並び（`.usb.descriptor*` は名前順に並ぶ: `zephyr/include/zephyr/linker/common-ram.ld:111` `SORT_BY_NAME`、`USBD_CLASS_DESCR_DEFINE(primary, instance)` が `.usb.descriptor_primary.1.<instance>` に置く。同じ名前（instance 0 の CDC-ACM と HID）の中はリンクの順）:
  `__usb_descriptor_start` → 装置・構成の頭（27 バイト）→ `cdc_acm_cfg_0`（conic）→ `hid_cfg_0` → `cdc_acm_cfg_1`（Studio）→ 文字列 → `__usb_descriptor_end`。
  interface の番号は起動時にこの順で振られる（`usb_descriptor.c` の `usb_fix_descriptor`）ので、推測では conic = interface 0・1、HID = 2、Studio = 3・4。`right_log` も同じ形で、Studio の代わりに記録用の口が 3・4。
  - 注意: 今までは Studio の口が interface 0・1 だった（変える前の組み立てでも `cdc_acm_cfg_0`＝Studio が `hid_cfg_0` の前。確認）。Mac での `/dev/cu.usbmodem…` の名前（末尾の数字）が変わる見込み（推測）。
  - 注意: Zephyr の旧 USB スタックの CDC-ACM は interface の名前（iInterface）を持たない。Mac のアプリが conic の口を見分けるには、interface の番号（今の組み立てでは 0）で見るのが確か。Chrome の WebSerial（ZMK Studio の Web 版）の選択画面には「Conic」が2つ並ぶ見込み（推測）。

### endpoint の数（Zephyr のソースで数えた）
nRF52840 の USBD: devicetree（`zephyr/dts/arm/nordic/nrf52840.dtsi:474-478`）で `num-bidir-endpoints = <1>`（EP0）、`num-in-endpoints = <7>`、`num-out-endpoints = <7>`、ISO が IN・OUT 1つずつ（EP8・ISO 専用）。割り込み・バルクに使えるのは **IN 7（EP1〜7）・OUT 7（EP1〜7）**。
割り当ては `usb_descriptor.c:226-277` `usb_validate_ep_cfg_data` が、記述子の順に空いている番号を 1 から探して `usb_dc_ep_check_cap`（`drivers/usb/device/usb_dc_nrfx.c:1377`。EP8 は ISO 専用なので弾く）で確かめる。足りないと `usb_fix_descriptor` が失敗し、`usb_enable` が「Failed to configure USB device stack」で失敗する＝ **USB のキーボード（HID）ごと動かなくなる**。

| 部品 | IN | OUT | 根拠 |
|---|---|---|---|
| HID（ZMK・1つ） | 1 | 0 | `CONFIG_ENABLE_HID_INT_OUT_EP` は無効（`.config`）。`CONFIG_USB_HID_DEVICE_COUNT=1` |
| CDC-ACM 1組 | 2（通知の割り込み・バルク） | 1（バルク） | `cdc_acm.c:89-93`・`:1131-1142` |

| 組み立て | 中身 | IN | OUT | 転送の枠 | 収まるか |
|---|---|---|---|---|---|
| `right` | HID ＋ Studio ＋ conic | 5 / 7 | 2 / 7 | 4 / 8 | 収まる |
| `right_log` | HID ＋ 記録 ＋ conic | 5 / 7 | 2 / 7 | 4 / 8 | 収まる |
| （仮）Studio ＋ 記録 ＋ conic | HID ＋ CDC 3組 | 7 / 7 | 3 / 7 | 6 / 8 | ちょうど収まる（余り 0） |
| （仮）CDC 4組 | | 9 / 7 | | | 収まらない |

- 今ある組み立てで収まらない物は無い。どの版でも conic の通信路を止める必要は無かった。止める時は `-DCONFIG_CONIC_LINK_USB=n`（build.yaml の `cmake-args` か `build.sh … -- -DCONFIG_CONIC_LINK_USB=n`）。ノードは残っても、`CONFIG_CONIC_LINK_USB=n` なら conic は読み書きしない（ただし CDC-ACM のノードがある限り endpoint は使う。endpoint を返すには overlay のノードを消すか `status = "disabled"` にする）。
- `build.yaml` の「ZMK Studio は USB の口を取り合う」の件: endpoint の数では Studio と記録の口と conic の3つが同時に収まる。取り合いの根拠は今回のソースの範囲では見つからなかった（実機で確かめていない）。

---

## devicetree・名前

### 予備のレイヤー4枚
- `config/jisaku.keymap` の終わりに `spare_layer_8`〜`spare_layer_11` を `status = "reserved"` で足した（ZMK の docs `docs/docs/features/studio.md`「Including Extra Layers」の書き方）。今の8枚（0〜7）の中身と番号は変えていない。
- 数に入るのは `CONFIG_ZMK_STUDIO=y` の時だけ（`app/include/zmk/keymap.h:11-15`）。確認: `right` では `keymap_layer_orders` が 12 バイト・`zmk_keymap_layer_names` が 12×20 バイト＝12枚、`right_log`（Studio 無し）では `zmk_keymap` が 8×62 件＝8枚。
- `right_log` だけ、ZMK の `keymap.c:56`・`:60` で「excess elements in array initializer」の警告が 8 件増える（名前とエンコーダーの表は Studio が無くても全部の子を並べるため、後ろの予備の4枚が切り捨てられる）。動きへの害は無い（後ろの予備が捨てられるだけ）。消すには予備のレイヤーを記録用の版で外す仕組みが要る（今はしていない）。
- 第2段で: 予備のレイヤーは `sensor-bindings` を持たないので、有効にしてもエンコーダーはそのレイヤーで何もしない（下のレイヤーへ落ちる）。conic で全部のレイヤーのエンコーダーを持つなら、予備のレイヤーにも conic の `sensor-bindings` を書く。予備は Studio 無しの組み立てでは存在しない。

### Kconfig（右手の `build/right/zephyr/.config` で確認）
`CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE=y`・`CONFIG_ZMK_BEHAVIOR_LOCAL_IDS=y`・`CONFIG_ZMK_KEYMAP_LAYER_REORDERING=y`（どれも `CONFIG_ZMK_STUDIO=y` から）。
`right_log` は `CONFIG_ZMK_STUDIO=n` なので3つとも無効（その版では conic から割り当てを書けない）。

### キーボードの名前 Jisaku39 → Conic
`Kconfig.defconfig` の `ZMK_KEYBOARD_NAME` を `"Conic"` にした。ここから `USB_DEVICE_PRODUCT`・`BT_DEVICE_NAME`・`BT_DIS_MODEL`・Studio の名前（`studio/core_subsystem.c:25`）が決まる（`zmk/app/Kconfig:10-35`）。確認: `.config` で全部 `"Conic"`。

名前を変えた時に起きる事（ソースから言える範囲）:
- **Bluetooth の名前は、そのままでは変わらない**（確認・ソース）。ZMK は `BT_DEVICE_NAME_DYNAMIC` を有効にする（`zmk/app/Kconfig:152` imply）。Zephyr は最初の起動で名前を settings の `bt/name` に保存し（`subsys/bluetooth/host/settings.c:247-250` → `hci_core.c:4127-4139`）、次からは保存した名前を読む。広告は `BT_LE_ADV_OPT_USE_NAME`（`zmk/app/src/ble.c:58-59`）で保存した名前を使う。→ `Jisaku39` のまま広告し続ける。
  - 対策として `CONFIG_CONIC_BT_NAME_SYNC`（右手・既定で有効）を入れた。settings を読み終えた後（ZMK が広告を始める前。Zephyr は静的な settings ハンドラーの commit を先に呼び、ZMK の `ble` ハンドラーは動的なので後: `subsys/settings/src/settings.c:237-269`）に、保存した名前と Kconfig の名前が違えば `bt_set_name("Conic")` を呼ぶ。`bt/name` が1回だけ書き換わる。ペアリングの情報（bond）には触らない。
- **左右のペアリング**: 影響なし（確認・ソース）。右手は左手を名前でなく分割サービスの UUID で探し（`split/bluetooth/central.c:852`）、一度つないだ後は保存したアドレスで照合する（`:797-804` のコメント・`zmk_ble_put_peripheral_addr`）。左手の名前（`CONFIG_BT_DEVICE_NAME=""`）も変えていない。左手の広告に名前は入っていない（`split/bluetooth/peripheral.c:42-45`）。
- **Mac とのペアリング（Bluetooth）**: bond はアドレスと鍵で持つので、名前が変わってもペアリングは切れない（推測・Bluetooth の仕組みから）。Mac の「Bluetooth」設定に出る名前が `Conic` に変わるか、古い `Jisaku39` のまま残るかは実機で確かめる。
- **USB**: 製品名の文字列が `Conic` になる。VID/PID（0x1D50/0x615E）とシリアル番号は同じ。Mac のキーボードの種類（JIS など）や修飾キーの設定が引き継がれるかは実機で確かめる。
- **ZMK Studio**: 一覧の名前が `Conic` になる。

### ほかに Jisaku と出る所（変えていない・一覧だけ）
| 場所 | 中身 | 画面に出るか |
|---|---|---|
| `boards/shields/jisaku/jisaku.dtsi:46` | `jisaku_layout` の `display-name = "Jisaku v3.9"` | ZMK Studio の物理配置の名前として出る |
| `boards/shields/jisaku/jisaku.zmk.yml:3` | `name: Jisaku v3.9` | ファームウェアには入らない（ZMK のボード一覧用の説明） |
| `README.md:1`・`:71` | 題名・「Studio で「Jisaku39」を選ぶ」 | 説明書き。71行目は今は `Conic` が正しい |
| `config/jisaku.keymap:2`・`jisaku.dtsi:2` | コメント | 出ない |
| `build.yaml` の `artifact-name: jisaku_*_usb_logging` | Actions の成果物の名前 | 出ない |

### 見つけた事（今回の変更とは別・前から）
- レイヤーの名前が切れている: `CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN` は 20 バイト（既定）で、`基本（大西配列）`（24 バイト）と `F キーと Bluetooth`（21 バイト）は入り切らない（組み立ての警告「initializer-string for array of 'char' is too long」・`devicetree_generated.h`）。20 バイトで切られ、終わりの NUL も無くなる。日本語は1字3バイトなので6字まで。Studio や conic の KM_LAYER_INFO で名前が化けたり次の名前とつながったりする見込み（推測）。直すなら `CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN` を上げる（RAM はレイヤー数 × 増やした分）。

---

## 左手を書き込み待ちにする呼び方

右手のコードから、キーを押さずに、左手で ZMK の `&bootloader` を実行させる:

```c
#include <zmk/split/central.h>   // int zmk_split_central_invoke_behavior(uint8_t source,
                                  //   struct zmk_behavior_binding *binding,
                                  //   struct zmk_behavior_binding_event event, bool state);
struct zmk_behavior_binding binding = {.behavior_dev = "bootload", .param1 = 0, .param2 = 0};
struct zmk_behavior_binding_event event = {.layer = 0, .position = 0,
                                           .timestamp = k_uptime_get(), .source = 0};
zmk_split_central_invoke_behavior(0 /* 左手 = peripheral 0 */, &binding, event, true /* 押す */);
```

- `"bootload"` は `&bootloader` の device の名前（`zmk/app/dts/behaviors/reset.dtsi`: `bootloader: bootload { compatible = "zmk,behavior-reset"; type = <RST_UF2>; }`）。`&sys_reset` は `"sysreset"`。どちらも `/omit-if-no-ref/` が無いので左手の組み立てにも必ずある。分割の BLE は名前を 8 文字までしか運ばない（`ZMK_SPLIT_RUN_BEHAVIOR_DEV_LEN 9`）ので、どちらも収まる。
- 左手では `split/peripheral.c` の命令の受け口が `behavior_keymap_binding_pressed` を呼び、`behavior_reset.c` が `sys_reboot(0x57)`（UF2 の書き込み待ち）を実行する。離す（`state = false`）は要らない（その前に再起動する）。
- 実装: `src/peripheral_cmd.c` の `conic_peripheral_bootloader()`・`conic_peripheral_reset()`。
- 戻り値の 0 は「右手の送りの待ち行列に入った」だけ。BLE の書き込みは応答なし（`bt_gatt_write_without_response`）で、左手がつながっていない時は送る段階でログに「Source not connected」が出るだけで、呼んだ側には分からない（`split/bluetooth/central.c:1035-1038`）。左手が本当に書き込み待ちに入ったかは、Mac に左手の UF2 のドライブが出るかで見る。
- 右手自身: `conic_reboot(true)` = `sys_reboot(RST_UF2)`（書き込み待ち）、`conic_reboot(false)` = `sys_reboot(RST_WARM)`（`&sys_reset` と同じ・`type` の既定 0）。`behavior_reset.c` と同じやり方。

---

## 組み立ての結果（2026-12-10・`~/conic-fw/build.sh <名前> -p`）

| 名前 | 結果 | UF2 | 変える前（`HEAD` の 5f9d05e を同じ環境で組み立て） |
|---|---|---|---|
| right | 通った | 556,032 bytes（FLASH 277,880 B・RAM 93,314 B） | 545,280（FLASH 272,508・RAM 76,234） |
| left | 通った | 359,424 bytes | 359,424 |
| reset | 通った | 99,328 bytes | 99,328 |
| right_log | 通った | 643,584 bytes | 638,976 |
| left_log | 通った | 447,488 bytes | — |

- 警告: 変える前と並べて比べた。`right`・`left`・`reset` は警告の中身が同じ。`right_log` だけ上の「予備のレイヤー」の 8 件が増えた。conic の `.c` からの警告は 0。
- 右手の RAM が約 17 KB 増えた主な理由（推測を含む）: 予備のレイヤー4枚ぶんの割り当ての表（`zmk_keymap` が 8→12 枚で 1 枚 62×16 バイト）と Studio の表、CDC-ACM 1組（中のリングバッファ 1024×2）、conic のリングバッファ 1024×2 とスレッドのスタック 2048、転送の枠 4→8。

---

## 実機で確かめる事
1. 右手を USB でつなぐと、Mac に USB シリアルが2つ出る（`ls /dev/cu.usbmodem*`）。どちらが conic（interface 0）でどちらが Studio かを、`ioreg -p IOUSB -l` などで interface の番号と並べて確かめる。
2. ZMK Studio（Web・Chrome）が、2つ並んだ口のうち Studio の方を選べばつながる。
3. conic の口を開いて送っても、何も返らない事（第1段は受けて捨てるだけ）・キーボードが固まらない事。口を開いていない時に `conic_link_send` が `-ENOTCONN` を返す事（第2段で）。Conic.app の SerialPort が開く時に DTR を立てている事（立てないと conic は何も送らない）。
4. 起動時のログ（`right_log`）に `listener order: conic_keys is position_state_changed listener #0` と `conic: central`・`conic link: listening on conic_link_uart` が出る。
5. 名前: Mac の Bluetooth の一覧・USB・Studio に `Conic` と出る。初回の起動のログに `conic: Bluetooth name "Jisaku39" -> "Conic"` が出る。Mac と左手とのペアリングが切れていない。
6. `conic_peripheral_bootloader()` で左手が書き込み待ちに入る（第2段で REBOOT の命令につないでから）。
7. 予備のレイヤーを ZMK Studio の「Add layer」で足せる（12 枚まで）。

## 第2段で気を付ける事
- conic のソースは今の `CMakeLists.txt` の形（`target_sources(app …)`）で足す。`zephyr_library()` にすると listener が ZMK の後ろに回る。`conic_keys.c` は先頭のまま。`conic/core` を C のライブラリにする時も、listener を持つ物は `app` に入れる（listener を持たない計算だけの部分は別のライブラリでも順番に関係しない）。
- `conic_link_on_bytes()` は USB のコールバックではなく conic のスレッドの上で呼ばれる。そこから `conic_link_send()` を呼んでよい。ZMK の keymap の関数（`zmk_keymap_set_layer_binding_at_idx` など）は排他が無い（`keymap.c` に `TODO: Need a mutex`）ので、ZMK の system work queue に渡して呼ぶ方が安全（推測）。
- conic のスレッドの優先度 10 は ZMK の他のスレッドとの兼ね合いを見ていない。重い処理を置く時は見直す。
- 受けのリングバッファは `conic_link_on_bytes()` が戻るまで場所を返さない。COBS の1枠（最大 256 バイト＋頭）が1回で来るとは限らないので、芯の側で継ぎ足して枠を組み立てる。
- `right_log` は Studio が無いので、予備のレイヤー・割り当ての保存（`SETTINGS_STORAGE`）が無い。conic の割り当ての命令はその版では「この版には無い機能」を返すようにする。
- Bluetooth の通信路（GATT）はまだ無い。
- settings のキーの頭に `conic_bt_name` を使った（値は保存しない・commit だけ）。第2段で conic の設定を `conic/…` に置く時にぶつからない。

---

# 第2段の前半: 計算部分（conic/core）を ZMK につなぐ（2026-12-10）

## 置いた物

| ファイル | 中身 |
|---|---|
| `src/core_glue.c` | 計算部分を1つ持つ・HAL の送る／時刻／保存・settings の読み込み・Conic Link の受け渡し・10ms の tick・1秒ごとの見回り・ZMK の知らせ（レイヤー・USB・BT・出力先・電池）の受け口 |
| `src/hal_keymap.c` | HAL のキーの割り当て・behavior の一覧・レイヤー。キーの種類（普通・マウス・修飾・レイヤー）の判定 |
| `src/hal_device.c` | HAL の状態（STATUS）・再起動・BT・出力先・機器の番号（`device_uid` = FICR の DEVICEID）・パラメーターと表が変わった時の処理 |
| `src/input_processor.c` | `conic,input-processor`（ポインティング）と `conic,virtual-pointer`・CPI |
| `src/behavior_pointer_mod.c` | `&conic_aim`・`&conic_boost` |
| `src/behavior_encoder.c` | `&conic_enc`（ローラーとホイール）と、押す・離すを組で出す待ち行列 |
| `src/sleep.c` | その場で変えられるスリープの時間（左右とも） |
| `src/behavior_sleep_time.c` | 左手だけ: `conic_sl`（右手から時間を受け取る） |
| `src/board_defaults.c`・`gen/board_defaults_data.c`・`scripts/board_defaults_to_c.py` | 板の既定の表（コンボ3・マクロ3・回す物の割り当て）。behavior の番号は起動の時に名前から引く |
| `dts/bindings/*.yaml`・`dts/conic_behaviors.dtsi` | devicetree の定義（keymap から include） |
| `tests/core-boot/`・`../../.github/workflows/conic-tests.yml` | ZMK の native テスト（GitHub Actions 用。手元では動かせない） |
| `boards/shields/jisaku/conic_stick.h` | スティックの遊び（左右で共有） |

## どのスレッドで動くか

計算部分を呼ぶのは全部 ZMK の system workqueue（`k_sys_work_q`）。ほかのスレッドは `conic_zmk_post()`（待ち行列 64 件）か、決まった受け渡しの場所に置いて `conic_zmk_kick()` するだけ。

| どこから | スレッド | conic がする事 |
|---|---|---|
| 玉・トラックパッド・スティックの input processor | Zephyr の input スレッド（`CONFIG_INPUT_MODE_THREAD`） | 1回分（sync まで）を足し合わせ、spinlock の中で渡す（スティックは 8 件の輪） |
| キーの listener（`conic_keys.c`） | kscan / 分割の受け取り = system workqueue | 押した時のキーの種類を覚え、`EV_KEY` を待ち行列へ |
| sensor の behavior（`&conic_enc`） | system workqueue | 回した数を待ち行列へ |
| レイヤー・USB・BT・出力先の知らせ | 起こした所（たいてい system workqueue） | 待ち行列へ |
| 電池の知らせ | ZMK の低優先の workqueue | 待ち行列へ |
| Conic Link の受信 | Conic Link のスレッド | バッファを渡して、system workqueue が読み終えるまで待つ |
| 起動の時の settings の読み込み | main | ここだけ直接 `conic_init()`（まだ誰も計算部分を使っていない。終わってから「使える」の印を立てる） |

system workqueue の stack は 2048 → 3072 にした（右手の .conf）。

## ポインティングの出し方

`input_listener.c` を読んで決めた事: listener は processor が STOP を返した event を捨て、`sync` の付いた event が来た時に HID の報告を送る。X・Y・WHEEL・HWHEEL・ボタン 0〜4 だけを扱う。

1. 3つの listener（玉・トラックパッド・スティック）の processor を `<&conic_ip 0/1/2>` だけにした（前の temp-layer・scaler・スクロールへの置き換え・層6の上書きは全部外した）。
2. `conic_ip` は REL の X・Y・WHEEL・HWHEEL を溜めて STOP。sync の付いた event で1回分を system workqueue へ渡す。ボタン（トラックパッドのタップ）はそのまま通す。
3. system workqueue で `conic_pointing_input`（X・Y）・`conic_pointing_scroll_input`（トラックパッドの2本指）・`conic_stick_input`（スティック）を呼ぶ。
4. 結果は `conic_vptr`（`conic,virtual-pointer`・processor の無い listener が付いている）に `input_report()` で出す。HID の報告を作るのは ZMK の input listener のまま（input スレッド）。
5. 向きのキー（KEYS の使い方）は、表8で引いた behavior を `zmk_behavior_invoke_binding()` で押す・離す。押した物は覚えておき、レイヤーが変わった時・左手が切れた時・表8が変わった時に全部離す。
6. 10ms の tick（`conic_next_tick_ms()` が 0 の間は止める）で慣性スクロール・なめらかさの残り・オートマウスレイヤーを戻す。

起動の直後（計算部分の準備ができるまでの約 0.1 秒）は processor が何もせずに通す。

### スティック

- 左手のドライバー: `mv-min-max = <0>`（端で切らない）・`scale-divisor = <1>`・反転なし・`CONFIG_ANALOG_INPUT_REPORT_INTERVAL_MIN=0`（そのまま）・`sampling-hz = <20>`（そのまま）。単位は「真ん中からのずれ（mV）」（`analog_input.c` の `v = mv - mv_mid`）。
- **頼まれた「遊び 0」にはしなかった。** 0 にすると、触っていない時のゆれ（±15mV）で 50ms ごとに送り続け、左右の `activity.c` が「触っている」と数えて、どちらも眠らなくなる。遊びを 30mV（`conic_stick.h`）だけ残し、右手の processor が同じ 30 を足し戻す（ドライバーは `|v| ≥ 30` の時 `v ∓ 30` を送る）。計算部分には ±30mV より内側のずれが届かないので、真ん中の補正（`stick_center_*_mv`）で 30mV 未満のずれは見えない。計算部分の内側の遊び（既定 120mV）の方が大きいので、動き始める所は前と同じ。
- 遊びの中に入るとドライバーが送らなくなるので、150ms 届かなければ `(0,0)` を1回渡す（向きのキーを離すため）。

### CPI とトラックパッドの設定

| 設定 | その場で変わるか |
|---|---|
| `trackball_cpi` | 変わる。`sensor_attr_set(玉, SENSOR_CHAN_ALL, PMW3610_ATTR_CPI(=0), cpi)`。ドライバーの準備前は -EBUSY なので 250ms ごとに 20 回までやり直す。既定（800）が devicetree と同じなので、既定のままならセンサーに触らない |
| `trackpad_tap_to_click` | 変わる（2026-12-10 の続き）。conic が IQS5xx のレジスタを直接書く（`src/trackpad_iqs5xx.c`・下の「トラックパッドの設定をその場で変える」）。次に触った時に効く |
| それ以外のトラックパッドのドライバーの設定（下の一覧） | 変わらない。組み立て直しが要る |

## 回す物（ローラー・ホイール）

- 全部のレイヤー（予備の4枚も）の `sensor-bindings` を `<&conic_enc 0 &conic_enc 1>` にした。前の `scroll_v`・`scroll_h` は残した（表9の既定の元・`&msc` を keymap に残すため）。
- `behavior_sensor_rotate_common.c` を読んだ: ZMK は割り当てのある全部のレイヤーに `accept_data` を呼び、角度を `360 / triggers-per-rotation`（今は 36 度）で割った数を出し、余りをセンサーとレイヤーごとに持つ。一番上の有効なレイヤーにだけ `process` を呼ぶ。`&conic_enc` はこの計算を同じに写した（ZMK の常に真になる条件もそのまま）。
- 回した数 → `conic_encoder_input()`（ばたつき・加速・反転・何回で1回か）→ `conic_encoder_binding()`（表9・空のレイヤーは下へ）→ conic の待ち行列で「押す・20ms・離す」。
- 待ち行列（64 回分）は押すと離すを1組で入れ、溢れた時は組ごと捨てる。押した後の離すは必ず出る（ZMK の behavior の待ち行列は満杯の時に離すだけ捨てる事があり、`&msc` のスクロールが止まらなくなる）。

## スリープ

- `CONFIG_ZMK_IDLE_SLEEP_TIMEOUT` は組み立ての時の定数なので、約23日（2000000000）にして ZMK は事実上眠らせない。conic が「最後に触った時」（キー・回す物・全部の input event。`activity.c` と同じ元）から数え、1秒ごとに見て、時間を過ぎていて USB の電源が無ければ `activity.c` と同じ手順（`zmk_activity_state_changed(SLEEP)` → `zmk_pm_suspend_devices()` → `sys_poweroff()`。失敗したら `zmk_pm_resume_devices()`）で眠る。どれも ZMK の公開された関数。
- 右手: パラメーター `system_sleep_timeout_min`（既定 30・0 = 眠らない）。
- 左手: 右から左へ届く道は behavior を動かす事だけなので、左手に `conic_sl`（名前は 8 文字以内）を置き、右手が `zmk_split_central_invoke_behavior()` で param1 = 分 を送る。送るのは、パラメーターが変わった時と、左手がつながった時。左手は受けた値を settings（`conic/l_sleep`）に書く。届くまでは 30 分（`CONFIG_CONIC_SLEEP_DEFAULT_MIN`）。左手の受け口は動かした後に -ENOTSUP を返すが、害は無い（ZMK の peripheral 側のふるまい）。
- 眠りに入る時の ZMK の `IDLE`（30 秒）はそのまま ZMK が出す。

## 保存（settings）

- 鍵: パラメーター `conic/p/<番号の16進>`、表 `conic/t/<表>/<位置>`。
- 起動: 動的な settings handler「conic」を登録する。Zephyr は静的な handler（ZMK の behavior の番号・keymap）の commit の後に動的な handler の commit を呼ぶので、その時には behavior の番号が決まっている。commit の中で: 板の既定の表を作る → `conic_init()`（`storage_read` 無しで呼ぶ＝1件ずつ探さない）→ `settings_load_subtree_direct("conic", …)` で1回だけ全部を読み `conic_storage_put()` → `storage_read` を付ける → 「使える」の印。
- `storage_read`（起動の後も呼ばれる）: `settings_load_subtree_direct("conic/t/1/3", …)` で鍵を指定して1件を読む。Zephyr の settings には鍵を指定して1件読む関数が無く、これが一番近い（`settings.c` の `settings_load_subtree_direct`: 名前が同じか、その下の物だけ callback に来る。下の物は key が空でないので捨てる）。NVS を頭から読むので遅い（数 ms〜）。

### 32KiB に収まるか（見積もり・2026-12-10 の時点。この後 128KiB に広げた＝下の「保存の場所を広げた」）

storage の場所は 8 区画 × 4KiB = 32KiB。NVS は1区画を空けておくので、使えるのは約 28KiB。1件は「中身 + 名前 + 8B の目印2つ」くらい。

| 物 | 全部埋めた時 |
|---|---|
| conic の表（9 種・238 件・中身 10,688B） | 約 17KB（1件あたり約 28B を足す） |
| conic のパラメーター（126 個・全部変えた時） | 約 4KB（1件約 32B） |
| ZMK のキーの割り当て（12 レイヤー × 62 キーを全部変えた時） | 約 30KB（1件約 40B） |
| behavior の番号の表 | 約 2KB |
| BT の接続先 | 約 1KB |

**全部を埋めると約 54KB で、収まらない。** 普段の使い方（表は数十件・割り当ては数十キー）なら数 KB で収まる。区画が埋まると NVS は古い物を詰め直すが、生きている物だけで 28KB を超えると保存が失敗する（`storage_write` は STORAGE のエラーを返す）。案: storage の場所を広げる（xiao の partition を変える。今の settings は消える）か、表の上限を小さくする。

## behavior の番号

- HAL の behavior の id = ZMK の behavior の local id（`CONFIG_ZMK_BEHAVIOR_LOCAL_IDS`・settings の表の型。`CONIC_CORE` が選ぶので Studio の無い `right_log` でも同じ）。名前 = devicetree の node の名前（`key_press`・`mouse_scroll` など）。
- local id は 1 から付き、間が空く事がある。計算部分は KM_SET と表の behavior を「`behavior < behavior_count`」で調べるので、`behavior_count` = 一番大きい local id + 1 とし、使われていない id には名前の無い物（parameter 0 個）を返す。**計算部分へのお願い**: 「数より小さいか」でなく「その id があるか」で調べてほしい。
- 練習の相手（sim）の名前は `kp` などの短い名前、実機は `key_press` などの node の名前で、違う。
- 空（0xFFFF）: ZMK から読んで behavior の無い所は 0xFFFF。0xFFFF を書くと `&trans` を書く（ZMK の keymap は「空」を持てないため）。`&none` と `&trans` はそれぞれ自分の local id を持つ。

## キーの種類（オートマウスレイヤー用）

ZMK の `zmk_keymap_position_state_changed()` と同じ順（上のレイヤーから、有効な物だけ、`&trans` と空は飛ばす）で押した時の binding を引き、`mouse_key_press` = マウス、`momentary_layer`・`layer_tap`・`toggle_layer`・`to_layer`・`sticky_layer` = レイヤー、`key_press` の 0xE0〜0xE7・`conic_aim`・`conic_boost` = 修飾、ほか = 普通。離す時は押した時の種類を使う。

## レイヤーの並び順

ZMK には並び順が変わった（Studio の並べ替え・足す・消す）事の知らせが無い（`keymap.c` は `keymap_layer_orders` を書き換えるだけ）。なので次の時に `conic_on_layer_order_changed()` を呼ぶ: 起動の読み込みの後・レイヤーの状態が変わるたび・Conic Link の命令を読む前・知らせ（telemetry）が入っている間の1秒ごと。

## HAL で作らなかった物

| 関数 | 理由 |
|---|---|
| `bt_clear` の「今のでない1つの接続先」 | ZMK が消せるのは今の接続先（`&bt BT_CLR`）か全部だけ。UNSUPPORTED を返す |
| `km_set`・`km_save` などと、レイヤーの名前・並べ替え・足す・消す | Studio の無い組み立て（`right_log`）では ZMK に口が無いので付けない（計算部分が UNSUPPORTED を返す） |

## 前とふるまいが違う所

| 所 | 前 | 今 |
|---|---|---|
| オートマウスレイヤー | ZMK の temp-layer: 最後に動かしてから 0.7 秒で消える（ドラッグ中でも） | 計算部分: マウスのキーを押している間は消さない。0.7 秒は 10ms の tick で見る |
| スティックの小さい傾き | ドライバーが毎回 300 で割って端数を捨てた | 計算部分が端数を持ち越すので、小さい〜中くらいの傾きで前より少し動く。いっぱいに倒した時の速さは同じ |
| スティックの遊び | 120mV（ドライバー） | 30mV（ドライバー）+ 120mV（計算部分・同じ値） |

## 組み立ての結果（2026-12-10・全部 `-p`）

| 名前 | 結果 | UF2 | FLASH / RAM | 第1段 |
|---|---|---|---|---|
| right | 通った | 617,984 | 308,844 B / 113,914 B | 556,032（277,880 / 93,314） |
| left | 通った | 360,448 | 176 KB / 35,252 B | 359,424 |
| reset | 通った | 99,328 | 49,512 / 11,640 | 99,328 |
| right_log | 通った | 710,656 | 355,076 / 102,460 | 643,584 |
| left_log | 通った | 449,536 | 224,620 / 48,484 | 447,488 |

- right: FLASH +30,964 B・RAM +20,600 B。RAM の内訳: 計算部分 14,280 B（`conic_zmk_core`）・system workqueue の stack +1,024・回す物の待ち行列 1,280・その他（待ち行列・受け渡し・余り）約 4KB。
- 警告: conic のファイル（`conic/`・`boards/`・`config/`）からは 0。残っている警告は第1段と同じ種類（Kconfig の非推奨・PMW3610 のドライバー・`reset` と `right_log` の ZMK の keymap.c）。
- listener の順番: `right`・`right_log` とも `conic_keys` が `zmk_position_state_changed` の 0 番（組み立ての後の検査）。
- devicetree から作られた物（`zephyr.dts` と ELF の `__device_dts_ord_*`）: `conic_input_processor`・`conic_virtual_pointer`・`conic_aim`・`conic_boost`・`conic_enc` は device がある。input listener は 7 個（conic_vptr・玉・トラックパッド・スティック・ZMK のマウスの3つ）。settings handler は `conic_settings_handler`（動的に登録）。`conic_sl` は右手では device を作らない（左手で作る）。
- 計算部分のテスト（`make test-c`）: 73 本・失敗 0。

## ZMK の native テスト（GitHub Actions）

- `native_posix_64` は macOS で組み立てられないので、手元では動かしていない。
- `.github/workflows/conic-tests.yml`: ZMK の `test.yml` と同じ container（`zmkfirmware/zmk-build-arm:3.5`）で `config/west.yml` から west の作業場を作り、`ZMK_EXTRA_MODULES=.`（この repo）で `zmk/app/run-test.sh conic/zmk/tests` を動かす。
- `tests/core-boot`: 計算部分が起動し（ログ「conic: core ready」）、`&kp B` の押す・離すが前と同じに出るか。**まだ一度も動かしていない**ので、初回は直しが要るかもしれない（ログの並び・native_posix で `hal_device.c` の USB／BT の部分が組み立てられるか）。

## 実機で確かめる事（手順つき）

1. **起動して普通に打てる**: 右手を書き込み、USB でつなぎ、`right_log` なら USB のログに `conic: core ready (… stored entries …)` が出る。キーを打って前と同じ文字が出る。
2. **玉の速さが前と同じ**: 第1段のファームと並べて、同じ距離を転がしてカーソルの動く量を比べる（既定 CPI 800・1対1）。
3. **層6で玉がスクロール**: 層6を押しながら転がし、前と同じ量（1/8）でスクロールする。
4. **オートマウスレイヤー**: 玉を動かすと層7が開き、止めて約 0.7 秒で閉じる。マウスのボタンを押したままの間は閉じない（ここは前と違う）。層7のキーを押した後も期待どおりか。
5. **スティック**: 触っていない時にカーソルもスクロールも動かない（ゆれ ±15mV < 遊び 30mV）。普段はスクロール、層6でカーソル。いっぱいに倒した時の速さが前と同じ。小さく倒すと前より少し動く。指を離すと止まる。
6. **左右とも眠る**: スリープの時間を 1 分にして（Conic のアプリの `system_sleep_timeout_min`）、USB を抜いた右手と左手が1分後に眠り、キーで起きる。スティックのゆれで眠れなくならないか。左手は右手とつながってから1分の値を受け取る。0 にすると眠らない。
7. **ローラーとホイール**: 1目盛りで1回スクロールする（前と同じ）。速く回し続けて、止めた時にスクロールが止まる（止まらなくならない）。全部のレイヤーで同じ。
8. **トラックパッド**: カーソル・1本指タップ＝左クリック・2本指タップ＝右クリック・2本指スクロールが前と同じ。
9. **CPI**: アプリで `trackball_cpi` を 1600 にすると玉が速くなり、再起動しても残る。
10. **向きのキー（KEYS の使い方）**: スティックの使い方を KEYS にして、倒した方向のキーが押され、離すと離れる。倒したままレイヤーを変える・左手の電源を切ると、キーが離れる（押しっぱなしにならない）。
11. **BT・出力先・再起動**: アプリから BT の接続先を変える・USB と BT を切り替える・右手／左手を書き込み待ちにする。返事が届いてから再起動する。
12. **保存**: パラメーターと表を変えて SAVE し、電源を入れ直して残る。

## 後半（打鍵のふるまい）を作る人へ

- キーの event は `conic_keys.c` の listener（一番前）で、今は種類を付けて `conic_on_key` へ送るだけ（必ず BUBBLE）。コンボ・ホールドを計算部分で決めるなら、ここで止めて（`ZMK_EV_EVENT_HANDLED`）後で出し直す作りになる。その時は種類の判定（`conic_zmk_key_class`）を押した時に1回だけにしているのを崩さない事。
- 計算部分を呼ぶのは system workqueue だけ（`conic_zmk_post()` で渡す）。listener は system workqueue で動くが、直接呼ぶ前に `conic_zmk_on_sysq()` を確かめる。
- 表のコンボ・マクロは中身が入っている（`board_defaults`）が、まだ動かしていない。devicetree の ZMK のコンボ・マクロは残してある。両方を動かすと2回出るので、表の方を動かす時に devicetree の方を消す。
- behavior を押す時は `conic_zmk_binding_to_zmk()` で ZMK の binding にする（local id → device の名前）。
- 向きのキーの position は `ZMK_VIRTUAL_KEY_POSITION_BEHAVIOR_INPUT_PROCESSOR(装置, 向き)`、回す物は `ZMK_VIRTUAL_KEY_POSITION_SENSOR(番号)`。

---

# 第2段の前半の続き（2026-12-10）

## 保存の場所を広げた（右手だけ・settings 128KiB）

全部の表・パラメーター・割り当てを埋めると約 54KB になり、32KiB に収まらない見積もりだったので、右手だけ広げた。左手は変えない。

| 場所 | 前（ZMK の既定） | 今（右手） |
|---|---|---|
| softdevice | 0x00000〜0x26000 | 変えない |
| code_partition | 0x27000 から 0xc5000（788KiB） | 0x27000 から 0xad000（692KiB） |
| storage | 0xec000 から 0x8000（32KiB・4KiB × 8） | **0xd4000 から 0x20000（128KiB・4KiB × 32）** |
| adafruit_boot（UF2 のブートローダー） | 0xf4000〜0x100000 | 変えない |

- 区切り: `boards/shields/jisaku/conic_flash_right.dtsi`（`jisaku_right.overlay` が include）。NVS の区画の数: `CONFIG_SETTINGS_NVS_SECTOR_COUNT=32`（右手の .conf。既定の 8 のままだと広げた場所の先頭 32KiB しか使わない＝`settings_nvs.c` は区画の数だけ使う）。
- 右手用の settings_reset: shield `conic_flash_right`（区切りと区画の数だけを足す shield。`boards/shields/conic_flash_right/`）を `settings_reset` と組み合わせる。`~/conic-fw/build.sh reset_right`、`build.yaml` の `settings_reset_right`。ZMK の消し方（`reset_settings_nvs.c`）は storage の区切りを丸ごと消すので、新しい区切りの 128KiB（古い 32KiB も含む）を全部消す。
- 確かめた事（組み立ての結果）: `build/right/zephyr/zephyr.dts` と `build/reset_right/zephyr/zephyr.dts` の区切りが上の表のとおり。生成された devicetree の storage は番地 0xd4000・大きさ 131072。map の FLASH は ORIGIN 0x27000・LENGTH 0xad000。UF2 の始まりは 0x27000（前と同じ）。コードの終わりは 0x27000 + 0x4b73c = 0x7273c で、storage の始まり 0xd4000 まで約 390KB 余る。

### 古い区切りの保存が残ったまま新しい区切りで起動したら（Zephyr の `subsys/fs/nvs/nvs.c` の `nvs_startup` を読んだ）

- NVS の中身は区画（4KiB）ごとに閉じていて、番地は「区画の番号＋区画の中の位置」で持つ。区画の大きさは前も今も 4KiB なので、古い 8 区画（0xec000〜0xf4000）は新しい区切りの区画 24〜31 として、そのまま読める形で残る。新しい区画 0〜23（0xd4000〜0xec000）は前はコードの場所の後ろで、今までのファーム（最大でも約 0x80000 まで）は書いていないので、消えた（0xFF の）ままの見込み（工場出荷の時の中身は確かめていない）。
- `nvs_startup` は区画 0 から順に「閉じた区画の次が開いた区画」になる所を探し、そこを書く場所にする。
  - **場合 A（多い）**: 古い NVS の書いていた区画が古い区画 1〜7 だった時。区画 24〜31 の中でその所が見つかり、古い保存（ペアリング・割り当て・behavior の番号・conic の値）は**そのまま正しく読める**。空の区画 0〜23 は「空いている場所」として後から使われる。
  - **場合 B（約 1/8）**: 古い NVS の書いていた区画が古い区画 0（新しい 24）だった時。区画 31 の次の区画 0（空）が書く場所と判断され、本当は一番新しい区画 24 が「一番古い」と扱われる。同じ名前の値が区画 25〜31 にも古い版で残っていると、**古い方の値が読まれる**（ペアリングの鍵や割り当てが前の値に戻る）。後で GC が区画 24 を片付ける時に、古い値の方が残る事もある。
- **右手に左手用の `settings_reset` を使うと**、消えるのは古い場所（新しい区画 24〜31）だけで、区画 0〜23 の保存が残った半端な状態になる。右手には必ず `settings_reset_right` を使う。
- 結論: 場合 B で古い値に戻る事があるので、区切りを変えた最初の1回は消してから入れる。右手のペアリングを消すと左手の側の右手の鍵が合わなくなるので、左右とも消す。

### 実機での入れ方と確かめ方

1. 左手に `settings_reset_left` → 左手に `jisaku_left`。
2. 右手に `settings_reset_right` → 右手に `jisaku_right`。
3. 左右がつながる（右手と左手のペアリングを作り直す）。Mac と BT でペアリングし直す。
4. ZMK Studio と Conic のアプリで割り当て・パラメーターを変えて保存し、電源を入れ直して残る事を見る。
5. （試してよければ）消さずに入れた時の様子: 別の XIAO で、古いファームのまま割り当てを変えて保存 → 消さずに新しい右手のファームを入れ、割り当てとペアリングが残るか（場合 A）を見る。

### 広げた後の見積もり

- 使える量: 32 区画 × 4KiB = 128KiB。NVS は GC のために1区画を空けておくので 124KiB。各区画の最後の目印などで少し減る。
- 全部を埋めた時の約 54KB（conic の表 約 17KB・パラメーター 約 4KB・ZMK の割り当て 約 30KB・behavior の番号 約 2KB・ペアリング 約 1KB）は、使える量の約 44%。GC の時に動かせる余りは約 70KB（区画にして約 17 区画）あり、全部を埋めた状態で書き換えを続けても保存は止まらない見込み。
- 32KiB の時に比べて、1つの値を同じ回数書き換えた時の区画ごとの消去の回数はおよそ 1/4 になる。
- 遅くなる所: 起動の時の読み込みと、起動の後に1件ずつ読む `storage_read`（`settings_load_subtree_direct`）は NVS を頭から全部たどる。中身の量に比例するので、全部埋めると数 ms〜十数 ms と見込む（測っていない）。

## トラックパッドの設定をその場で変える（`src/trackpad_iqs5xx.c`）

ドライバー（`zmk-driver-azoteq-iqs5xx/drivers/input/iqs5xx.c`）は書き換えていない。読んで分かった事:

- 起動の時に1回だけ書く: `SINGLE_FINGER_GESTURES_CONF`（0x06B7）= 1本指タップ・押したまま、`MULTI_FINGER_GESTURES_CONF`（0x06B8）= 2本指タップ・スクロール、`HOLD_TIME`（0x06BD）、`XY_CONFIG_0`（0x0669）= 反転・縦横の入れ替え、`BOTTOM_BETA`（0x0637）、`STATIONARY_THRESH`（0x0672）、`FILTER_SETTINGS`（0x0632）。
- event mode: 話せるのは IQS5xx が RDY を上げている間（通信の窓）。ドライバーの GPIO の割り込みは work を **system workqueue** に入れ、その work がレジスタを読んで最後に 0xEEEE を書いて窓を閉じる。
- 自然なスクロールの向き（`natural-scroll-x/y`）と 2本指スクロールの量（32 で割る）はドライバーの中の計算で、レジスタではない。

安全に書けると判断した理由:

1. **同じスレッド**: conic の `param_changed` も system workqueue で動くので、ドライバーの work と同時には動かない。nRF の TWI のドライバーも1回ずつの転送を順に通す。
2. **窓の中で書く**: conic も同じ RDY の足に GPIO の callback を足す。Zephyr は callback を列の先頭に足す（`gpio_utils.h` の `gpio_manage_callback` が `sys_slist_prepend`）ので、conic の callback が先に呼ばれ、conic の work がドライバーの work より先に system workqueue に入る。conic の work は RDY が上がっている事を確かめてから書き、その後でドライバーの work がいつもどおり読んで窓を閉じる。RDY が下がっていたら書かずに次の窓を待つ。callback を足すのは最初に変える時だけ（ドライバーの初期化よりずっと後）。
3. **既定では触らない**: devicetree と同じ値（既定）の間は何も書かず、callback も足さない。変えた値は次に触った時に書く。
4. **devicetree が上限**: devicetree で切ってある動き（例: 2本指タップ）を conic が入れる事はしない。

`trackpad_tap_to_click` = 0 で、1本指タップ（左クリック）と2本指タップ（右クリック）を両方切る。押したまま（ドラッグ）とスクロールは devicetree のまま残す。

確かめていない事（実機で）:
- 動いている途中にジェスチャーのレジスタを書き換えて、IQS5xx がその場で従うか（ドライバーは `SETUP_COMPLETE` の前に書いている）。
- IQS5xx が自分でリセットした時（ドライバーは `SHOW_RESET` を見て ACK するだけで設定を書き直さない）、ドライバーの設定も conic の設定も消える。これは今のドライバーにもある問題。

### 組み立て直しが要るトラックパッドの設定（アプリの画面には出していない。変える時は devicetree を書き換えて組み立て直す）

今の conic のパラメーターにあるトラックパッドの設定のうち、ドライバーのレジスタに関わるのは `trackpad_tap_to_click` だけで、上のとおりその場で変わる。ほかのパラメーター（向き・倍率・加速・スクロールの量と向き・慣性・オートマウスレイヤーなど）は conic の計算でするので、どれもその場で変わる。

パラメーターに**無い**ドライバーの設定（devicetree）は、変えるには組み立て直しが要る:

| devicetree の設定 | 中身 | レジスタで変えられるか |
|---|---|---|
| `press-and-hold`・`press-and-hold-time` | 押したままでドラッグ・その時間 | 変えられる（0x06B7・0x06BD）。パラメーターを足せば同じやり方で作れる |
| `scroll` | 2本指スクロールの入／切 | 変えられる（0x06B8）。同上 |
| `two-finger-tap` だけを別に切る | 2本指タップ | 変えられる（0x06B8）。今は `trackpad_tap_to_click` と一緒に切る |
| `flip-x`・`flip-y`・`switch-xy` | 向き | 変えられる（0x0669）が、conic の `trackpad_invert_*`・`trackpad_swap_xy` で同じ事ができるので要らない |
| `bottom-beta`・`stationary-threshold` | 感度・止まっているとみなす量 | 変えられる（0x0637・0x0672）。同上の作りで足せる |
| `natural-scroll-x`・`natural-scroll-y` | スクロールの向き（ドライバーの計算） | 変えられない。conic の `trackpad_scroll_invert_v/h` で同じ事をする |
| 2本指スクロールの量（ドライバーの中の 32） | 何カウントで1目盛り | 変えられない。conic の `trackpad_scroll_counts`・`trackpad_two_finger_scroll` で足す方向にだけ合わせられる |

## GitHub Actions の結果（2026-12-10・`gh run list --branch conic-runtime`）

- `Build ZMK firmware`（run 48487265434）: 通った。
- `Conic ZMK tests`（run 48487264929）: 落ちた。組み立てと `&kp B` の押す・離すは前と同じに出たが、「conic: core ready」が出なかった。
  - 原因（ソースで確かめた）: Zephyr の `settings_subsys_init()` は最初の1回に動的な handler の一覧を空にする（`settings.c` の `settings_init`: `sys_slist_init(&settings_handlers)`）。ZMK は `main()` の中でこれを呼び、conic の SYS_INIT はその前に動くので、登録した「conic」が消えていた。**実機の右手でも計算部分が一度も起動しない作りだった**（`settings_subsys_init` を main より前に呼ぶ物は ZMK の中に無い）。
  - 直し: `core_glue.c` の SYS_INIT で先に `settings_subsys_init()` を呼んでから登録する（2回目以降は何もしない関数）。手元の組み立ては通る。Actions ではまだ動かしていない（push が要る）。

## Actions の成果物（UF2）とアプリに入れる物

`Build ZMK firmware` は全部の UF2 を1つの zip（成果物の名前 `firmware`）にまとめる。中の UF2 の名前は `build.yaml` の `artifact-name`（無ければ `<shield>-<board>-zmk`）。2026-12-10 から全部に名前を付けた:

| zip の中の UF2 | 入れる先 | アプリに入れるか |
|---|---|---|
| `jisaku_right.uf2` | 右手（ZMK Studio・Conic Link あり） | 入れる |
| `jisaku_left.uf2` | 左手 | 入れる |
| `settings_reset_left.uf2` | 左手の保存を消す（ZMK の既定の区切り） | 入れる |
| `settings_reset_right.uf2` | 右手の保存を消す（128KiB の区切り） | 入れる |
| `jisaku_right_usb_logging.uf2`・`jisaku_left_usb_logging.uf2` | 記録用（USB にログを出す） | 入れない |

- 取り出し方: `gh run download <run id> -n firmware`（または Actions の画面の Artifacts から `firmware.zip`）で、上の名前の4つを取る。前の名前（`jisaku_right-seeeduino_xiao_ble-zmk.uf2`・`settings_reset-seeeduino_xiao_ble-zmk.uf2` など）は 2026-12-10 の push より前の成果物だけ。
- **右手と左手の reset を取り違えない**: 右手に `settings_reset_left` を入れると古い場所だけが消えて半端になる（上の「古い区切りの保存が残ったまま」）。逆に左手に `settings_reset_right` を入れると、左手のコードの場所の後ろ（0xd4000〜）まで消すが、左手のファームは次に入れ直すので害は無い見込み（左手の保存の場所 0xec000〜 も消える）。

## 組み立ての結果（2026-12-10 の続き・全部 `-p`）

| 名前 | 結果 | UF2 | FLASH / RAM | storage |
|---|---|---|---|---|
| right | 通った | 619,520 | 309,552 B / 114,066 B（FLASH の枠 692KiB） | 0xd4000・128KiB・32 区画 |
| left | 通った | 360,448 | 176 KB / 35,252 B | ZMK の既定（0xec000・32KiB・8 区画） |
| reset | 通った | 99,328 | 49,512 / 11,640 | ZMK の既定（左手用） |
| reset_right | 通った | 99,328 | 49,512 / 11,640 | 0xd4000・128KiB（右手用） |
| right_log | 通った | 712,192 | 355,968 / 102,628 | 0xd4000・128KiB・32 区画 |
| left_log | 通った | 449,536 | 224,620 / 48,484 | ZMK の既定 |

conic のファイルからの警告は 0。listener の順番の検査は right・right_log とも通った。

---

# 第2段の後半: 打鍵のふるまい（コンボ・長押し・2回押し・Shift で別の文字・マクロ）を表から動かす（2026-12-10）

ZMK v0.3（v0.3-branch acfd8e5）の実装を conic の中に別の名前で写し、設定を devicetree の定数ではなく conic の表（表1〜6）から読む。ZMK・Zephyr のソースは変えていない。各ファイルの頭に、写した元のファイルと MIT の表示と変えた所を書いた。

## 置いた物

| ファイル | 中身 |
|---|---|
| `src/typing_hold_tap.c` | 長押し。`behavior_hold_tap.c` の写し。compatible `conic,behavior-hold-tap` |
| `src/typing_combo.c` | コンボ。`combo.c` の写し。表1（listener） |
| `src/typing_tap_dance.c` | 2回押し。`behavior_tap_dance.c` の写し。compatible `conic,behavior-tap-dance` |
| `src/typing_mod_morph.c` | Shift で別の文字。`behavior_mod_morph.c` の写し。compatible `conic,behavior-mod-morph` |
| `src/typing_sticky_key.c` | ワンショット。`behavior_sticky_key.c` の写し。compatible `conic,behavior-sticky-key`（2026-12-10 の続きで足した） |
| `src/typing_macro.c` | マクロ。`behavior_macro.c`・`behavior_queue.c` を読んで作った（写しではない。下の「マクロ」）。compatible `conic,behavior-macro` |
| `src/typing_common.c`・`typing_internal.h` | 表を読む道具・表が変わった時の知らせの受け口 |
| `src/typing_test.c` | テスト専用（`CONFIG_CONIC_TYPING_TEST`）。`&conic_test N` で表を書き換える |
| `dts/conic_typing.dtsi` | `conic_mod_tap`・`conic_layer_tap`・`conic_sticky_key`・`conic_sticky_layer`・`conic_macro`・`conic_tap_dance`・`conic_mod_morph` |
| `dts/conic_typing_pointer.dtsi` | `conic_aim_tap`・`conic_boost_tap`（`conic_behaviors.dtsi` の終わりで include） |
| `dts/bindings/conic,behavior-*.yaml` | 上の binding |
| `tests/typing-*`・`tests/gen_typing_tests.py` | ZMK の native テスト（下の「テスト」）と、それを作るスクリプト（期待する記録の理由はスクリプトの中） |
| `Kconfig` | `CONFIG_CONIC_TYPING`（既定 y・CONIC_CORE があれば）と大きさの設定 |
| `scripts/check_listener_order.py` | conic_keys → conic_hold_tap → conic_combo → conic_tap_dance → keymap の順と、keycode の conic_hold_tap → conic_sticky_key → caps_word → key_repeat → hid_listener の順も調べる |

`config/jisaku.keymap`: `&mt`→`&conic_mod_tap`、`&lt`→`&conic_layer_tap`、`&m_paren` などのマクロ→`&conic_macro 0/1/2`。devicetree の `combos` と3つのマクロは `status = "disabled"` にして ZMK では動かさない（中身は表の既定の元として残す。`scripts/board_defaults_to_c.py` と `conic/tools/keymap_to_c.py` が読む）。前の `&mt {…}`・`&lt {…}` の設定は消した（同じ値が表3の既定と dtsi にある）。

## behavior の名前（アプリが名前で見分ける）

| 名前（device の名前 = KM_BEHAVIORS の名前） | keymap | 引数 | 表 | 中身 |
|---|---|---|---|---|
| `conic_mod_tap` | `&conic_mod_tap 修飾 キー` | 2 | 表3 #0・表4 | 長押しで修飾キー・押すとキー（前の `&mt`） |
| `conic_layer_tap` | `&conic_layer_tap レイヤー キー` | 2 | 表3 #1・表4 | 長押しでレイヤー・押すとキー（前の `&lt`） |
| `conic_aim_tap` | `&conic_aim_tap 0 キー` | 2（1つ目は使わない） | 表3 #2・表4 | 長押しで AIM（`conic_aim`）・押すとキー |
| `conic_boost_tap` | `&conic_boost_tap 0 キー` | 2（1つ目は使わない） | 表3 #2・表4 | 長押しで速くする（`conic_boost`）・押すとキー |
| `conic_tap_dance` | `&conic_tap_dance 番号` | 1 | 表5 | 2回押し |
| `conic_mod_morph` | `&conic_mod_morph 番号` | 1 | 表6 | Shift で別の文字 |
| `conic_macro` | `&conic_macro 番号` | 1 | 表2 | マクロ |
| `conic_sticky_key` | `&conic_sticky_key キー` | 1 | パラメーター `typing_sticky_release_ms` | ワンショット（ZMK の `&sk` と同じ。離すまでの時間だけパラメーター） |
| `conic_sticky_layer` | `&conic_sticky_layer レイヤー` | 1 | パラメーター `typing_sticky_release_ms` | ワンショットのレイヤー（ZMK の `&sl` と同じ。quick-release） |
| （コンボ） | — | — | 表1 | behavior ではない（listener） |

- 名前は練習の相手の仮の名前（`conic_mod_tap`・`conic_layer_tap`・`conic_macro`・`conic_tap_dance`・`conic_mod_morph`）に合わせた。`conic_aim_tap`・`conic_boost_tap` は練習の相手にまだ無い。
- 長押しの behavior は右手だけで動く（左手に送らない）ので、名前は 8 文字を越えてよい。
- ZMK の `&mt`・`&lt`（`mod_tap`・`layer_tap`）はそのまま残る（ZMK Studio の一覧に出る）。keymap は使っていない。両方を同時に割り当てると、2つの hold-tap が別々に「決まっていない間のキー」を預かるので、ZMK の物と conic の物を同じ打鍵の中で混ぜない方がよい（推測）。
- `hal_keymap.c` のキーの種類（オートマウスレイヤー用）は `layer_tap` をレイヤーのキーと見るが、`conic_layer_tap` は見ない（今は「文字など」になる）。**`hal_keymap.c` の担当の人へ**: `conic_layer_tap` もレイヤーのキーに入れてほしい。
- 引数の数: ZMK Studio がある版（`right`）は behavior の metadata から（`conic_macro` などは param1 = 0〜件数−1 の範囲を返す → 1）。`right_log` は metadata が無いので HAL の一覧は全部 2 になる（前からの決まり）。

## 表の項目の使い方

| 表 | 使う項目 | 使わない・決めた事 |
|---|---|---|
| 1 combo | flags（ENABLED・SLOW_RELEASE）・key_count・keys・binding・timeout_ms（0 = `typing_combo_timeout_ms`）・prior_idle_ms・layers（0 = 全部、ビット = レイヤーの id） | 同じキーを2回並べた物・範囲外のキー・空の binding の1件は使わない |
| 2 macro | wait_ms・tap_ms・steps（TAP・PRESS・RELEASE・WAIT・CALL） | 離した時に動く部分（ZMK の pause-for-release）は無い |
| 3 hold_tap | flavor・tapping_term_ms・quick_tap_ms・prior_idle_ms | — |
| 4 key_timing | tapping_term_ms（0 = 表3に従う）。キーの位置 = 番号 | — |
| 5 tap_dance | tap1〜3・term_ms（0 = `typing_tap_dance_term_ms`） | 数 = 最後の空でない binding まで。間の空は「何もしない」 |
| 6 mod_morph | flags（ENABLED・KEEP_MODS）・mods・normal・morphed | KEEP_MODS は1ビットなので「mods を全部残す」の意味にした（ZMK の keep-mods は mask） |

- パラメーター: `typing_combo_timeout_ms`・`typing_tap_dance_term_ms`・`typing_sticky_release_ms`（`&conic_sticky_key`・`&conic_sticky_layer` が押した時に読む。ZMK の `&sk`・`&sl` は devicetree の 1000ms のまま）を使う。`jisaku.keymap` に `&sk`・`&sl` は無いので置き換えは無い。
- 「長押しになるまで」の既定は typing のパラメーターに無い。表3の tapping_term_ms（既定 200）がそれに当たる。
- 長押しの型に表3の項目が無い物（retro-tap・hold-trigger-key-positions・hold-trigger-on-release・hold-while-undecided）は devicetree の定数のまま（keymap では使っていない）。
- 表3 の既定: #0（`&conic_mod_tap`）= balanced・200ms・quick-tap 150、#1（`&conic_layer_tap`）= tap-preferred・200ms・quick-tap 150（どちらも定義 `conic_link.json` の既定＝前の `&mt`・`&lt`）。#2（`&conic_aim_tap`・`&conic_boost_tap`）= hold-preferred・200ms・quick-tap 0・prior-idle 0 を板の既定に入れた（`scripts/board_defaults_to_c.py`）。理由: AIM・速くするは「押している間ずっと効かせる」物なので、200ms を待たずに別のキー（クリックなど）が押されたら長押しに決める hold-preferred にした。quick-tap は、続けて押した時も長押しとして使えるよう 0（#0 の 150 は文字の連打のため）。`typing-table-change` で、devicetree を balanced 400 にした `conic-hold-tap = <2>` の hold-tap が、表の hold-preferred 200 で動く事を確かめた。

## 写した元から変えた所（理由）

- **全部**: 押した時に表を読み、使う物（binding・時間・型）を押しているキーの側に写して持つ。離す時は写した物を離す。→ 押している間に表が変わっても、押した物と違う物を離したり、離し忘れたりしない。
- **長押し**: `config->tapping_term_ms` などを、押した時に読んだ `t` に変えた。核の準備ができる前（起動後 約 0.1 秒）は devicetree の値。
- **コンボ**: `combos[]` を表1から作る（キーの数の少ない順・同じ数なら表の番号順＝ZMK の並べ方と同じ）。レイヤーの判定は ZMK が「一番上の有効なレイヤーの index」をビットと比べるのを、index → id に直して比べる（並べ替えていなければ同じ）。コンボの behavior の position は `ZMK_VIRTUAL_KEY_POSITION_BEHAVIOR_INPUT_PROCESSOR(0, 32) + 表の番号`（ZMK の仮想の位置の後ろ）。
- **表が変わった時**: コンボは、待っているキー（コンボの残りを待っている間）があればコンボにせず普通のキーとして流し、作り直す。押しっぱなしのコンボは写した binding で離す。マクロは、動いているマクロ（CALL の先を含む）の1件が変わったら止め、そのマクロが押したままのキーを全部離す。長押し・2回押し・Shift で別の文字は、押した時に写すだけなので何もしない。
- **表が変わった事の知らせ**: `hal_device.c` の `conic_zmk_hal_table_changed()` が、核の準備ができていて system workqueue の上なら `conic_typing_table_changed()` を呼ぶ（`CONFIG_CONIC_TYPING` の時だけ）。前にあった「HAL を写して table_changed を差し替える」仕組み（`CONFIG_CONIC_TYPING_WRAP_TABLE_CHANGED`）は消した。
- **ワンショット**: ZMK の `behavior_sticky_key.c` から変えたのは、離すまでの時間を押した時にパラメーターから読んで押している物の側に持つ事だけ（核の準備ができる前は devicetree の 1000ms）。listener の名前は `conic_sticky_key`。
- **listener の名前**: `conic_hold_tap`・`conic_combo`・`conic_tap_dance`。大域の変数は static にした（ZMK の物と同時にリンクされるため）。

### マクロ（ZMK の behavior queue を使わない理由）

ZMK の `zmk_behavior_queue_add()` は押す・離すを1つずつ k_msgq に入れ、満杯の時はその1つを捨てる。押すが入って離すが捨てられるとキーが押しっぱなしになる。conic のマクロは:
- 起動の待ち行列はマクロ1つを1件（`CONFIG_CONIC_TYPING_MACRO_QUEUE` = 8）。満杯ならマクロを丸ごと捨てる（押す物が1つも出ないので、押しっぱなしにならない）。
- 手順は動きながら表から1つずつ読む（展開しない。CALL は2段まで）。
- マクロが押したキーを覚え（16 まで。越える PRESS は押さずに飛ばす）、止める時に全部離す。
- 時間は ZMK と同じ: TAP = 押す・tap_ms・離す・wait_ms、PRESS = 押す・wait_ms、RELEASE = 離す・wait_ms、WAIT = param1 ms。最初の手順はキーを押したその場で、残りは delayed work で（ZMK の `behavior_queue_process_next` と同じ）。
- `&conic_macro` のキーを離しても何もしない（ZMK の pause-for-release の無いマクロと同じ）。

## listener の順番

`right`・`right_log` の組み立ての後の検査（`build/<名前>/zephyr/conic_listener_order.txt`）:
`conic_keys` → `conic_hold_tap` → `conic_combo` → `conic_tap_dance` → `conic_activity` → `activity` → `behavior_hold_tap`（ZMK の `&mt`・`&lt` が Studio のために残る時）→ `keymap`。
ZMK の元の並び（hold_tap → combo → tap_dance → keymap）と同じ順。`activity` が conic の3つより後ろになった（ZMK では hold-tap の前）。activity は時刻を覚えるだけなので、預かったキーは出し直した時に数えられる（スリープの判定が最大で長押しの決まるまでの間だけ遅れる。害は無い見込み・推測）。
`keycode_state_changed` の順: `conic_hold_tap` → `conic_combo` → `conic_sticky_key` →（ZMK の hold_tap・sticky_key）→ caps_word → key_repeat → hid_listener。ZMK ではコンボが sticky_key などの後ろだったが、コンボのこの listener は「最後に打った時刻」を覚えて BUBBLE するだけなので、結果は変わらない（ソースで確認）。

## ZMK の特別なキーとの組み合わせ（ソースで確認）

- conic の behavior は、出す物を全部 `zmk_behavior_invoke_binding()` で ZMK の behavior（`&kp`・`&mo` など）に渡す。`&kp` が出す `zmk_keycode_state_changed` は、誰が呼んでも `zmk_keycode_state_changed_from_encoded(param1, 押す/離す, timestamp)` で作られるので、ZMK の hold-tap が出す物と同じ形。timestamp も同じ（長押しは押した時刻、マクロは k_uptime_get()）。
- ワンショット（`&sk`・`&sl`）は keycode のイベントを見て動くので、conic の長押し・コンボ・マクロが出したキーにも ZMK の時と同じに掛かる。Caps Word・キーリピートも keycode のイベントを見るだけなので同じ。
- 長押しが決まっていない間に来た修飾キーの keycode を預かる所（`keycode_state_changed_listener`）も写してある。

## テスト（`tests/`・GitHub Actions だけで動く）

| テスト | 確かめる事 |
|---|---|
| `typing-default-zmk` | ZMK の元の物（コンボ3つ・マクロ3つ・`&mt`・`&lt` を前の keymap と同じ設定で）で、ESC・DEL・LG(Z) のコンボ、コンボの時間切れ、`&mt` の tap・hold・balanced の割り込み、`&lt` の hold・tap、マクロ3つ |
| `typing-default-conic` | 同じ押し方を conic の物（板の既定の表・表3の既定）で。期待する記録は上と同じ。workflow の最後の手順が、2つの実際の記録（`keycode_events.log`）を diff で比べる |
| `typing-table-change` | `&conic_test N` で表を書き換えた後: 表4（キーごと 400ms）と表3（400ms）で同じ 300ms の長押しが tap に変わる・コンボの組み合わせと出す物が変わる・2回押し（1回 = A・2回 = B）・Shift で別の文字（C／Shift で D）・マクロの CALL（E → F → G、2段）。表3 #2 の板の既定（hold-preferred 200）・パラメーター `typing_sticky_release_ms` を 300 にするとワンショットの Shift が先に切れる |
| `typing-sticky-zmk`・`typing-sticky-conic` | ZMK の `&sk LSHFT`・`&sl 1` と conic の `&conic_sticky_key`・`&conic_sticky_layer` を同じ押し方で: ワンショットの Shift で大文字・1000ms で切れる・ワンショットのレイヤー（quick-release）。期待する記録は同じ。workflow が2つの記録も diff で比べる |
| `typing-change-while-held` | コンボを押したまま消す・Shift で別の文字を押したまま書き換える・長押しが hold に決まった後に表3を書き換える・マクロの PRESS の最中に書き換える → どれも押したキーが離れる |

- 8×8 の mock（position = 行×8＋列）にして、position の番号を `jisaku.keymap` と同じにした（板の既定のコンボの 14・15・16・20・21 がそのまま使える）。
- 期待する記録は `tests/gen_typing_tests.py` の中で手で書いた（理由はその横）。今の物を写して合わせた所は無い。
- kscan の mock の msec は「そのイベントの後に次まで待つ時間」（`kscan_mock.c` が、出したイベントの msec で次を予約する。最初のイベントの msec は最初の待ちにも使う）。スクリプトは「前の待ち」で書いて変換する。最初は「前の待ち」のまま置いていて、全部ずれてコンボが1つも出なかった（GitHub Actions 48490529829）。
- 結果（2026-12-10・GitHub Actions 48491777460）: `core-boot` と `typing-*` 6つが全部通り、ZMK と conic の記録の diff（2組）も同じ。`Build ZMK firmware`（48491778124）も通った。

## 組み立ての結果（2026-12-10・`CONIC_BUILD_ROOT=~/conic-fw/build-b`・全部 `-p`。ワンショットを足す前）

| 名前 | 結果 | UF2 | FLASH / RAM |
|---|---|---|---|
| right | 通った | 629,248 | 314,408 B / 122,170 B |
| right_log | 通った | 712,192 | 356,052 B / 108,188 B |
| left | 通った | 360,448 | 176 KB / 35,252 B（左手は typing を組み込まない） |

- conic の typing のファイルの大きさ（リンク前の .obj の合計）: コードと定数 約 8.0 KB・初期値つきの変数 179 B・bss 約 8.9 KB（コンボ 3.8 KB・長押し 2.7 KB・2回押し 1.5 KB・マクロ 0.4 KB など。ZMK の元の物と同じ大きさの預かり場所を持つため）。ZMK の combo.c（コンボ0件になる）とマクロの behavior は組み込まれなくなった。
- 警告: conic のファイルと `config/jisaku.keymap` からは 0。
- ワンショットを足した後（2026-12-10 の続き・`-p` なし）: right FLASH 315,728 B / RAM 122,890 B（UF2 631,808）、right_log 357,468 / 108,908（UF2 715,264）、left は変わらず。`typing_sticky_key.c` はコード 1.5 KB・bss 0.9 KB。conic のファイルからの警告は 0。
- `CONFIG_CONIC_TYPING_TEST=y` と test の node を足した組み立てで `typing_test.c` が警告なしで通る事を確かめた（Mac の right で。テスト自体は native_posix）。

## 実機で確かめる事（手順つき）

1. **今と同じ打ち心地**: 右手を書き込み、`jisaku.keymap` の今のコンボ（J K = ESC 〔位置 20・21〕、位置 15・16 = Delete、14・15 = Cmd+Z）・マクロ（数字・記号のレイヤーの `()`・`[]`・`""` と左へ）・`&mt`（左の親指の LGUI／英数）・`&lt`（親指のレイヤー）が前のファームと同じに動く。長押しの判定（200ms・balanced と tap-preferred）を前のファームと打ち比べる。
2. **2回出ない**: コンボで ESC が1回だけ出る（devicetree のコンボを止めたので）。マクロの `()` が1組だけ出る。
3. **アプリから変える**: Conic のアプリで表3 #0 の tapping_term_ms を 400 にして、左の親指の `&conic_mod_tap` を 300ms 押して離すと英数（tap）になる。表4 で1つのキーだけ時間を変えられる。
4. **コンボを変える**: 表1 に新しいコンボを書くと、すぐ効く。layers を1つのレイヤーだけにすると、そのレイヤーの時だけ効く。
5. **2回押し・Shift で別の文字・マクロ**: 表5・表6・表2 を書いて、keymap のキーに `&conic_tap_dance 0`・`&conic_mod_morph 0`・`&conic_macro 3` を割り当て（アプリの KM_SET）、動く。マクロの CALL が2段まで動く。
6. **押しっぱなしにならない**: コンボを押したままアプリでそのコンボを消す・長いマクロ（PRESS と WAIT）の最中にそのマクロを書き換える → キーが残らない（Mac のキーボードビューアで見る）。
7. **ワンショット・Caps Word**: `&conic_sticky_key LSHFT` を割り当て、アプリで `typing_sticky_release_ms` を変えると、押して離した後に Shift が切れるまでの時間が変わる。`&conic_sticky_key LSHFT` の後に `&conic_mod_tap` の tap・コンボの文字が大文字になる。Caps Word が conic のマクロの文字に掛かる。
8. **AIM の長押し**: `&conic_aim_tap 0 キー` を割り当て、長押しの間ポインターが遅くなり、短く押すとキーが出る。
9. **ZMK Studio**: 一覧に `Conic mod-tap` などが出て、引数の数が合う（`conic_macro` は1つ）。

---

# ロック・保存の版・つなぐ側の見直し（2026-12-10）

計算部分のロック（`conic/README.md`「ロック」）と保存の版（`CONIC_STORAGE_VERSION`・定義のハッシュ 0x9BC08063）に、ZMK の側を合わせた。

## 変えた事
- **保存の版の鍵**: `core_glue.c` の `key_name` が `CONIC_STORAGE_KEY_VERSION` を `conic/ver` にし、起動の読み込みが `ver` を `conic_storage_put()` に渡す（名前から鍵への変換は `parse_key`・`conic_zmk_storage_put_named()` にまとめた）。`l_sleep`（左手の眠りの時間）と知らない名前は飛ばす。
- **ロック = ZMK Studio のロック**（`src/lock.c`）: `is_unlocked` = `zmk_studio_core_get_lock_state()`、`lock_touch` = `zmk_studio_core_reschedule_lock_timeout()`、`zmk_studio_core_lock_state_changed` で `conic_on_lock_changed()`（Studio の RPC の thread から来る事があるので、印を付けて system workqueue で呼ぶ）。右手は `CONFIG_ZMK_STUDIO_LOCKING=y`（ZMK の既定のまま: 600 秒何も来なければ閉じる・Studio の接続が切れたら閉じる）。Conic の命令でも 600 秒が延びる。
  - `security_lock` = 0: 起動の時・何かが閉じた時（時間切れ・切断・ポートが閉じた）に `zmk_studio_core_unlock()` で Studio も開けたままにする（値が 0 に変わった時には開けない形に変えた＝下の「ロックのすり抜けを塞ぐ」）。
  - ZMK Studio が無い版（`right_log`・Studio を入れない native のテスト）は `is_unlocked` を NULL のまま: 計算部分は全部「外れている」扱い。
- **ロックを外すキー**: 始めは「F キーと Bluetooth」のレイヤーの右手2段目 `&out OUT_BLE` の右隣に置いた。今の場所は下の「ロックのすり抜けを塞ぐ」。`&studio_unlock` は locality を指定していない（＝ `BEHAVIOR_LOCALITY_CENTRAL`・ソースで確認）ので、左手の基板のキーに置いても右手（central）で動く。`right_log` には Studio が無いので、このキーは何もしない。
- **binding_validate** = `zmk_behavior_validate_binding()`（ZMK Studio の割り当ての書き込みと同じ検査）。behavior が無い時は NOT_FOUND、引数が合わない時は OUT_OF_RANGE。parameter metadata を持たない behavior（`&conic_sl`・`&conic_enc`）は検査できないので通す。
- **ポートが閉じた時**: `link_uart.c` が 1 秒ごとに DTR を見て、高 → 低で `conic_link_closed()` と `zmk_studio_core_lock()`（Studio の「切れたら閉じる」と同じ向き）。使われていなかった `conic_link_send()` と `CONFIG_CONIC_LINK_TX_TIMEOUT_MS` を消した。
- **マクロ**: 一番外のマクロが終わったら、押したまま残った物を全部離す（ZMK のマクロは `&macro_press` だけで終えると押したまま残る。conic はわざと残さない）。1回の `run()` で進める手順は 32 まで（越えたら 1 tick 譲る）。WAIT は `CONIC_MACRO_WAIT_MAX_MS`（10 秒）で切る。CALL の先は param1 の 32 ビット全部で 32 未満か見る（前の `MIN(param1, 0xFF)` でも越えた物は通らなかったが、検査と同じ書き方にした）。
- **呼び合いの深さ**: 打鍵の behavior が binding を呼ぶ所を全部 `conic_typing_invoke()` にし、4 段（`CONIC_TYPING_NEST_MAX`）を越える呼び出しはしない（表の中で Shift で別の文字 → 2回押し → Shift で別の文字… と輪になっても、スタックを使い切らない）。
- **数え直し**: event の待ち行列が満杯で「離す」が落ちた時、クリックのキー（`mouse_held`）を `conic_keys.c` が見ている押したままの数から、AIM・速くするを `behavior_pointer_mod.c` が数えている数から、数え直す。
- **スティックのキー**: `conic_zmk_pointing_release_keys()` の後に `conic_stick_keys_forget()`（レイヤーの変わり目で、倒したままの向きが新しいレイヤーで押し直される）。
- **再起動**: 左手（LEFT・BOTH）は命令を受けたその場で左手に送り、送れなければ右手を落とさず PERIPHERAL_UNREACHABLE を返す。BOTH の右手は 300ms 後。
- **左手の眠りの時間**: 起動の時に左手がもうつながっていても、最初の 1 秒の見回りで「つながった」と見て1度送る（前は送らなかった）。
- **左手の `conic/l_sleep`**: 計算部分の「保存」（SAVE）の外で、左手が受けた時に settings に書く（5 秒止まったら1度の今の作りのまま）。SAVE・DISCARD・出荷時に戻すの対象ではない。
- `hal_keymap.c` の `behavior_info` は、欠番（使われていない local id）に「失敗」を返す形にはしていない（下の「残した事」）。

## 残した事（計算部分の側の事情）
- `behavior_info` で欠番に失敗を返すと、計算部分の KM_BEHAVIORS（`dispatch.c` の `op_km_behaviors`）が1つ目の欠番で命令ごと失敗を返す（`if (rc < 0) return conic_hal_status(rc);`）。ZMK の local id は 1 から始まるので、0 番がいつも欠番になり、KM_BEHAVIORS が使えなくなる。そのため欠番には今まで通り名前が空・引数 0 の答えを返す。欠番の id を表や KM_SET に書いても `binding_validate` が NOT_FOUND で止める。計算部分の `op_km_behaviors` が欠番を飛ばすようになったら、失敗を返す形に変えられる。

## スタックの使い方を見る（記録用の右手の版）
`build.yaml` の `jisaku_right_usb_logging` に `CONFIG_THREAD_ANALYZER`（60 秒ごと・ログに出す）を入れた。手元では
`CONIC_BUILD_ROOT=~/conic-fw/build-b ~/conic-fw/build.sh right_log -- -DCONFIG_THREAD_ANALYZER=y -DCONFIG_THREAD_ANALYZER_AUTO=y -DCONFIG_THREAD_ANALYZER_AUTO_INTERVAL=60 -DCONFIG_THREAD_ANALYZER_USE_LOG=y -DCONFIG_THREAD_NAME=y`。
1. 書き込んで USB でつなぎ、`ls /dev/cu.usbmodem*` の記録の口を `screen` などで開く。
2. マクロ（長い物・CALL 2段）・コンボ・長押し・トラックパッドを1分ほど使う。
3. 60 秒ごとに出る `sysworkq` の行の `unused` が 256 バイトより大きいか見る（小さければ `CONFIG_SYSTEM_WORKQUEUE_STACK_SIZE` を上げる）。

## テスト（GitHub Actions）
| テスト | 確かめる事 |
|---|---|
| `conic-storage-version` | 起動の読み込みと同じ名前で入れる: `ver` が今の版なら `p/201` を読む。違う版なら何も読まず既定に戻り、STATUS の「起動の時に捨てた保存がある」が立つ |
| `conic-lock` | ロック中は KM_SET・TABLE_SET・REBOOT が LOCKED で何も変わらない → `&studio_unlock` で通る（割り当てとコンボが変わる）→ ポートが閉じると閉じる → `security_lock` = 0 で通り、ポートが閉じても開いたまま → 1 に戻して閉じると LOCKED |
| `conic-keys-combo-click` | クリックのキーを含むコンボが成り立たず出し直された後、全部離すと `mouse_held` が 0 |

`&conic_test` の答えはキーで出す（O = OK／正しい、L = LOCKED、N = それ以外）。native のテストでは SAVE が書けない（`CONFIG_SETTINGS_NONE`）ので、`conic/ver` を書く所（`key_name`）は組み立てでしか確かめていない。

## 実機で確かめる事
1. **ロック**: 右手を書き込み、Conic のアプリで割り当てを変える → LOCKED（アプリにロックの知らせが出る）。F キーと Bluetooth のレイヤーで `&studio_unlock`（場所は下の節）を押す → 変えられる。10 分何もしない・アプリを閉じる（ポートが閉じる）・ZMK Studio の接続を切る → また LOCKED。
2. **ZMK Studio**: 同じキーで ZMK Studio のロックも外れる。Conic の命令を送っている間は 10 分たっても閉じない。
3. **security_lock = 0**: アプリで 0 にして保存 → 再起動しても、ZMK Studio もロックなしで使える。1 に戻すと次に閉じた時から効く。
4. **保存の版**: SAVE が OK を返し（前は STORAGE の見込み）、再起動後も値が残る。
5. **ポートを閉じた時**: 知らせ（TELEMETRY）を流している時にアプリを閉じ、開き直すと前の知らせが流れてこない。
6. **再起動**: 左手の電源を切った状態で「両手を再起動」→ 失敗が返り、右手は落ちない。
7. **左手の眠りの時間**: 両手をつないだまま右手だけ再起動 → 左手が眠りの時間を受け取る（記録用の版のログ）。
8. **クリックのキーを含むコンボ**: 割り当てたコンボを途中で崩しても、オートマウスレイヤーが時間で戻る。
9. **スタック**: 上の「スタックの使い方を見る」。

---

# ロックのすり抜けを塞ぐ（2026-12-10・2回目）

別の担当の見直しで見つかった道を、計算部分（`6344197`・定義のハッシュ 0xB3581D34）と合わせて塞いだ。計算部分の決まりは `conic/README.md`「ロック」。

## 変えた事
- **HELLO で閉じる**: HAL の `lock_close` = `zmk_studio_core_lock()`（`src/lock.c`）。計算部分は `security_lock` = 1 の時だけ、HELLO を受けると呼ぶ。新しくつないだアプリは必ず HELLO を送るので、これが閉じる主な道になる。
- **0 → 1 ですぐ閉じる**: `security_lock` が 1 になった通知で、その場で `zmk_studio_core_lock()`（前は次にポートが閉じるか時間切れまで開いたままだった）。
- **0 の通知では開けない**: `security_lock` = 0 の通知（`conic_zmk_lock_param_changed(0)`）では ZMK Studio を開けない。開いていればそのまま、閉じていれば閉じたまま（ロック中の DISCARD で開かないように。計算部分もロック中の DISCARD ではこの値を戻さない＝二重の守り）。例外は起動の時だけ: 保存した値が 0 なら起動の時に開ける。0 のまま何かが閉じた時（時間切れ・切断・ポート）に開け直すのは前のまま。
- **`security_lock` 以外のロックの下のパラメーター**（`conic_param_needs_unlock()`: trackball・trackpad・stick の mode、trackball・trackpad の am_layer）: ZMK につなぐ側でこれらを特別に扱っている所は無い（`hal_device.c` の `param_changed` が特別に扱うのは `security_lock` だけ）。ロック中に変えさせないのは計算部分が受け持つ。
- **`&studio_unlock` が無い割り当て**: 全部のレイヤーの全部の位置を見て、どこにも無ければロックを使わない（`is_unlocked` がいつも「外れている」を返す・`security_lock` の値は変えない・ZMK Studio のロックには触らない）。見る時: 起動の時（保存の読み込みの後）、conic の KM_SET・DISCARD・レイヤーの並べ替え・足す・消す・出荷時に戻すの後、ZMK Studio のロックの状態が変わった時（Studio での割り当ての変更はロックが開いている間にしか起きないので、閉じた時に見直せる）、HELLO の時。無い／また有る、に変わった時はログに `conic lock: no &studio_unlock in the keymap, the lock is not used`（WRN）／`... the lock is used again`（INF）を出し、STATUS の flags（ロック中）も変わる。
  - その時は、アプリの『設定を全部消して入れ直す』で抜ける（出荷時の割り当てには `&studio_unlock` がある）。
  - 押せる場所にあるか（そのレイヤーへ行けるか）は見ない。
- **ロックを外すキーの場所**: 「F キーと Bluetooth」のレイヤーの右手3段目の2つ目（位置 33・基本のレイヤーでは G）。真上（位置 19）が `&out OUT_USB`、左右（位置 32・34）は `&trans`。前の場所（右手2段目の `&out OUT_BLE` の右隣・位置 21）は `&trans` に戻した。`conic/sim/gen/keymap_default.c` を `make keymap` で作り直した。
- **呼び合いの深さ**: 4 段を越えて断った「押す」を覚えておき（8 件まで）、同じ behavior・引数・位置の「離す」が来たら、どの深さでも通さず忘れる（断った押す の離すだけが通る事を無くす）。9 件目からは古い物から忘れ、その離すは前のまま通る（離すだけなので、押したまま残る事は無い）。「離す」が 4 段を越えた所で来た時は前のまま断る。
- **DTR の見回り**: そのまま（1 秒ごと）。**1 秒より短い開け閉めは見逃す**。HELLO で閉じるので、見逃しても次のアプリは閉じた状態から始まる。
- **記録用の右手の版（`right_log`）**: 記録用の版はロックなし。普段使いに入れない。Studio とロックを入れて組み立ててみると収まる（`build.sh right_log -S studio-rpc-usb-uart -- -DCONFIG_ZMK_STUDIO=y`: FLASH 399,632 B／692 KB・RAM 135,706 B／256 KB・UF2 799,744 B）が、USB の CDC ACM の口が 3 つ（記録・ZMK Studio・Conic Link）になり、2026-11-30 に「ZMK Studio は USB の口を取り合う」として切った事情を実機で確かめていないので、入れていない。そのため `&studio_unlock` が無い時のログ（上）は、今の組み立てでは実機で見られない（Studio の入った版は記録を出さない）。STATUS に出すには計算部分に印を足す必要がある。

---

# Bluetooth の通信路（2026-12-10）

Conic Link を Bluetooth（GATT）でも運ぶ。計算部分（`6f6e9ff`）が通信路 2 本（`CONIC_LINK_USB` 0・`CONIC_LINK_BLE` 1）に対応したので、ZMK の側に GATT のサービスを足した（`src/link_ble.c`・`src/link_ble_queue.c`）。ZMK を fork せずに足せる（`BT_GATT_SERVICE_DEFINE` は Zephyr の静的なサービスの一覧に入る。組み立てた `zmk.elf` で、`conic_ble_svc` が ZMK Studio の `rpc_interface` と同じ一覧の中にある事を見た）。

## 形（Swift の側と同じ）
- サービス `A05F0000-E4E1-45ED-9AF1-A5C0B9FBDCCA`。広告には載せない（Mac は、つながっているキーボードの GATT から探す）。
- 受け口 `A05F0001-…`（アプリ → キーボード）: Write Without Response と Write。`BT_GATT_PERM_WRITE_ENCRYPT`（暗号化した接続だけ）。
- 送り口 `A05F0002-…`（キーボード → アプリ）: Notify。CCC の読み書きは `READ_ENCRYPT | WRITE_ENCRYPT`。権限の強さは ZMK Studio の GATT と同じ（`AUTHEN` にすると、数字の確かめの無いペアリングの Mac では使えない）。
- 中身は USB と同じバイトの流れ（COBS + 0x00 の枠を、好きな所で細切れにして運ぶ）。
- 右手だけ（`CONFIG_CONIC_LINK_BLE` は `CONIC_CENTRAL && CONIC_CORE && ZMK_BLE` の時だけ・既定 y）。左手には無い。

## 流れとスレッド
- **受け**: Bluetooth の受けのスレッドの `write_rx()` は、書き込みを丸ごと受けのリングバッファ（`CONFIG_CONIC_LINK_BLE_RX_BUF_SIZE`・1024）に入れて conic の main work を起こすだけ。入りきらない時はその書き込みを丸ごと捨て（半分だけ入れると枠が崩れる）、数えて WRN を出す。Write（返事あり）には「資源が足りない」を返す。計算部分はここでは呼ばない。
- system workqueue の main work が `conic_rx_from(core, CONIC_LINK_BLE, …)` に渡す（USB の分は `conic_rx_from(…, CONIC_LINK_USB, …)` に書き換えた。中身は前と同じ）。
- **送り**: HAL の `tx_link` が USB（前からの `conic_link_send_frame`）と Bluetooth に分ける。`tx_link` は Bluetooth の通信路がある時だけ入れる（HELLO の caps の `LINK_BLE` はその時だけ立つ）。Bluetooth は、枠を丸ごと送りの待ち行列（`CONFIG_CONIC_LINK_BLE_TX_BUF_SIZE`・2048）に入れるか、入らなければ捨てる（計算部分の送り直しがある・WRN は1秒に1回）。購読している相手が無い時も捨てる。
- 送りのスレッド `conic_ble_tx`（スタック 1024・優先度 10）が、`bt_gatt_get_mtu(conn) - 3` 以下（今の設定では最大 62 バイト。`CONFIG_BT_L2CAP_TX_MTU` = 65 は ZMK Studio の BLE と同じで、変えていない）に切って、順番どおりに Notify する。切った物は送れるまで待ち行列から外さない（送れなかった物を同じ所から送り直すので順番が崩れない）。
  - Bluetooth の中で待っている Notify は 2 つまで（HID の報告が送りの置き場を使えるように）。送り終わりの知らせが来なくても 500ms で先へ進む。
  - `-ENOMEM`／`-ENOBUFS` の時は、このスレッドだけが 10ms 待って同じ物を送り直す（200 回＝約2秒続いたら待ち行列を全部捨てる）。Bluetooth のスレッドや system workqueue は止めない。ほかの失敗は待ち行列を捨てる。
  - 待ち行列を空にした後に、前に切った物で新しい中身を消さない（世代の番号で見分ける）。
- 細切れ・待ち行列の所（`link_ble_queue.c`）は Bluetooth に触らないので、native のテスト `conic-link-ble-queue` で確かめる（丸ごと入る／入らない・順番・MTU - 3・送れなかった物をもう一度）。Bluetooth の部分は組み立てが通る事と読んで確かめた事だけ。

## 相手は1つ（購読している相手）
- 「購読している相手」= 最後に CCC で Notify を入にした接続。ペアリング済みの Mac は CCC が書き込み無しで戻るので、Notify が入っている接続から最初の書き込みが来た時も、その接続を相手にする。
- 相手以外の接続からの書き込みは断る（Notify が入っていなければ CCC の設定が不適切、の誤りを返す）。Notify も相手にだけ送る（CCC の `cfg_match` と `bt_gatt_notify_cb` の接続の指定）。つなぎ先を切り替えた直後に接続が2つあっても、別の相手へ知らせが流れず、2つのアプリの書き込みが1つの流れに混ざらない。
- 右手が central の接続（左手との接続）からの書き込み・CCC は断り、送りもしない。
- 相手が変わる時は、送りの待ち行列を捨てる（前の相手宛ての物を新しい相手に送らない）。

## 閉じる合図とロック
- 相手が Notify を切にした時・切れた時・別の接続が相手になった時に `conic_link_closed_on(core, CONIC_LINK_BLE)`（system workqueue で）。
- 計算部分の `conic_link_closed_on` は、その通信路の読みかけの枠・送り直しの覚え・（今の相手なら）知らせの印を消すだけで、ロックは閉じない（`dispatch.c` を読んだ）。USB と同じく、ZMK の側で `zmk_studio_core_lock()` も呼ぶ（`lock.c`）。Bluetooth でつないでロックを外し、アプリが切れた後に、ロックが開いたまま残らない。
- ロックは通信路によらず1つ。どちらの通信路が閉じても閉じる（USB でつないでいるアプリがあっても、Bluetooth の相手が切れればロックは閉じる）。
- `security_lock` = 0 なら、閉じた後に前と同じく開け直す。

## 打鍵の遅れ・電池
- ZMK Studio の BLE と同じく、Notify が入の間は peripheral latency を `CONFIG_CONIC_LINK_BLE_PREF_LATENCY`（10）に下げるよう頼み（`bt_conn_le_param_update`・接続の間隔は `CONFIG_BT_PERIPHERAL_PREF_MIN_INT`／`MAX_INT` のまま）、切になったら `CONFIG_BT_PERIPHERAL_PREF_LATENCY`（30）に戻す。アプリへの返事は速くなるが、つないでいる間は電池が減りやすい（Mac が受け入れるかは Mac 次第）。
- 送りのスレッドは Bluetooth の送りの置き場を 2 つまでしか使わない（キーマップ全部の読み込みのような大きな送りで、HID の報告が待たされないように）。

## 記録用の版（right_log）
- Bluetooth の通信路は入れる（既定のまま）。Bluetooth の通信路の記録を実機で見られるのはこの版だけなので。
- この版にはロックが無い（ZMK Studio が無い）。計算部分の直し（Bluetooth からの書き換えは、ロックが働いている時だけ受ける）が入った後は、この版では Bluetooth からロックの下の物（キーの割り当て・表・再起動・つなぎ先など）は書けない。読む命令と、普通のパラメーター（速さなど）を変える事は通る。USB からはロック無しで全部通る。
- 「記録用の版はロックなし。普段使いに入れない」はそのまま。

## 大きさ（Mac・`build-b`）
- right: FLASH 319,556 → 322,252 B（+2,696）・RAM 123,722 → 129,026 B（+5,304: 受け 1024・送り 2048・スレッドのスタック 1024 ほか）。
- right_log: FLASH 366,168 B・RAM 117,332 B。left・reset・reset_right・left_log は変わらない。

## アプリの側に頼む事
- 書く前に送り口（`A05F0002`）の Notify を入にする（入っていない接続の書き込みは断る）。
- 1回の書き込みは受けのバッファ（1024）より小さく（ATT MTU - 3 で切れば必ず小さい）。Write Without Response を続けて送る時も、1つの頼みの返事を待ってから次の頼みを送る（受けのバッファが溢れると、その書き込みは丸ごと捨てられる）。

## 実機で確かめる事（Bluetooth は全部まだ）
1. Mac が、つながっているキーボードの GATT からサービスを見つける（広告には無い）。キーボードを書き換えた後、ペアリング済みの Mac が古い GATT の覚えのまま見つけられない時は、Bluetooth の接続をし直す（GATT の作り直しの知らせ `CONFIG_BT_GATT_SERVICE_CHANGED` が効くかも見る）。
2. 暗号化していない接続（ペアリングしていない）では、書き込みと CCC が断られる。
3. 大きな読み込み（キーマップ全部・KM_GET を全部）が崩れずに届く。
4. Bluetooth でつないだまま打って、遅れが出ない（大きな読み込みの最中も）。
5. 電池の減り（アプリを開いている間・閉じた後に latency が戻るか）。
6. つなぎ先を切り替えた時: 前の Mac へ知らせが流れない・新しい Mac で HELLO から始められる・ロックが閉じる。
7. USB と Bluetooth を同時につないだ時: 返事はそれぞれの通信路へ、知らせは最後に HELLO を送った方だけへ。片方を閉じるとロックが閉じる。
8. ロックを外してからアプリを閉じる（Notify 切・切断）→ 次につないだ時 LOCKED。

## ロックの見直し（2026-12-10・6回目）
- **Bluetooth の相手が入れ替わった時は、その場で閉じる**: 相手が変わる時（別の接続が相手になる・Notify 切・切断）、Bluetooth の受けのスレッドの上で、その場で `zmk_studio_core_lock()` を呼ぶ（`conic_zmk_lock_close_now()`）。ZMK Studio も同じ関数を自分の RPC のスレッド（`rpc.c` の `refresh_selected_transport`）と system workqueue（時間切れ）から呼んでいる。この時に動く物は、conic の listener（印を付けるだけ）と、ZMK Studio の知らせの組み立て（Studio の送りの mutex を、返事を組み立てる短い間だけ待つ）だけ。
- **入れ替わりの切れ目**: 相手を変える処理と、受けたバイトを受けのリングバッファに入れる処理は、同じ Bluetooth の受けのスレッドで動く。相手を変える時に「ここまでが前の相手のバイト」の位置（`rx_cut`）と番号（`rx_cut_gen`）を記す。新しい相手の最初の書き込みは、その後に入る。
  - system workqueue は、番号が変わっていたら、その位置まで（前の相手のまだ読んでいないバイト）を捨て、計算部分の Bluetooth の通信路を閉じ（読みかけの枠・送り直しの覚え）、それから新しい相手のバイトを読む。読む途中で番号が変わったら、取った分を読まずに先に切れ目を扱う。
  - 切れ目から、system workqueue がそれを扱い終わるまでの間に計算部分が Bluetooth に送る物（前の相手の頼みの返事・知らせ）は捨てる（送りの待ち行列の mutex の中で番号を見るので、入れ替わりと送りが重なっても前の相手宛ての物が新しい相手に行かない）。
- **閉じる処理を、受けたバイトより先に**: conic の main work は、受けたバイトを計算部分に渡す前に、閉じる処理（`conic_zmk_lock_on_sysq`）を走らせる（後にも走る）。USB のポートが閉じた直後に届いたバイトも、必ずロック中として扱われる（テスト `conic-lock` の最後: ポートが閉じた直後の KM_SET が LOCKED）。
- **30 分で必ず閉じる**: ZMK Studio の 10 分の時計は、Studio の口への頼みが来る度に延びる（ロックの状態を聞くだけでも）。ロックが外れた時刻から `CONFIG_CONIC_LOCK_MAX_UNLOCKED_S`（既定 1800 秒）たったら、間に何が来ても `zmk_studio_core_lock()` を呼ぶ（`lock.c`。ZMK 本体は変えていない）。`security_lock` = 0 なら前と同じく開け直す。テスト `conic-lock-max-unlocked` は 3 秒で確かめる。
- **レイヤーの並びの写し**（`conic_on_layer_order_changed`）: 頼みのバイトが来た時だけ作り直す（Bluetooth の分も、受けたバイトがある時だけにした。前はキーを押す度に走っていた）。頼みの度に作り直すのはそのまま: ZMK Studio がレイヤーを並べ替えても知らせのイベントが無いので、頼みを読む前に作り直さないと、Studio の変更の後の最初の頼みが古い並びで答える。知らせを流している間の 1 秒ごとの作り直しもそのまま。

### 実機で確かめる事（追加）
9. Bluetooth の相手が入れ替わった直後の書き込みが LOCKED（1台目の Mac でロックを外す → 2台目の Mac へつなぎ先を切り替え、2台目のアプリで割り当てを変える → LOCKED）。1台目の頼みの返事が2台目に届かない。
10. 30 分で必ず閉じる: ロックを外し、ZMK Studio を開いたまま（または Conic のアプリで命令を送り続けて）30 分 → LOCKED。
