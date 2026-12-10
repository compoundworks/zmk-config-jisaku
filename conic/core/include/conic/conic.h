/*
 * conic core — 「設定をその場で変える」仕組みの芯。
 *
 * ZMK にも Zephyr にも頼らない C11。libc は stdint/stdbool/stddef/string だけ。malloc・stdio・libm・浮動小数点は使わない。
 * キーボード本体に頼る事は conic_hal（関数ポインターの並び）として外に出す。芯は HAL を呼ぶだけ。
 * HAL の関数は NULL でもよい。NULL の機能は「この版には無い機能」（status 7）を返す。
 *
 * 使い方（ZMK につなぐ人向け）:
 *   static conic_core core;
 *   conic_init(&core, &hal, &board_defaults);   既定の値を入れ、hal.storage_read があれば保存した値を読む
 *   conic_rx_from(&core, link, bytes, len);     USB（CONIC_LINK_USB）／GATT（CONIC_LINK_BLE）から来たバイト
 *   conic_pointing_input(&core, dev, dx, dy, now, layer_state, &out);   入力機器の動き
 *   conic_stick_input(...)・conic_encoder_input(...)・conic_on_key(...)
 *   conic_tick(&core, now, &tick_out);          10ms ごと（conic_next_tick_ms が 0 なら止めてよい）
 * 1つの conic_core は1つのスレッドから呼ぶ（中で鍵は掛けない）。
 */
#ifndef CONIC_CONIC_H
#define CONIC_CONIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "conic_schema.h"
#include "conic/frame.h"

#define CONIC_FW_MAJOR 0
#define CONIC_FW_MINOR 1
#define CONIC_FW_PATCH 0

/* ---------------------------------------------------------------- 型 */

typedef struct {
    uint16_t behavior; /* KM_BEHAVIORS の id。CONIC_BEHAVIOR_NONE = 空 */
    uint32_t param1;
    uint32_t param2;
} conic_binding;

typedef struct {
    uint16_t id;
    uint8_t param_count;
    const char *name; /* 名前（UTF-8・NUL で終わる）。ファームウェアを更新しても変えない */
} conic_behavior_info;

typedef struct {
    uint8_t id;
    const char *name;
    uint8_t name_len;
} conic_layer_info;

typedef struct {
    bool usb_connected;
    bool ble_connected;
    bool left_connected;
    uint8_t output;        /* CONIC_OUTPUT_* */
    uint8_t bt_profile;
    uint8_t battery_right; /* 0..100・255 = 分からない */
    uint8_t battery_left;
} conic_device_status;

typedef struct {
    bool connected;
    bool bonded;
    uint8_t addr[6];
} conic_bt_info;

/* 保存の鍵（storage_write の key） */
#define CONIC_STORAGE_KEY_PARAM(id) (0x01000000u | (uint32_t)(id))
#define CONIC_STORAGE_KEY_TABLE(table, index) (0x02000000u | ((uint32_t)(table) << 16) | (uint32_t)(index))
#define CONIC_STORAGE_KEY_KIND(key) ((key) >> 24)
/* 保存の形の版（中身 = CONIC_STORAGE_VERSION の u16）。ZMK の settings では "conic/ver" にする */
#define CONIC_STORAGE_KEY_VERSION 0x04000000u

/* ---------------------------------------------------------------- HAL（ZMK につなぐ人が実装する） */

