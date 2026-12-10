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
- 今の keymap には ZMK の combo が3つあり、combo.c は確定しなかった2つ目以降のキーを `ZMK_EVENT_RAISE`（先頭から）で出し直す（`combo.c:274`）。その時 conic は同じ押下を2回見る。conic のコンボに置き換えて devicetree の `combos` を消せば起きない。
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
