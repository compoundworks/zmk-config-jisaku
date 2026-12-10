/*
 * 練習の相手の偽物のキーボード（conic core の HAL をメモリの上で実装した物）。
 * 62キー・レイヤー8枚（＋空き4枚）・今の keymap と同じ割り当て・コンボ3つ・マクロ3つ・
 * 右手 USB・左手つながっている・電池 右 80%／左 65%・メモリの上の保存。
 * libc は string.h だけ（WebAssembly でも動く）。
 */
#ifndef CONIC_SIM_BOARD_H
#define CONIC_SIM_BOARD_H

#include "conic/conic.h"

typedef struct {
    uint16_t id;
    uint8_t param_count;
    const char *name;
} conic_sim_behavior;

#include "gen/sim_behaviors.h" /* CONIC_SIM_BEHAVIOR_COUNT と CONIC_SIM_BEH_*（名前は実機の devicetree のノード名） */
#define CONIC_SIM_BEH_AIM CONIC_SIM_BEH_CONIC_AIM
#define CONIC_SIM_BEH_BOOST CONIC_SIM_BEH_CONIC_BOOST

extern const conic_sim_behavior conic_sim_behaviors[CONIC_SIM_BEHAVIOR_COUNT];
extern const uint8_t conic_sim_default_layer_count;
extern const char *const conic_sim_default_layer_names[CONIC_LAYER_CAPACITY];
extern const conic_binding conic_sim_default_keymap[CONIC_LAYER_CAPACITY][CONIC_KEY_COUNT];
extern const conic_board_defaults conic_sim_board_defaults;

#define CONIC_SIM_SLOTS 512
#define CONIC_SIM_SLOT_BYTES 640
#define CONIC_SIM_NAME_MAX 48
#define CONIC_SIM_TX_CAP 65536

/* 保存の鍵（割り当ては keymap の側＝この偽物が持つ） */
#define CONIC_SIM_KEY_LAYER(id) (0x03000000u | (uint32_t)(id))
#define CONIC_SIM_KEY_LAYER_META 0x03000100u

typedef struct {
    uint32_t key;
    uint16_t len;
    uint8_t used;
    uint8_t data[CONIC_SIM_SLOT_BYTES];
} conic_sim_slot;

/* ZMK と同じく、割り当て・名前はレイヤーの id で持ち、並び順（index → id）を別に持つ */
typedef struct {
    uint8_t count;
    uint8_t order[CONIC_LAYER_CAPACITY];                  /* index → id（0 = 一番下） */
    char names[CONIC_LAYER_CAPACITY][CONIC_SIM_NAME_MAX]; /* id ごと */
    uint8_t name_len[CONIC_LAYER_CAPACITY];               /* id ごと */
    conic_binding km[CONIC_LAYER_CAPACITY][CONIC_KEY_COUNT]; /* id ごと */
} conic_sim_keymap;

typedef struct {
    conic_core core;
    conic_hal hal;
    uint32_t now;
    conic_sim_keymap km, km_saved;
    bool km_dirty;
    uint32_t layer_state;
    conic_sim_slot slots[CONIC_SIM_SLOTS];
    uint32_t storage_writes;
    uint8_t tx[CONIC_SIM_TX_CAP];
    uint32_t tx_len;
    uint32_t tx_dropped;
    conic_device_status dev;
    bool bt_bonded[CONIC_BT_PROFILES];
    uint32_t reboot_at;     /* 0 = 無し */
    uint8_t reboot_target, reboot_mode;
    uint32_t reboots;
    uint8_t key_class[CONIC_KEY_COUNT];
    conic_pointing_out last_out[CONIC_POINTER_DEVICES];
    conic_tick_out last_tick;
    bool locked;              /* ロック中か（始めは外れている） */
    uint32_t lock_touches;    /* lock_touch が呼ばれた数 */
    uint32_t lock_closes;     /* lock_close が呼ばれた数（HELLO で閉じる） */
    uint32_t param_notes;     /* param_changed が呼ばれた数 */
    uint16_t last_note_id;    /* 最後に param_changed で届いた番号と値 */
    int32_t last_note_value;
    int16_t km_set_fail_in;   /* テスト用: 0 でなければ、この回数目の km_set で失敗する */
} conic_sim;

/* 初め（保存は空・既定の値） */
void conic_sim_init(conic_sim *s);
/* 保存の中身から立ち上げ直す（再起動のまね・保存を入れた後） */
void conic_sim_restart(conic_sim *s);

void conic_sim_rx(conic_sim *s, const uint8_t *data, size_t len);
/* 送り出したバイトを取り出す（取り出した分は消える）。返すのは長さ */
size_t conic_sim_tx_take(conic_sim *s, uint8_t *out, size_t cap);
/* 時刻を ms 進める（10ms ごとに conic_tick） */
void conic_sim_advance(conic_sim *s, uint32_t ms);

/* 偽の入力 */
void conic_sim_ball(conic_sim *s, int16_t dx, int16_t dy);
void conic_sim_pad(conic_sim *s, int16_t dx, int16_t dy);
void conic_sim_key(conic_sim *s, uint8_t position, bool pressed);
void conic_sim_stick(conic_sim *s, int16_t x, int16_t y);
conic_encoder_out conic_sim_encoder(conic_sim *s, uint8_t encoder, int8_t steps);
/* layer はレイヤーの id */
void conic_sim_layer(conic_sim *s, uint8_t layer, bool on);
/* ロックを閉じる・外す（テストと画面の撮影のため。実機ではキーボードの上の決まったキー） */
void conic_sim_set_locked(conic_sim *s, bool locked);

/* 保存の中身の書き出しと読み込み（"CNS1" + 件数 u16 + {key u32, len u16, data}） */
size_t conic_sim_storage_export(const conic_sim *s, uint8_t *out, size_t cap);
bool conic_sim_storage_import(conic_sim *s, const uint8_t *data, size_t len);

/* 並び順で一番上の効いているレイヤーで、そのキーの割り当て（&trans は下へたどる） */
conic_binding conic_sim_resolve(const conic_sim *s, uint8_t position);

#endif