typedef struct conic_hal {
    void *ctx;
    uint32_t caps; /* 機能の印（CONIC_CAP_*）。HELLO で答える */

    /* 送る・時刻 */
    void (*tx)(void *ctx, const uint8_t *data, size_t len);            /* 枠のバイトを送り出す（必須） */
    uint32_t (*now_ms)(void *ctx);                                       /* 起動からの ms（必須） */

    /* 保存（パラメーターは番号ごと・表は1件ごとに呼ぶ） */
    int (*storage_read)(void *ctx, uint32_t key, uint8_t *buf, size_t cap); /* 読んだ長さ・無ければ負 */
    int (*storage_write)(void *ctx, uint32_t key, const uint8_t *data, size_t len); /* 0 = OK */
    int (*storage_delete)(void *ctx, uint32_t key);                      /* 0 = OK（無くても 0） */

    /* 割り当て（ZMK の keymap に頼る。保存・捨てるも keymap の側で行う） */
    int (*behavior_count)(void *ctx);
    int (*behavior_info)(void *ctx, uint16_t index, conic_behavior_info *out);
    /* layer はレイヤーの id（ZMK の zmk_keymap_get/set_layer_binding_at_idx と同じ・並べ替えても変わらない番号） */
    int (*km_get)(void *ctx, uint8_t layer, uint8_t position, conic_binding *out);
    int (*km_set)(void *ctx, uint8_t layer, uint8_t position, const conic_binding *b);
    /* ここから下の index は並び順（0 = 一番下。上のレイヤーが勝つ）。layer_info が index → id を返す */
    int (*layer_count)(void *ctx);
    int (*layer_info)(void *ctx, uint8_t index, conic_layer_info *out);
    int (*layer_set_name)(void *ctx, uint8_t index, const char *name, size_t len);
    int (*layer_move)(void *ctx, uint8_t from, uint8_t to);
    int (*layer_add)(void *ctx);                    /* 新しいレイヤーの位置・負 = 失敗 */
    int (*layer_remove)(void *ctx, uint8_t index);
    int (*km_save)(void *ctx);
    int (*km_discard)(void *ctx);
    bool (*km_has_unsaved)(void *ctx);
    int (*km_factory_reset)(void *ctx);

    /* レイヤーの状態（ビットも引数もレイヤーの id） */
    uint32_t (*layer_state)(void *ctx);
    void (*layer_activate)(void *ctx, uint8_t layer);
    void (*layer_deactivate)(void *ctx, uint8_t layer);

    /* 本体 */
    void (*device_status)(void *ctx, conic_device_status *out);
    int (*reboot)(void *ctx, uint8_t target, uint8_t mode); /* 返事を送り終えてから行うよう、少し遅らせて予約する */
    int (*bt_select)(void *ctx, uint8_t profile);
    int (*bt_clear)(void *ctx, uint8_t profile);            /* 0xFF = 全部 */
    int (*bt_info)(void *ctx, uint8_t profile, conic_bt_info *out);
    int (*output_select)(void *ctx, uint8_t output);

    /* 変わった事の知らせ（ZMK の側で効かせる: CPI・スリープの時間・表の中身など） */
    void (*param_changed)(void *ctx, uint16_t id, int32_t value);
    void (*table_changed)(void *ctx, uint8_t table, uint16_t index);

    /* ここから下は後から足した物（並びの最後に足す） */
    /* 機器ごとの番号 8 バイト（nRF52840 なら FICR の DEVICEID）。HELLO で答える。NULL なら全部 0 */
    int (*device_uid)(void *ctx, uint8_t out[8]);

    /* ロック（キーボードの上で人がロックを外した事を確かめる歯止め。ZMK Studio の &studio_unlock と同じ物）。
     * どれも NULL なら「いつも外れている」「何もしない」「検査なし」 */
    bool (*is_unlocked)(void *ctx);                             /* ロックが外れているか */
    void (*lock_touch)(void *ctx);                              /* 外れている間に命令を受けるたびに呼ぶ（自動で閉じるまでを延ばす） */
    int (*binding_validate)(void *ctx, const conic_binding *b); /* 0 = よい。表と KM_SET の binding を通す */
    void (*lock_close)(void *ctx);                              /* ロックを閉じる（HELLO を受けた時に呼ぶ。NULL = 何もしない） */
    /* 通信路を選んで送る（link = CONIC_LINK_USB／CONIC_LINK_BLE）。あればこちらを使い、tx は使わない。
     * NULL なら USB の分だけ tx で送り、Bluetooth の分は捨てる（この時 HELLO の LINK_BLE の印は立たない） */
    void (*tx_link)(void *ctx, uint8_t link, const uint8_t *data, size_t len);
} conic_hal;

/* HAL の関数が返す負の値は -CONIC_ST_*（例: -CONIC_ST_PERIPHERAL_UNREACHABLE）。それ以外の負は INTERNAL にする。 */

/* 板（キーボード）ごとの既定の表の中身（コンボ・マクロなど behavior の番号が要る物） */
typedef struct {
    uint8_t table;
    uint16_t index;
    uint16_t len;
    const uint8_t *data;
} conic_table_init;

typedef struct {
    const conic_table_init *tables;
    size_t table_count;
} conic_board_defaults;

/* ---------------------------------------------------------------- ポインティング */

#define CONIC_DEV_TRACKBALL CONIC_POINTER_DEVICE_TRACKBALL
#define CONIC_DEV_TRACKPAD CONIC_POINTER_DEVICE_TRACKPAD
#define CONIC_DEV_STICK CONIC_POINTER_DEVICE_STICK
#define CONIC_DIR_NONE 0xFF
#define CONIC_OUT_MAX_KEYS 8

/* 向き: 0 上・1 右上・2 右・3 右下・4 下・5 左下・6 左・7 左上 */
typedef struct {
    uint8_t dir;
    bool pressed;
} conic_dir_key;

typedef struct {
    uint8_t mode;     /* CONIC_POINTER_MODE_*（このとき決まった使い道） */
    int16_t dx, dy;   /* カーソルの移動 */
    int16_t wheel;    /* 縦スクロール（ZMK の REL_WHEEL と同じ向き） */
    int16_t hwheel;   /* 横スクロール */
    uint8_t key_count;
    conic_dir_key keys[CONIC_OUT_MAX_KEYS]; /* 向きのキーの押し離し（順に送る） */
} conic_pointing_out;

typedef struct {
    conic_pointing_out dev[CONIC_POINTER_DEVICES];
} conic_tick_out;

typedef struct {
    int8_t direction; /* +1 右回し・-1 左回し・0 何も出さない */
    uint8_t count;    /* 何回出すか */
} conic_encoder_out;

/* ---------------------------------------------------------------- 中の状態（直接さわらない） */

typedef struct {
    int64_t smooth_x, smooth_y;     /* なめらかさの持ち越し（Q8） */
    int64_t cur_x, cur_y;           /* カーソルの余り（Q8） */
    int64_t scr_x, scr_y;           /* スクロールの余り（Q8） */
    int64_t key_x, key_y;           /* キー入力の溜まり（Q8） */
    int64_t two_v, two_h;           /* 2本指スクロールの余り（Q8） */
    uint32_t last_t;
    bool has_last;
    /* 慣性 */
    int64_t vel_x, vel_y;           /* スクロールの速さ（Q8 カウント/秒） */
    bool inertia_active;
    uint32_t inertia_t;
    int64_t inertia_x, inertia_y;   /* 慣性の余り（Q8） */
    /* スティックのキー入力 */
    uint8_t stick_dir;
    uint8_t mode;                   /* 最後に決まった使い道 */
    int32_t lspeed;                 /* 最後のレイヤーの速さ‰ */
    uint32_t speed;                 /* 最後の速さ（カウント/秒） */
} conic_ptr_state;

typedef struct {
    bool active;
    uint8_t layer;
    uint32_t last_motion_t;
    uint32_t acc;
    uint32_t acc_t;
} conic_automouse_state;

typedef struct {
    int32_t acc;
    int8_t last_dir;
    uint32_t last_t;
    bool has_last;
    uint8_t streak;
} conic_encoder_state;

typedef struct {
    int32_t raw_x, raw_y, cur_x, cur_y, wheel, hwheel;
    uint8_t samples;
    uint8_t mode;
    uint32_t speed;
    uint32_t last_emit;
    bool emitted_once;
} conic_telem_agg;

typedef void (*conic_param_listener)(void *ctx, uint16_t id, int32_t value);

#define CONIC_MAX_LISTENERS 4
#define CONIC_STATUS_POLL_MS 1000 /* 状態の知らせを tick で見る間（電池など、命令の外で変わる物のため） */
#ifndef CONIC_BEHAVIOR_CACHE
#define CONIC_BEHAVIOR_CACHE 64
#endif

/* 直前の頼みの覚え（送り直しのため） */
typedef struct { bool valid; uint8_t seq, op, status; uint16_t req_crc, resp_len; } conic_req_memo;

typedef struct conic_core {
    const conic_hal *hal;
    conic_frame_reader readers[CONIC_LINK_COUNT]; /* 通信路ごとの読み手（読みかけの枠が混ざらないように） */
    uint8_t tx_raw[CONIC_PACKET_MAX];
    uint8_t tx_frame[CONIC_FRAME_MAX];
    uint8_t resp[CONIC_MAX_PAYLOAD];

    /* パラメーター */
    int32_t param_cur[CONIC_PARAM_COUNT];
    int32_t param_saved[CONIC_PARAM_COUNT];
    struct { conic_param_listener fn; void *ctx; } listeners[CONIC_MAX_LISTENERS];

    /* 表 */
    uint8_t table_data[CONIC_TABLE_DATA_BYTES];
    uint16_t table_len[CONIC_TABLE_ENTRY_TOTAL];
    uint8_t table_dirty[(CONIC_TABLE_ENTRY_TOTAL + 7) / 8];
    const conic_board_defaults *board;

    /* ポインティング */
    conic_ptr_state ptr[CONIC_POINTER_DEVICES];
    conic_automouse_state am[2]; /* トラックボール・トラックパッド */
    bool mod_aim, mod_boost;
    uint8_t mouse_held; /* 押しているクリックのキーの数 */
    uint32_t last_key_t;
    bool has_key;
    conic_encoder_state enc[CONIC_ENCODERS];
    int16_t stick_norm_x, stick_norm_y;

    /* 知らせ */
    uint32_t telem_mask;
    uint16_t telem_interval;
    conic_telem_agg telem_in[CONIC_POINTER_DEVICES];
    struct { int16_t raw_x, raw_y, nx, ny; bool pending; uint32_t last_emit; bool emitted_once; uint32_t t; } telem_stick;
    uint8_t last_status[16];
    bool status_valid;
    uint32_t now;

    /* レイヤーの並び順の写し（index → id・0 = 一番下）。conic_on_layer_order_changed で作り直す */
    uint8_t layer_order[CONIC_LAYER_CAPACITY];
    uint8_t layer_order_count;

    /* 直前の頼み（同じ seq が続けて来たら、実行せずに前の返事を送り直す。返事の中身は resp に残っている） */
    conic_req_memo last_req;                   /* どの通信路でも最後の頼み */
    conic_req_memo link_req[CONIC_LINK_COUNT]; /* 通信路ごとの送り直しの覚え */
    uint8_t resp_link;  /* resp に入っている返事の通信路 */
    uint8_t req_link;   /* 今処理している頼みが来た通信路（返事の行き先） */
    uint8_t peer_link;  /* 今の相手 = 最後に HELLO を送った通信路（知らせの行き先）。CONIC_LINK_NONE = なし */
    bool lock_unavailable; /* ロックを外すキーが割り当てに無いので、ロックを使っていない（ZMK につなぐ人が知らせる） */

    /* スティックの真ん中の取り直し（RAM だけ。パラメーターは書き換えない） */
    struct {
        bool armed, have_center, window_open;
        uint32_t t0;
        int32_t sum_x, sum_y;
        int16_t min_x, max_x, min_y, max_y;
        uint8_t n;
        int16_t cx, cy;
    } stick_rc;

    /* behavior の id の写し（behavior_info を index で回して集めた物）。数が CONIC_BEHAVIOR_CACHE を越えたら
     * 写さず、確かめる度に HAL を回す */
    uint16_t behavior_ids[CONIC_BEHAVIOR_CACHE];
    uint8_t behavior_id_count;
    bool behavior_ids_valid;
    /* 名前で引いた behavior の id（無ければ CONIC_BEHAVIOR_NONE）: 表の中で同じ仲間を呼ばせないため */
    uint16_t beh_macro, beh_tap_dance, beh_mod_morph;

    uint32_t telem_set_t;
    uint32_t status_poll_t; /* tick で最後に状態の知らせを見た時刻 */  /* 最後に TELEMETRY_SET を受けた時刻（CONIC_TELEMETRY_LEASE_MS で止める） */
    uint32_t last_save_t;  /* 最後に SAVE の命令を受けて書いた時刻 */
    bool saved_once;
    bool load_dropped;     /* 起動の時に検査を通らず捨てた保存がある（版が違って全部捨てた時も） */
    bool storage_version_bad; /* 保存の形の版が違った: 保存を読まない。次の SAVE で古い物を消して版を書く */
    bool storage_version_written;
    bool lock_param_changed; /* この頼みでロックの下のパラメーターが変わった（lock_touch のため） */
} conic_core;

typedef struct {
    uint8_t kind;   /* CONIC_UNSAVED_KIND_* */
    uint8_t table;  /* 表の1件の時の表の番号 */
    uint16_t id;    /* パラメーターの番号／表の位置／割り当ては 0 */
} conic_unsaved_item;

/* ---------------------------------------------------------------- 始める・通信 */

void conic_init(conic_core *c, const conic_hal *hal, const conic_board_defaults *board);
/* hal.storage_read で保存した値を読み直す（conic_init の中でも呼ぶ） */
void conic_load(conic_core *c);
/* Zephyr の settings のように「読めた物を渡してくる」形の保存のため: 1件ずつ入れる。
 * CONIC_STORAGE_KEY_VERSION も渡す（どの順でもよい: 版が違えば、それまでに入れた物も既定に戻し、後の物は捨てる） */
bool conic_storage_put(conic_core *c, uint32_t key, const uint8_t *data, size_t len);

/* ---- 通信路（USB のシリアルと Bluetooth の GATT。同じ COBS + 0x00 の枠）
 * 返事は頼みが来た通信路へ。知らせ（EV_・テレメトリー）は「今の相手」= 最後に HELLO を送った通信路だけへ。
 * 今の相手が閉じたら「なし」になり、知らせは出さない。ロックは通信路によらず1つ。 */
#define CONIC_LINK_NONE 0xFF
/* その通信路から来たバイト（link = CONIC_LINK_USB／CONIC_LINK_BLE。ほかの番号は捨てる） */
void conic_rx_from(conic_core *c, uint8_t link, const uint8_t *data, size_t len);
/* その通信路が閉じた（USB の DTR が落ちた・Bluetooth が切れた・GATT の通知の購読が止まった）:
 * その通信路の読みかけの枠・送り直しの覚えを消す。今の相手なら、相手を「なし」にし、知らせの印を 0 にする */
void conic_link_closed_on(conic_core *c, uint8_t link);
/* 前からある口（USB の分）: conic_rx = conic_rx_from(c, CONIC_LINK_USB, …)、conic_link_closed = conic_link_closed_on(c, CONIC_LINK_USB) */
void conic_rx(conic_core *c, const uint8_t *data, size_t len);
void conic_link_closed(conic_core *c);
/* 今の相手の通信路（CONIC_LINK_NONE = なし） */
uint8_t conic_peer_link(const conic_core *c);
/* 1つの packet を処理する（テストと、枠を自分で外す通信路のため。USB から来た物として扱う） */
void conic_handle_packet(conic_core *c, const conic_packet *p);
void conic_handle_packet_from(conic_core *c, uint8_t link, const conic_packet *p);
/* 送り直しの覚えを全部の通信路で消す（HELLO でもその通信路の分が消える） */
void conic_forget_last_request(conic_core *c);
/* 割り当てにロックを外すキー（&studio_unlock）が無いので、ロックを使っていない（is_unlocked がいつも true）時に
 * ZMK につなぐ人が呼ぶ。STATUS の flags の bit 7 に出す（変わった時は EV_STATUS） */
void conic_set_lock_unavailable(conic_core *c, bool unavailable);
/* ロックの状態が変わった時に ZMK につなぐ人が呼ぶ（閉じたら KEY の知らせを止め、EV_STATUS を出す） */
void conic_on_lock_changed(conic_core *c);
/* 今ロック中か（security_lock が 0、または HAL に is_unlocked が無ければ、いつも false） */
bool conic_is_locked(const conic_core *c);

/* ---------------------------------------------------------------- パラメーター */

int conic_param_index(uint16_t id);                         /* 無ければ -1 */
int32_t conic_param(const conic_core *c, uint16_t id);       /* 無ければ 0 */
int conic_param_set(conic_core *c, uint16_t id, int32_t value); /* CONIC_ST_* */
bool conic_param_check(uint16_t id, int32_t value);
bool conic_subscribe(conic_core *c, conic_param_listener fn, void *ctx);
bool conic_has_unsaved(const conic_core *c);
int32_t conic_param_saved(const conic_core *c, uint16_t id);   /* 保存してある値（無ければ既定）。無い番号は 0 */
/* 保存と違う項目を start 番目から cap 件まで out に入れる。返すのは入れた数。total に全部の数 */
uint16_t conic_unsaved_list(const conic_core *c, uint16_t start, conic_unsaved_item *out, uint16_t cap, uint16_t *total);
uint16_t conic_unsaved_count(const conic_core *c);
int conic_save(conic_core *c, uint16_t *written);
int conic_discard(conic_core *c, uint16_t *restored);
int conic_factory_reset(conic_core *c, uint32_t scope);

/* ---------------------------------------------------------------- 表 */

const conic_table_desc *conic_table_find(uint8_t table);
/* 1件を読む。長さを返す（負 = -CONIC_ST_*）。data は芯の中を指す */
int conic_table_get(const conic_core *c, uint8_t table, uint16_t index, const uint8_t **data);
int conic_table_set(conic_core *c, uint8_t table, uint16_t index, const uint8_t *data, size_t len); /* CONIC_ST_* */
int conic_table_validate(const conic_core *c, uint8_t table, uint16_t index, const uint8_t *data, size_t len);
int conic_table_clear(conic_core *c, uint8_t table, uint16_t index); /* 定義の空の1件にする。0xFFFF = 全部 */
int conic_table_reset(conic_core *c, uint8_t table, uint16_t index); /* 板の既定に戻す。0xFFFF = 全部 */
/* 保存してある1件（無ければ板の既定）。長さを返す（負 = -CONIC_ST_*）。保存を読む時は芯の中の一時の置き場を指す */
int conic_table_get_saved(conic_core *c, uint8_t table, uint16_t index, const uint8_t **data);
bool conic_table_is_empty_entry(uint8_t table, const uint8_t *data, size_t len); /* 定義の空の1件と同じか */
conic_binding conic_read_binding(const uint8_t *p);
/* その behavior の id があるか（HAL に behavior_count・behavior_info が無ければ、確かめずに true） */
bool conic_behavior_exists(const conic_core *c, uint16_t id);
/* behavior の id の写しを作り直す（conic_init の中で呼ぶ。behavior の並びが変わる事は普通は無い） */
void conic_behaviors_refresh(conic_core *c);
void conic_write_binding(uint8_t *p, const conic_binding *b);
/* スティックのキー入力の割り当て（表8）。layer はレイヤーの id。空なら false */
bool conic_stick_key_binding(const conic_core *c, uint8_t layer, uint8_t dir, conic_binding *out);
/* エンコーダーの割り当て（表9）。layer_state のビットは id。並び順の上から見て、空のレイヤーは下へたどる。
 * 見つからなければ false */
bool conic_encoder_binding(const conic_core *c, uint8_t encoder, uint32_t layer_state, int8_t direction, conic_binding *out);

/* ---------------------------------------------------------------- 入力 */

/* 入力機器の相対の動き（トラックボール・トラックパッド） */
void conic_pointing_input(conic_core *c, uint8_t dev, int16_t dx, int16_t dy, uint32_t t_ms,
                          uint32_t layer_state, conic_pointing_out *out);
/* トラックパッドのドライバーが出すスクロール（2本指）。倍率と向きだけ掛ける */
void conic_pointing_scroll_input(conic_core *c, uint8_t dev, int16_t wheel, int16_t hwheel, uint32_t t_ms,
                                 conic_pointing_out *out);
/* AIM（遅くする）と速くするキーの状態 */
void conic_pointing_set_modifiers(conic_core *c, bool aim, bool boost);
/* スティックの生の値（左手のドライバーが送る「真ん中からのずれ」mV。ドライバーで反転・遊び・割り算はしない） */
void conic_stick_input(conic_core *c, int16_t raw_x, int16_t raw_y, uint32_t t_ms, uint32_t layer_state,
                       conic_pointing_out *out);
/* 正規化だけ（-1000..1000・生の軸のまま。反転・入れ替え・回転は後で掛ける）。テストと画面のため */
void conic_stick_normalize(const conic_core *c, int32_t raw_x, int32_t raw_y, int32_t *nx, int32_t *ny);
/* エンコーダー（ドライバーの1トリガー = ±1） */
conic_encoder_out conic_encoder_input(conic_core *c, uint8_t encoder, int8_t steps, uint32_t t_ms);
/* キーの押し離し（オートマウスレイヤー・打っている間は止める・EV_KEY） */
void conic_on_key(conic_core *c, uint8_t position, bool pressed, uint8_t key_class, uint32_t t_ms);
/* レイヤーの状態が変わった（EV_STATUS・オートマウスレイヤーの後始末） */
void conic_on_layer_state(conic_core *c, uint32_t layer_state);

/* ---------------------------------------------------------------- レイヤーの並び */

/* 並び順の写しを HAL の layer_count・layer_info から作り直す（HAL が無ければ id の順）。
 * KM_LAYER_MOVE・ADD・REMOVE・DISCARD・FACTORY_RESET の後は芯が自分で呼ぶ。
 * ZMK の側で並びが変わった時（ZMK Studio など）は、ZMK につなぐ人が呼ぶ */
void conic_on_layer_order_changed(conic_core *c);
/* 効いているレイヤーの id を、上（勝つ方）から順に out に入れる。返すのは数。
 * 既定のレイヤー（id 0）はいつも効いていて、それより下に並ぶレイヤーは見ない（ZMK と同じ） */
uint8_t conic_layers_top_down(const conic_core *c, uint32_t layer_state, uint8_t out[CONIC_LAYER_CAPACITY]);
/* そのレイヤーの id が今あるか */
bool conic_layer_exists(const conic_core *c, uint8_t id);
/* id の並び順の位置（無ければ -1） */
int conic_layer_index_of(const conic_core *c, uint8_t id);
/* 時刻を進める: 慣性スクロール・なめらかさの残り・オートマウスレイヤーの戻り・知らせの間引き */
void conic_tick(conic_core *c, uint32_t t_ms, conic_tick_out *out);
/* 次に conic_tick を呼んでほしい時刻までの ms（0 = 急がない） */
uint32_t conic_next_tick_ms(const conic_core *c);
bool conic_automouse_active(const conic_core *c, uint8_t dev);
/* スティックのキー入力の向きを忘れる（ZMK につなぐ人が、レイヤーの変わり目などで押しているキーを離した後に呼ぶ。
 * 次に倒した時に押し直す） */
void conic_stick_keys_forget(conic_core *c);
/* スティックの真ん中の取り直し（stick_recenter_on_boot = 1 の時）を、t_ms から始める。ZMK につなぐ人が、左手が
 * つながった（つながり直した）時に呼ぶ。conic_init の後は、最初のスティックの値から始まる。
 * 始めてから CONIC_STICK_RECENTER_WINDOW_MS の間の値の平均を、その起動の間の真ん中にする（RAM だけ）。
 * 値が CONIC_STICK_RECENTER_MIN_SAMPLES 個に足りない（遊びの中で値が届かない）・ゆれが大きい・保存してある
 * 真ん中から範囲の CONIC_STICK_RECENTER_MAX_PERMILLE ‰ を越えて外れている時は、取り直さない */
void conic_stick_recenter_arm(conic_core *c, uint32_t t_ms);
/* 今使っているスティックの真ん中（mV。取り直していなければ保存してある値） */
void conic_stick_center(const conic_core *c, int32_t *cx, int32_t *cy);

/* ---------------------------------------------------------------- 知らせ */

void conic_log(conic_core *c, uint8_t level, const char *text);
void conic_send_event(conic_core *c, uint8_t op, const uint8_t *payload, size_t len);
/* 状態が変わったかを見て、変わっていれば EV_STATUS を送る */
void conic_status_poll(conic_core *c);

#endif /* CONIC_CONIC_H */
