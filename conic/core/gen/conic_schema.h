/* 作った物（tools/gen.py）。手で直さない。定義 = conic/schema/conic_link.json */
#ifndef CONIC_SCHEMA_H
#define CONIC_SCHEMA_H

#include <stdbool.h>
#include <stdint.h>

#define CONIC_PROTOCOL_VERSION 1
#define CONIC_SCHEMA_HASH 0x4ECAF6F1u
#define CONIC_MAX_PAYLOAD 256
#define CONIC_KEY_COUNT 62
#define CONIC_LAYER_CAPACITY 12
#define CONIC_POINTER_DEVICES 3
#define CONIC_ENCODERS 2
#define CONIC_BEHAVIOR_NONE 65535
#define CONIC_MACRO_MAX_STEPS 20
#define CONIC_STORAGE_VERSION 1
#define CONIC_LINK_USB 0
#define CONIC_LINK_BLE 1
#define CONIC_LINK_COUNT 2
#define CONIC_STICK_RECENTER_WINDOW_MS 200
#define CONIC_STICK_RECENTER_MIN_SAMPLES 3
#define CONIC_STICK_RECENTER_MAX_PERMILLE 150
#define CONIC_MACRO_CALL_DEPTH 2
#define CONIC_MACRO_WAIT_MAX_MS 10000
#define CONIC_TELEMETRY_LEASE_MS 60000
#define CONIC_SAVE_MIN_INTERVAL_MS 2000
#define CONIC_COMBO_MAX_KEYS 8
#define CONIC_BT_PROFILES 5

/* kind */
#define CONIC_KIND_REQUEST 1
#define CONIC_KIND_RESPONSE 2
#define CONIC_KIND_EVENT 3

/* status */
#define CONIC_ST_OK 0
#define CONIC_ST_UNKNOWN_OP 1
#define CONIC_ST_BAD_ARGS 2
#define CONIC_ST_OUT_OF_RANGE 3
#define CONIC_ST_NOT_FOUND 4
#define CONIC_ST_BUSY 5
#define CONIC_ST_NO_SPACE 6
#define CONIC_ST_UNSUPPORTED 7
#define CONIC_ST_PERIPHERAL_UNREACHABLE 8
#define CONIC_ST_INTERNAL 9
#define CONIC_ST_STORAGE 10
#define CONIC_ST_LOCKED 11
#define CONIC_ST_NEEDS_USB 12

/* 命令 */
#define CONIC_OP_HELLO 0x01
#define CONIC_OP_STATUS_GET 0x02
#define CONIC_OP_PARAM_DESC 0x10
#define CONIC_OP_PARAM_GET 0x11
#define CONIC_OP_PARAM_GET_RANGE 0x12
#define CONIC_OP_PARAM_SET 0x13
#define CONIC_OP_PARAM_GET_SAVED 0x15
#define CONIC_OP_PARAM_RESET 0x14
#define CONIC_OP_SAVE 0x20
#define CONIC_OP_DISCARD 0x21
#define CONIC_OP_FACTORY_RESET 0x22
#define CONIC_OP_UNSAVED_LIST 0x23
#define CONIC_OP_KM_BEHAVIORS 0x30
#define CONIC_OP_KM_GET 0x31
#define CONIC_OP_KM_SET 0x32
#define CONIC_OP_KM_LAYER_INFO 0x33
#define CONIC_OP_KM_LAYER_SET_NAME 0x34
#define CONIC_OP_KM_LAYER_MOVE 0x35
#define CONIC_OP_KM_LAYER_ADD 0x36
#define CONIC_OP_KM_LAYER_REMOVE 0x37
#define CONIC_OP_TABLE_INFO 0x40
#define CONIC_OP_TABLE_GET 0x41
#define CONIC_OP_TABLE_SET 0x42
#define CONIC_OP_TABLE_CLEAR 0x43
#define CONIC_OP_TABLE_GET_SAVED 0x44
#define CONIC_OP_TABLE_GET_RANGE 0x45
#define CONIC_OP_TABLE_RESET 0x46
#define CONIC_OP_TELEMETRY_SET 0x50
#define CONIC_OP_EV_STATUS 0x58
#define CONIC_OP_EV_INPUT 0x59
#define CONIC_OP_EV_KEY 0x5A
#define CONIC_OP_EV_STICK 0x5B
#define CONIC_OP_EV_ENCODER 0x5C
#define CONIC_OP_EV_LOG 0x5D
#define CONIC_OP_REBOOT 0x60
#define CONIC_OP_BT_SELECT 0x61
#define CONIC_OP_BT_CLEAR 0x62
#define CONIC_OP_BT_INFO 0x63
#define CONIC_OP_OUTPUT_SELECT 0x64

/* ロックの下の命令（定義の "lock": true）。ロック中は実行せず CONIC_ST_LOCKED を返す */
static inline bool conic_op_needs_unlock(uint8_t op) {
    switch (op) {
    case CONIC_OP_FACTORY_RESET:
    case CONIC_OP_KM_SET:
    case CONIC_OP_KM_LAYER_SET_NAME:
    case CONIC_OP_KM_LAYER_MOVE:
    case CONIC_OP_KM_LAYER_ADD:
    case CONIC_OP_KM_LAYER_REMOVE:
    case CONIC_OP_TABLE_SET:
    case CONIC_OP_TABLE_CLEAR:
    case CONIC_OP_TABLE_RESET:
    case CONIC_OP_REBOOT:
    case CONIC_OP_BT_SELECT:
    case CONIC_OP_BT_CLEAR:
    case CONIC_OP_OUTPUT_SELECT:
        return true;
    default:
        return false;
    }
}

/* ロック中、保存していない「ロックの下の変更」がある時だけ止める命令（定義の "lock": "dirty"） */
static inline bool conic_op_locked_when_dirty(uint8_t op) {
    switch (op) {
    case CONIC_OP_SAVE:
    case CONIC_OP_DISCARD:
        return true;
    default:
        return false;
    }
}

/* 機能の印 */
#define CONIC_CAP_KEYMAP (1u << 0)
#define CONIC_CAP_LAYER_EDIT (1u << 1)
#define CONIC_CAP_TABLES (1u << 2)
#define CONIC_CAP_TELEMETRY (1u << 3)
#define CONIC_CAP_BLUETOOTH (1u << 4)
#define CONIC_CAP_TRACKBALL (1u << 5)
#define CONIC_CAP_TRACKPAD (1u << 6)
#define CONIC_CAP_STICK (1u << 7)
#define CONIC_CAP_ENCODERS (1u << 8)
#define CONIC_CAP_SPLIT (1u << 9)
#define CONIC_CAP_SIMULATOR (1u << 10)
#define CONIC_CAP_LOCKING (1u << 11)
#define CONIC_CAP_LINK_BLE (1u << 12)

/* 知らせの印 */
#define CONIC_TELEM_STATUS (1u << 0)
#define CONIC_TELEM_INPUT (1u << 1)
#define CONIC_TELEM_KEY (1u << 2)
#define CONIC_TELEM_STICK (1u << 3)
#define CONIC_TELEM_ENCODER (1u << 4)
#define CONIC_TELEM_LOG (1u << 5)

/* pointer_mode */
#define CONIC_POINTER_MODE_CURSOR 0
#define CONIC_POINTER_MODE_SCROLL 1
#define CONIC_POINTER_MODE_KEYS 2
#define CONIC_POINTER_MODE_OFF 3

/* layer_mode */
#define CONIC_LAYER_MODE_INHERIT 0
#define CONIC_LAYER_MODE_CURSOR 1
#define CONIC_LAYER_MODE_SCROLL 2
#define CONIC_LAYER_MODE_KEYS 3
#define CONIC_LAYER_MODE_OFF 4

/* hold_tap_flavor */
#define CONIC_HOLD_TAP_FLAVOR_HOLD_PREFERRED 0
#define CONIC_HOLD_TAP_FLAVOR_BALANCED 1
#define CONIC_HOLD_TAP_FLAVOR_TAP_PREFERRED 2
#define CONIC_HOLD_TAP_FLAVOR_TAP_UNLESS_INTERRUPTED 3

/* macro_step */
#define CONIC_MACRO_STEP_TAP 0
#define CONIC_MACRO_STEP_PRESS 1
#define CONIC_MACRO_STEP_RELEASE 2
#define CONIC_MACRO_STEP_WAIT 3
#define CONIC_MACRO_STEP_CALL 4

/* reboot_target */
#define CONIC_REBOOT_TARGET_RIGHT 0
#define CONIC_REBOOT_TARGET_LEFT 1
#define CONIC_REBOOT_TARGET_BOTH 2

/* reboot_mode */
#define CONIC_REBOOT_MODE_NORMAL 0
#define CONIC_REBOOT_MODE_BOOTLOADER 1

/* output */
#define CONIC_OUTPUT_USB 0
#define CONIC_OUTPUT_BLE 1

/* pointer_device */
#define CONIC_POINTER_DEVICE_TRACKBALL 0
#define CONIC_POINTER_DEVICE_TRACKPAD 1
#define CONIC_POINTER_DEVICE_STICK 2

/* key_class */
#define CONIC_KEY_CLASS_OTHER 0
#define CONIC_KEY_CLASS_MOUSE 1
#define CONIC_KEY_CLASS_MODIFIER 2
#define CONIC_KEY_CLASS_LAYER 3

/* factory_scope */
#define CONIC_FACTORY_SCOPE_PARAMS 1
#define CONIC_FACTORY_SCOPE_KEYMAP 2
#define CONIC_FACTORY_SCOPE_TABLES 4
#define CONIC_FACTORY_SCOPE_BLUETOOTH 8

/* unsaved_kind */
#define CONIC_UNSAVED_KIND_PARAM 1
#define CONIC_UNSAVED_KIND_TABLE 2
#define CONIC_UNSAVED_KIND_KEYMAP 3

/* log_level */
#define CONIC_LOG_LEVEL_DEBUG 0
#define CONIC_LOG_LEVEL_INFO 1
#define CONIC_LOG_LEVEL_WARN 2
#define CONIC_LOG_LEVEL_ERROR 3

/* パラメーターの型と印 */
#define CONIC_PTYPE_INT 0
#define CONIC_PTYPE_BOOL 1
#define CONIC_PTYPE_ENUM 2
#define CONIC_PFLAG_LEFT (1u << 0)
#define CONIC_PFLAG_REBOOT (1u << 1)

/* パラメーターのまとまり */
#define CONIC_PGROUP_SYSTEM 0x01
#define CONIC_PGROUP_TYPING 0x02
#define CONIC_PGROUP_TRACKBALL 0x10
#define CONIC_PGROUP_TRACKPAD 0x11
#define CONIC_PGROUP_STICK 0x12
#define CONIC_PGROUP_ROLLER 0x20
#define CONIC_PGROUP_WHEEL 0x21

/* 共通の並びの項目（まとまりの番号 << 8 と足す） */
#define CONIC_PITEM_POINTER_ENABLED 0
#define CONIC_PITEM_POINTER_SWAP_XY 1
#define CONIC_PITEM_POINTER_INVERT_X 2
#define CONIC_PITEM_POINTER_INVERT_Y 3
#define CONIC_PITEM_POINTER_ROTATION_DEG 4
#define CONIC_PITEM_POINTER_SCALE_X 5
#define CONIC_PITEM_POINTER_SCALE_Y 6
#define CONIC_PITEM_POINTER_SMOOTHING 7
#define CONIC_PITEM_POINTER_ACCEL_ENABLED 8
#define CONIC_PITEM_POINTER_ACCEL_0 16
#define CONIC_PITEM_POINTER_ACCEL_1 17
#define CONIC_PITEM_POINTER_ACCEL_2 18
#define CONIC_PITEM_POINTER_ACCEL_3 19
#define CONIC_PITEM_POINTER_ACCEL_4 20
#define CONIC_PITEM_POINTER_ACCEL_5 21
#define CONIC_PITEM_POINTER_ACCEL_6 22
#define CONIC_PITEM_POINTER_ACCEL_7 23
#define CONIC_PITEM_POINTER_CURSOR_SPEED 32
#define CONIC_PITEM_POINTER_SCROLL_COUNTS 33
#define CONIC_PITEM_POINTER_SCROLL_INVERT_V 34
#define CONIC_PITEM_POINTER_SCROLL_INVERT_H 35
#define CONIC_PITEM_POINTER_AXIS_LOCK 36
#define CONIC_PITEM_POINTER_INERTIA 37
#define CONIC_PITEM_POINTER_INERTIA_GLIDE 38
#define CONIC_PITEM_POINTER_AIM_SPEED 39
#define CONIC_PITEM_POINTER_BOOST_SPEED 40
#define CONIC_PITEM_POINTER_MODE 41
#define CONIC_PITEM_AUTOMOUSE_AM_ENABLED 48
#define CONIC_PITEM_AUTOMOUSE_AM_LAYER 49
#define CONIC_PITEM_AUTOMOUSE_AM_TIMEOUT_MS 50
#define CONIC_PITEM_AUTOMOUSE_AM_PRIOR_IDLE_MS 51
#define CONIC_PITEM_AUTOMOUSE_AM_THRESHOLD 52
#define CONIC_PITEM_AUTOMOUSE_AM_EXIT_ON_KEY 53
#define CONIC_PITEM_ENCODER_ENABLED 0
#define CONIC_PITEM_ENCODER_INVERT 1
#define CONIC_PITEM_ENCODER_DEBOUNCE_MS 2
#define CONIC_PITEM_ENCODER_DETENTS 3
#define CONIC_PITEM_ENCODER_ACCEL 4
#define CONIC_PITEM_ENCODER_ACCEL_MAX 5

#define CONIC_PARAM_COUNT 127
/* パラメーターの番号（PID）と並びの位置（PIX） */
#define CONIC_PID_SYSTEM_SLEEP_TIMEOUT_MIN 0x0100
#define CONIC_PIX_SYSTEM_SLEEP_TIMEOUT_MIN 0
#define CONIC_PID_SYSTEM_IDLE_TIMEOUT_S 0x0101
#define CONIC_PIX_SYSTEM_IDLE_TIMEOUT_S 1
#define CONIC_PID_SYSTEM_SECURITY_LOCK 0x0102
#define CONIC_PIX_SYSTEM_SECURITY_LOCK 2
#define CONIC_PID_TYPING_TAP_DANCE_TERM_MS 0x0200
#define CONIC_PIX_TYPING_TAP_DANCE_TERM_MS 3
#define CONIC_PID_TYPING_COMBO_TIMEOUT_MS 0x0201
#define CONIC_PIX_TYPING_COMBO_TIMEOUT_MS 4
#define CONIC_PID_TYPING_STICKY_RELEASE_MS 0x0202
#define CONIC_PIX_TYPING_STICKY_RELEASE_MS 5
#define CONIC_PID_TRACKBALL_ENABLED 0x1000
#define CONIC_PIX_TRACKBALL_ENABLED 6
#define CONIC_PID_TRACKBALL_SWAP_XY 0x1001
#define CONIC_PIX_TRACKBALL_SWAP_XY 7
#define CONIC_PID_TRACKBALL_INVERT_X 0x1002
#define CONIC_PIX_TRACKBALL_INVERT_X 8
#define CONIC_PID_TRACKBALL_INVERT_Y 0x1003
#define CONIC_PIX_TRACKBALL_INVERT_Y 9
#define CONIC_PID_TRACKBALL_ROTATION_DEG 0x1004
#define CONIC_PIX_TRACKBALL_ROTATION_DEG 10
#define CONIC_PID_TRACKBALL_SCALE_X 0x1005
#define CONIC_PIX_TRACKBALL_SCALE_X 11
#define CONIC_PID_TRACKBALL_SCALE_Y 0x1006
#define CONIC_PIX_TRACKBALL_SCALE_Y 12
#define CONIC_PID_TRACKBALL_SMOOTHING 0x1007
#define CONIC_PIX_TRACKBALL_SMOOTHING 13
#define CONIC_PID_TRACKBALL_ACCEL_ENABLED 0x1008
#define CONIC_PIX_TRACKBALL_ACCEL_ENABLED 14
#define CONIC_PID_TRACKBALL_ACCEL_0 0x1010
#define CONIC_PIX_TRACKBALL_ACCEL_0 15
#define CONIC_PID_TRACKBALL_ACCEL_1 0x1011
#define CONIC_PIX_TRACKBALL_ACCEL_1 16
#define CONIC_PID_TRACKBALL_ACCEL_2 0x1012
#define CONIC_PIX_TRACKBALL_ACCEL_2 17
#define CONIC_PID_TRACKBALL_ACCEL_3 0x1013
#define CONIC_PIX_TRACKBALL_ACCEL_3 18
#define CONIC_PID_TRACKBALL_ACCEL_4 0x1014
#define CONIC_PIX_TRACKBALL_ACCEL_4 19
#define CONIC_PID_TRACKBALL_ACCEL_5 0x1015
#define CONIC_PIX_TRACKBALL_ACCEL_5 20
#define CONIC_PID_TRACKBALL_ACCEL_6 0x1016
#define CONIC_PIX_TRACKBALL_ACCEL_6 21
#define CONIC_PID_TRACKBALL_ACCEL_7 0x1017
#define CONIC_PIX_TRACKBALL_ACCEL_7 22
#define CONIC_PID_TRACKBALL_CURSOR_SPEED 0x1020
#define CONIC_PIX_TRACKBALL_CURSOR_SPEED 23
#define CONIC_PID_TRACKBALL_SCROLL_COUNTS 0x1021
#define CONIC_PIX_TRACKBALL_SCROLL_COUNTS 24
#define CONIC_PID_TRACKBALL_SCROLL_INVERT_V 0x1022
#define CONIC_PIX_TRACKBALL_SCROLL_INVERT_V 25
#define CONIC_PID_TRACKBALL_SCROLL_INVERT_H 0x1023
#define CONIC_PIX_TRACKBALL_SCROLL_INVERT_H 26
#define CONIC_PID_TRACKBALL_AXIS_LOCK 0x1024
#define CONIC_PIX_TRACKBALL_AXIS_LOCK 27
#define CONIC_PID_TRACKBALL_INERTIA 0x1025
#define CONIC_PIX_TRACKBALL_INERTIA 28
#define CONIC_PID_TRACKBALL_INERTIA_GLIDE 0x1026
#define CONIC_PIX_TRACKBALL_INERTIA_GLIDE 29
#define CONIC_PID_TRACKBALL_AIM_SPEED 0x1027
#define CONIC_PIX_TRACKBALL_AIM_SPEED 30
#define CONIC_PID_TRACKBALL_BOOST_SPEED 0x1028
#define CONIC_PIX_TRACKBALL_BOOST_SPEED 31
#define CONIC_PID_TRACKBALL_MODE 0x1029
#define CONIC_PIX_TRACKBALL_MODE 32
#define CONIC_PID_TRACKBALL_AM_ENABLED 0x1030
#define CONIC_PIX_TRACKBALL_AM_ENABLED 33
#define CONIC_PID_TRACKBALL_AM_LAYER 0x1031
#define CONIC_PIX_TRACKBALL_AM_LAYER 34
#define CONIC_PID_TRACKBALL_AM_TIMEOUT_MS 0x1032
#define CONIC_PIX_TRACKBALL_AM_TIMEOUT_MS 35
#define CONIC_PID_TRACKBALL_AM_PRIOR_IDLE_MS 0x1033
#define CONIC_PIX_TRACKBALL_AM_PRIOR_IDLE_MS 36
#define CONIC_PID_TRACKBALL_AM_THRESHOLD 0x1034
#define CONIC_PIX_TRACKBALL_AM_THRESHOLD 37
#define CONIC_PID_TRACKBALL_AM_EXIT_ON_KEY 0x1035
#define CONIC_PIX_TRACKBALL_AM_EXIT_ON_KEY 38
#define CONIC_PID_TRACKBALL_CPI 0x1040
#define CONIC_PIX_TRACKBALL_CPI 39
#define CONIC_PID_TRACKPAD_ENABLED 0x1100
#define CONIC_PIX_TRACKPAD_ENABLED 40
#define CONIC_PID_TRACKPAD_SWAP_XY 0x1101
#define CONIC_PIX_TRACKPAD_SWAP_XY 41
#define CONIC_PID_TRACKPAD_INVERT_X 0x1102
#define CONIC_PIX_TRACKPAD_INVERT_X 42
#define CONIC_PID_TRACKPAD_INVERT_Y 0x1103
#define CONIC_PIX_TRACKPAD_INVERT_Y 43
#define CONIC_PID_TRACKPAD_ROTATION_DEG 0x1104
#define CONIC_PIX_TRACKPAD_ROTATION_DEG 44
#define CONIC_PID_TRACKPAD_SCALE_X 0x1105
#define CONIC_PIX_TRACKPAD_SCALE_X 45
#define CONIC_PID_TRACKPAD_SCALE_Y 0x1106
#define CONIC_PIX_TRACKPAD_SCALE_Y 46
#define CONIC_PID_TRACKPAD_SMOOTHING 0x1107
#define CONIC_PIX_TRACKPAD_SMOOTHING 47
#define CONIC_PID_TRACKPAD_ACCEL_ENABLED 0x1108
#define CONIC_PIX_TRACKPAD_ACCEL_ENABLED 48
#define CONIC_PID_TRACKPAD_ACCEL_0 0x1110
#define CONIC_PIX_TRACKPAD_ACCEL_0 49
#define CONIC_PID_TRACKPAD_ACCEL_1 0x1111
#define CONIC_PIX_TRACKPAD_ACCEL_1 50
#define CONIC_PID_TRACKPAD_ACCEL_2 0x1112
#define CONIC_PIX_TRACKPAD_ACCEL_2 51
#define CONIC_PID_TRACKPAD_ACCEL_3 0x1113
#define CONIC_PIX_TRACKPAD_ACCEL_3 52
#define CONIC_PID_TRACKPAD_ACCEL_4 0x1114
#define CONIC_PIX_TRACKPAD_ACCEL_4 53
#define CONIC_PID_TRACKPAD_ACCEL_5 0x1115
#define CONIC_PIX_TRACKPAD_ACCEL_5 54
#define CONIC_PID_TRACKPAD_ACCEL_6 0x1116
#define CONIC_PIX_TRACKPAD_ACCEL_6 55
#define CONIC_PID_TRACKPAD_ACCEL_7 0x1117
#define CONIC_PIX_TRACKPAD_ACCEL_7 56
#define CONIC_PID_TRACKPAD_CURSOR_SPEED 0x1120
#define CONIC_PIX_TRACKPAD_CURSOR_SPEED 57
#define CONIC_PID_TRACKPAD_SCROLL_COUNTS 0x1121
#define CONIC_PIX_TRACKPAD_SCROLL_COUNTS 58
#define CONIC_PID_TRACKPAD_SCROLL_INVERT_V 0x1122
#define CONIC_PIX_TRACKPAD_SCROLL_INVERT_V 59
#define CONIC_PID_TRACKPAD_SCROLL_INVERT_H 0x1123
#define CONIC_PIX_TRACKPAD_SCROLL_INVERT_H 60
#define CONIC_PID_TRACKPAD_AXIS_LOCK 0x1124
#define CONIC_PIX_TRACKPAD_AXIS_LOCK 61
#define CONIC_PID_TRACKPAD_INERTIA 0x1125
#define CONIC_PIX_TRACKPAD_INERTIA 62
#define CONIC_PID_TRACKPAD_INERTIA_GLIDE 0x1126
#define CONIC_PIX_TRACKPAD_INERTIA_GLIDE 63
#define CONIC_PID_TRACKPAD_AIM_SPEED 0x1127
#define CONIC_PIX_TRACKPAD_AIM_SPEED 64
#define CONIC_PID_TRACKPAD_BOOST_SPEED 0x1128
#define CONIC_PIX_TRACKPAD_BOOST_SPEED 65
#define CONIC_PID_TRACKPAD_MODE 0x1129
#define CONIC_PIX_TRACKPAD_MODE 66
#define CONIC_PID_TRACKPAD_AM_ENABLED 0x1130
#define CONIC_PIX_TRACKPAD_AM_ENABLED 67
#define CONIC_PID_TRACKPAD_AM_LAYER 0x1131
#define CONIC_PIX_TRACKPAD_AM_LAYER 68
#define CONIC_PID_TRACKPAD_AM_TIMEOUT_MS 0x1132
#define CONIC_PIX_TRACKPAD_AM_TIMEOUT_MS 69
#define CONIC_PID_TRACKPAD_AM_PRIOR_IDLE_MS 0x1133
#define CONIC_PIX_TRACKPAD_AM_PRIOR_IDLE_MS 70
#define CONIC_PID_TRACKPAD_AM_THRESHOLD 0x1134
#define CONIC_PIX_TRACKPAD_AM_THRESHOLD 71
#define CONIC_PID_TRACKPAD_AM_EXIT_ON_KEY 0x1135
#define CONIC_PIX_TRACKPAD_AM_EXIT_ON_KEY 72
#define CONIC_PID_TRACKPAD_TAP_TO_CLICK 0x1140
#define CONIC_PIX_TRACKPAD_TAP_TO_CLICK 73
#define CONIC_PID_TRACKPAD_TYPING_BLOCK_MS 0x1141
#define CONIC_PIX_TRACKPAD_TYPING_BLOCK_MS 74
#define CONIC_PID_TRACKPAD_TWO_FINGER_SCROLL 0x1142
#define CONIC_PIX_TRACKPAD_TWO_FINGER_SCROLL 75
#define CONIC_PID_STICK_ENABLED 0x1200
#define CONIC_PIX_STICK_ENABLED 76
#define CONIC_PID_STICK_SWAP_XY 0x1201
#define CONIC_PIX_STICK_SWAP_XY 77
#define CONIC_PID_STICK_INVERT_X 0x1202
#define CONIC_PIX_STICK_INVERT_X 78
#define CONIC_PID_STICK_INVERT_Y 0x1203
#define CONIC_PIX_STICK_INVERT_Y 79
#define CONIC_PID_STICK_ROTATION_DEG 0x1204
#define CONIC_PIX_STICK_ROTATION_DEG 80
#define CONIC_PID_STICK_SCALE_X 0x1205
#define CONIC_PIX_STICK_SCALE_X 81
#define CONIC_PID_STICK_SCALE_Y 0x1206
#define CONIC_PIX_STICK_SCALE_Y 82
#define CONIC_PID_STICK_SMOOTHING 0x1207
#define CONIC_PIX_STICK_SMOOTHING 83
#define CONIC_PID_STICK_ACCEL_ENABLED 0x1208
#define CONIC_PIX_STICK_ACCEL_ENABLED 84
#define CONIC_PID_STICK_ACCEL_0 0x1210
#define CONIC_PIX_STICK_ACCEL_0 85
#define CONIC_PID_STICK_ACCEL_1 0x1211
#define CONIC_PIX_STICK_ACCEL_1 86
#define CONIC_PID_STICK_ACCEL_2 0x1212
#define CONIC_PIX_STICK_ACCEL_2 87
#define CONIC_PID_STICK_ACCEL_3 0x1213
#define CONIC_PIX_STICK_ACCEL_3 88
#define CONIC_PID_STICK_ACCEL_4 0x1214
#define CONIC_PIX_STICK_ACCEL_4 89
#define CONIC_PID_STICK_ACCEL_5 0x1215
#define CONIC_PIX_STICK_ACCEL_5 90
#define CONIC_PID_STICK_ACCEL_6 0x1216
#define CONIC_PIX_STICK_ACCEL_6 91
#define CONIC_PID_STICK_ACCEL_7 0x1217
#define CONIC_PIX_STICK_ACCEL_7 92
#define CONIC_PID_STICK_CURSOR_SPEED 0x1220
#define CONIC_PIX_STICK_CURSOR_SPEED 93
#define CONIC_PID_STICK_SCROLL_COUNTS 0x1221
#define CONIC_PIX_STICK_SCROLL_COUNTS 94
#define CONIC_PID_STICK_SCROLL_INVERT_V 0x1222
#define CONIC_PIX_STICK_SCROLL_INVERT_V 95
#define CONIC_PID_STICK_SCROLL_INVERT_H 0x1223
#define CONIC_PIX_STICK_SCROLL_INVERT_H 96
#define CONIC_PID_STICK_AXIS_LOCK 0x1224
#define CONIC_PIX_STICK_AXIS_LOCK 97
#define CONIC_PID_STICK_INERTIA 0x1225
#define CONIC_PIX_STICK_INERTIA 98
#define CONIC_PID_STICK_INERTIA_GLIDE 0x1226
#define CONIC_PIX_STICK_INERTIA_GLIDE 99
#define CONIC_PID_STICK_AIM_SPEED 0x1227
#define CONIC_PIX_STICK_AIM_SPEED 100
#define CONIC_PID_STICK_BOOST_SPEED 0x1228
#define CONIC_PIX_STICK_BOOST_SPEED 101
#define CONIC_PID_STICK_MODE 0x1229
#define CONIC_PIX_STICK_MODE 102
#define CONIC_PID_STICK_CENTER_X_MV 0x1240
#define CONIC_PIX_STICK_CENTER_X_MV 103
#define CONIC_PID_STICK_CENTER_Y_MV 0x1241
#define CONIC_PIX_STICK_CENTER_Y_MV 104
#define CONIC_PID_STICK_RANGE_LEFT_MV 0x1242
#define CONIC_PIX_STICK_RANGE_LEFT_MV 105
#define CONIC_PID_STICK_RANGE_RIGHT_MV 0x1243
#define CONIC_PIX_STICK_RANGE_RIGHT_MV 106
#define CONIC_PID_STICK_RANGE_UP_MV 0x1244
#define CONIC_PIX_STICK_RANGE_UP_MV 107
#define CONIC_PID_STICK_RANGE_DOWN_MV 0x1245
#define CONIC_PIX_STICK_RANGE_DOWN_MV 108
#define CONIC_PID_STICK_INNER_DEADZONE 0x1246
#define CONIC_PIX_STICK_INNER_DEADZONE 109
#define CONIC_PID_STICK_OUTER_DEADZONE 0x1247
#define CONIC_PIX_STICK_OUTER_DEADZONE 110
#define CONIC_PID_STICK_CURVE 0x1248
#define CONIC_PIX_STICK_CURVE 111
#define CONIC_PID_STICK_RECENTER_ON_BOOT 0x1249
#define CONIC_PIX_STICK_RECENTER_ON_BOOT 112
#define CONIC_PID_STICK_KEY_DIRECTIONS 0x124A
#define CONIC_PIX_STICK_KEY_DIRECTIONS 113
#define CONIC_PID_STICK_KEY_THRESHOLD 0x124B
#define CONIC_PIX_STICK_KEY_THRESHOLD 114
#define CONIC_PID_ROLLER_ENABLED 0x2000
#define CONIC_PIX_ROLLER_ENABLED 115
#define CONIC_PID_ROLLER_INVERT 0x2001
#define CONIC_PIX_ROLLER_INVERT 116
#define CONIC_PID_ROLLER_DEBOUNCE_MS 0x2002
#define CONIC_PIX_ROLLER_DEBOUNCE_MS 117
#define CONIC_PID_ROLLER_DETENTS 0x2003
#define CONIC_PIX_ROLLER_DETENTS 118
#define CONIC_PID_ROLLER_ACCEL 0x2004
#define CONIC_PIX_ROLLER_ACCEL 119
#define CONIC_PID_ROLLER_ACCEL_MAX 0x2005
#define CONIC_PIX_ROLLER_ACCEL_MAX 120
#define CONIC_PID_WHEEL_ENABLED 0x2100
#define CONIC_PIX_WHEEL_ENABLED 121
#define CONIC_PID_WHEEL_INVERT 0x2101
#define CONIC_PIX_WHEEL_INVERT 122
#define CONIC_PID_WHEEL_DEBOUNCE_MS 0x2102
#define CONIC_PIX_WHEEL_DEBOUNCE_MS 123
#define CONIC_PID_WHEEL_DETENTS 0x2103
#define CONIC_PIX_WHEEL_DETENTS 124
#define CONIC_PID_WHEEL_ACCEL 0x2104
#define CONIC_PIX_WHEEL_ACCEL 125
#define CONIC_PID_WHEEL_ACCEL_MAX 0x2105
#define CONIC_PIX_WHEEL_ACCEL_MAX 126

typedef struct {
    uint16_t id;
    uint8_t type;
    uint8_t flags;
    int32_t min;
    int32_t max;
    int32_t def;
    int32_t step;
} conic_param_desc;

/* 表 */
#define CONIC_TABLE_COUNT 9
#define CONIC_TABLE_COMBO 1
#define CONIC_TABLE_COMBO_COUNT 32
#define CONIC_TABLE_COMBO_ENTRY_MIN 28
#define CONIC_TABLE_COMBO_ENTRY_MAX 28
#define CONIC_T_COMBO_FLAGS_OFF 0
#define CONIC_T_COMBO_FLAGS_ENABLED (1u << 0)
#define CONIC_T_COMBO_FLAGS_SLOW_RELEASE (1u << 1)
#define CONIC_T_COMBO_KEY_COUNT_OFF 1
#define CONIC_T_COMBO_KEYS_OFF 2
#define CONIC_T_COMBO_KEYS_STRIDE 1
#define CONIC_T_COMBO_BINDING_OFF 10
#define CONIC_T_COMBO_TIMEOUT_MS_OFF 20
#define CONIC_T_COMBO_PRIOR_IDLE_MS_OFF 22
#define CONIC_T_COMBO_LAYERS_OFF 24
#define CONIC_TABLE_MACRO 2
#define CONIC_TABLE_MACRO_COUNT 32
#define CONIC_TABLE_MACRO_ENTRY_MIN 5
#define CONIC_TABLE_MACRO_ENTRY_MAX 225
#define CONIC_T_MACRO_WAIT_MS_OFF 0
#define CONIC_T_MACRO_TAP_MS_OFF 2
#define CONIC_T_MACRO_STEP_COUNT_OFF 4
#define CONIC_T_MACRO_STEPS_OFF 5
#define CONIC_T_MACRO_STEPS_STRIDE 11
#define CONIC_T_MACRO_STEPS_KIND_OFF 0
#define CONIC_T_MACRO_STEPS_BINDING_OFF 1
#define CONIC_TABLE_HOLD_TAP 3
#define CONIC_TABLE_HOLD_TAP_COUNT 8
#define CONIC_TABLE_HOLD_TAP_ENTRY_MIN 7
#define CONIC_TABLE_HOLD_TAP_ENTRY_MAX 7
#define CONIC_T_HOLD_TAP_FLAVOR_OFF 0
#define CONIC_T_HOLD_TAP_TAPPING_TERM_MS_OFF 1
#define CONIC_T_HOLD_TAP_QUICK_TAP_MS_OFF 3
#define CONIC_T_HOLD_TAP_PRIOR_IDLE_MS_OFF 5
#define CONIC_TABLE_KEY_TIMING 4
#define CONIC_TABLE_KEY_TIMING_COUNT 62
#define CONIC_TABLE_KEY_TIMING_ENTRY_MIN 2
#define CONIC_TABLE_KEY_TIMING_ENTRY_MAX 2
#define CONIC_T_KEY_TIMING_TAPPING_TERM_MS_OFF 0
#define CONIC_TABLE_TAP_DANCE 5
#define CONIC_TABLE_TAP_DANCE_COUNT 16
#define CONIC_TABLE_TAP_DANCE_ENTRY_MIN 32
#define CONIC_TABLE_TAP_DANCE_ENTRY_MAX 32
#define CONIC_T_TAP_DANCE_TAP1_OFF 0
#define CONIC_T_TAP_DANCE_TAP2_OFF 10
#define CONIC_T_TAP_DANCE_TAP3_OFF 20
#define CONIC_T_TAP_DANCE_TERM_MS_OFF 30
#define CONIC_TABLE_MOD_MORPH 6
#define CONIC_TABLE_MOD_MORPH_COUNT 16
#define CONIC_TABLE_MOD_MORPH_ENTRY_MIN 22
#define CONIC_TABLE_MOD_MORPH_ENTRY_MAX 22
#define CONIC_T_MOD_MORPH_FLAGS_OFF 0
#define CONIC_T_MOD_MORPH_FLAGS_ENABLED (1u << 0)
#define CONIC_T_MOD_MORPH_FLAGS_KEEP_MODS (1u << 1)
#define CONIC_T_MOD_MORPH_MODS_OFF 1
#define CONIC_T_MOD_MORPH_NORMAL_OFF 2
#define CONIC_T_MOD_MORPH_MORPHED_OFF 12
#define CONIC_TABLE_DEVICE_LAYER 7
#define CONIC_TABLE_DEVICE_LAYER_COUNT 36
#define CONIC_TABLE_DEVICE_LAYER_ENTRY_MIN 3
#define CONIC_TABLE_DEVICE_LAYER_ENTRY_MAX 3
#define CONIC_T_DEVICE_LAYER_MODE_OFF 0
#define CONIC_T_DEVICE_LAYER_SPEED_OFF 1
#define CONIC_TABLE_STICK_KEYS 8
#define CONIC_TABLE_STICK_KEYS_COUNT 12
#define CONIC_TABLE_STICK_KEYS_ENTRY_MIN 80
#define CONIC_TABLE_STICK_KEYS_ENTRY_MAX 80
#define CONIC_T_STICK_KEYS_DIRS_OFF 0
#define CONIC_T_STICK_KEYS_DIRS_STRIDE 10
#define CONIC_TABLE_ENCODER_LAYER 9
#define CONIC_TABLE_ENCODER_LAYER_COUNT 24
#define CONIC_TABLE_ENCODER_LAYER_ENTRY_MIN 20
#define CONIC_TABLE_ENCODER_LAYER_ENTRY_MAX 20
#define CONIC_T_ENCODER_LAYER_CW_OFF 0
#define CONIC_T_ENCODER_LAYER_CCW_OFF 10
#define CONIC_TABLE_DATA_BYTES 10688
#define CONIC_TABLE_ENTRY_TOTAL 238

#define CONIC_FT_U8 1
#define CONIC_FT_I8 2
#define CONIC_FT_U16 3
#define CONIC_FT_I16 4
#define CONIC_FT_U32 5
#define CONIC_FT_I32 6
#define CONIC_FT_BINDING 7
#define CONIC_FT_STRUCT 8

typedef struct {
    uint16_t offset;   /* 1件の先頭から（親が struct ならその1つ分の先頭から） */
    uint8_t type;      /* CONIC_FT_* */
    int8_t parent;     /* 親の struct の位置（-1 = 上の段） */
    uint16_t count;    /* 並びの数（並びでなければ 1） */
    uint16_t stride;   /* 並びの1つ分の大きさ */
    int8_t count_field;/* 長さを決める項目の位置（-1 = 決まった長さ） */
    int64_t min;
    int64_t max;
} conic_field_desc;

typedef struct {
    uint8_t id;
    uint16_t count;
    uint16_t entry_min;
    uint16_t entry_max;
    uint32_t data_offset;   /* 表の置き場の中の先頭 */
    uint16_t entry_base;    /* 全部の表を通した1件目の通し番号 */
    uint8_t field_first;
    uint8_t field_count;
    uint16_t template_offset; /* conic_table_blob の中の1件の既定 */
    uint16_t template_len;
} conic_table_desc;

typedef struct {
    uint8_t table;
    uint16_t index;
    uint16_t offset; /* conic_table_blob の中 */
    uint16_t len;
} conic_table_default;

#ifdef CONIC_SCHEMA_DEFINE_TABLES
static const conic_param_desc conic_param_descs[CONIC_PARAM_COUNT] = {
    {0x0100, 0, 1, 0, 240, 30, 1}, /* system_sleep_timeout_min */
    {0x0101, 0, 5, 5, 3600, 30, 1}, /* system_idle_timeout_s */
    {0x0102, 1, 1, 0, 1, 1, 1}, /* system_security_lock */
    {0x0200, 0, 0, 50, 1000, 200, 1}, /* typing_tap_dance_term_ms */
    {0x0201, 0, 0, 10, 500, 50, 1}, /* typing_combo_timeout_ms */
    {0x0202, 0, 0, 100, 10000, 1000, 1}, /* typing_sticky_release_ms */
    {0x1000, 1, 0, 0, 1, 1, 1}, /* trackball_enabled */
    {0x1001, 1, 0, 0, 1, 0, 1}, /* trackball_swap_xy */
    {0x1002, 1, 0, 0, 1, 0, 1}, /* trackball_invert_x */
    {0x1003, 1, 0, 0, 1, 0, 1}, /* trackball_invert_y */
    {0x1004, 0, 0, -180, 180, 0, 1}, /* trackball_rotation_deg */
    {0x1005, 0, 0, 10, 10000, 1000, 1}, /* trackball_scale_x */
    {0x1006, 0, 0, 10, 10000, 1000, 1}, /* trackball_scale_y */
    {0x1007, 0, 0, 0, 3, 0, 1}, /* trackball_smoothing */
    {0x1008, 1, 0, 0, 1, 0, 1}, /* trackball_accel_enabled */
    {0x1010, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_0 */
    {0x1011, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_1 */
    {0x1012, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_2 */
    {0x1013, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_3 */
    {0x1014, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_4 */
    {0x1015, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_5 */
    {0x1016, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_6 */
    {0x1017, 0, 0, 100, 10000, 1000, 1}, /* trackball_accel_7 */
    {0x1020, 0, 0, 10, 10000, 1000, 1}, /* trackball_cursor_speed */
    {0x1021, 0, 0, 1, 256, 8, 1}, /* trackball_scroll_counts */
    {0x1022, 1, 0, 0, 1, 0, 1}, /* trackball_scroll_invert_v */
    {0x1023, 1, 0, 0, 1, 0, 1}, /* trackball_scroll_invert_h */
    {0x1024, 1, 0, 0, 1, 0, 1}, /* trackball_axis_lock */
    {0x1025, 1, 0, 0, 1, 0, 1}, /* trackball_inertia */
    {0x1026, 0, 0, 0, 2, 1, 1}, /* trackball_inertia_glide */
    {0x1027, 0, 0, 50, 1000, 250, 1}, /* trackball_aim_speed */
    {0x1028, 0, 0, 1000, 8000, 2000, 1}, /* trackball_boost_speed */
    {0x1029, 2, 0, 0, 3, 0, 1}, /* trackball_mode */
    {0x1030, 1, 0, 0, 1, 1, 1}, /* trackball_am_enabled */
    {0x1031, 0, 0, 0, 11, 7, 1}, /* trackball_am_layer */
    {0x1032, 0, 0, 100, 10000, 700, 1}, /* trackball_am_timeout_ms */
    {0x1033, 0, 0, 0, 2000, 0, 1}, /* trackball_am_prior_idle_ms */
    {0x1034, 0, 0, 0, 1000, 0, 1}, /* trackball_am_threshold */
    {0x1035, 1, 0, 0, 1, 0, 1}, /* trackball_am_exit_on_key */
    {0x1040, 0, 0, 200, 3200, 800, 200}, /* trackball_cpi */
    {0x1100, 1, 0, 0, 1, 1, 1}, /* trackpad_enabled */
    {0x1101, 1, 0, 0, 1, 0, 1}, /* trackpad_swap_xy */
    {0x1102, 1, 0, 0, 1, 0, 1}, /* trackpad_invert_x */
    {0x1103, 1, 0, 0, 1, 0, 1}, /* trackpad_invert_y */
    {0x1104, 0, 0, -180, 180, 0, 1}, /* trackpad_rotation_deg */
    {0x1105, 0, 0, 10, 10000, 1000, 1}, /* trackpad_scale_x */
    {0x1106, 0, 0, 10, 10000, 1000, 1}, /* trackpad_scale_y */
    {0x1107, 0, 0, 0, 3, 0, 1}, /* trackpad_smoothing */
    {0x1108, 1, 0, 0, 1, 0, 1}, /* trackpad_accel_enabled */
    {0x1110, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_0 */
    {0x1111, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_1 */
    {0x1112, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_2 */
    {0x1113, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_3 */
    {0x1114, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_4 */
    {0x1115, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_5 */
    {0x1116, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_6 */
    {0x1117, 0, 0, 100, 10000, 1000, 1}, /* trackpad_accel_7 */
    {0x1120, 0, 0, 10, 10000, 1000, 1}, /* trackpad_cursor_speed */
    {0x1121, 0, 0, 1, 256, 1, 1}, /* trackpad_scroll_counts */
    {0x1122, 1, 0, 0, 1, 0, 1}, /* trackpad_scroll_invert_v */
    {0x1123, 1, 0, 0, 1, 0, 1}, /* trackpad_scroll_invert_h */
    {0x1124, 1, 0, 0, 1, 0, 1}, /* trackpad_axis_lock */
    {0x1125, 1, 0, 0, 1, 0, 1}, /* trackpad_inertia */
    {0x1126, 0, 0, 0, 2, 1, 1}, /* trackpad_inertia_glide */
    {0x1127, 0, 0, 50, 1000, 250, 1}, /* trackpad_aim_speed */
    {0x1128, 0, 0, 1000, 8000, 2000, 1}, /* trackpad_boost_speed */
    {0x1129, 2, 0, 0, 3, 0, 1}, /* trackpad_mode */
    {0x1130, 1, 0, 0, 1, 0, 1}, /* trackpad_am_enabled */
    {0x1131, 0, 0, 0, 11, 7, 1}, /* trackpad_am_layer */
    {0x1132, 0, 0, 100, 10000, 700, 1}, /* trackpad_am_timeout_ms */
    {0x1133, 0, 0, 0, 2000, 0, 1}, /* trackpad_am_prior_idle_ms */
    {0x1134, 0, 0, 0, 1000, 0, 1}, /* trackpad_am_threshold */
    {0x1135, 1, 0, 0, 1, 0, 1}, /* trackpad_am_exit_on_key */
    {0x1140, 1, 0, 0, 1, 1, 1}, /* trackpad_tap_to_click */
    {0x1141, 0, 0, 0, 2000, 0, 1}, /* trackpad_typing_block_ms */
    {0x1142, 0, 0, 10, 10000, 1000, 1}, /* trackpad_two_finger_scroll */
    {0x1200, 1, 0, 0, 1, 1, 1}, /* stick_enabled */
    {0x1201, 1, 0, 0, 1, 0, 1}, /* stick_swap_xy */
    {0x1202, 1, 0, 0, 1, 1, 1}, /* stick_invert_x */
    {0x1203, 1, 0, 0, 1, 1, 1}, /* stick_invert_y */
    {0x1204, 0, 0, -180, 180, 0, 1}, /* stick_rotation_deg */
    {0x1205, 0, 0, 10, 10000, 1000, 1}, /* stick_scale_x */
    {0x1206, 0, 0, 10, 10000, 1000, 1}, /* stick_scale_y */
    {0x1207, 0, 0, 0, 3, 0, 1}, /* stick_smoothing */
    {0x1208, 1, 0, 0, 1, 0, 1}, /* stick_accel_enabled */
    {0x1210, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_0 */
    {0x1211, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_1 */
    {0x1212, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_2 */
    {0x1213, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_3 */
    {0x1214, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_4 */
    {0x1215, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_5 */
    {0x1216, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_6 */
    {0x1217, 0, 0, 100, 10000, 1000, 1}, /* stick_accel_7 */
    {0x1220, 0, 0, 10, 10000, 1000, 1}, /* stick_cursor_speed */
    {0x1221, 0, 0, 1, 256, 1, 1}, /* stick_scroll_counts */
    {0x1222, 1, 0, 0, 1, 0, 1}, /* stick_scroll_invert_v */
    {0x1223, 1, 0, 0, 1, 0, 1}, /* stick_scroll_invert_h */
    {0x1224, 1, 0, 0, 1, 0, 1}, /* stick_axis_lock */
    {0x1225, 1, 0, 0, 1, 0, 1}, /* stick_inertia */
    {0x1226, 0, 0, 0, 2, 1, 1}, /* stick_inertia_glide */
    {0x1227, 0, 0, 50, 1000, 250, 1}, /* stick_aim_speed */
    {0x1228, 0, 0, 1000, 8000, 2000, 1}, /* stick_boost_speed */
    {0x1229, 2, 0, 0, 3, 1, 1}, /* stick_mode */
    {0x1240, 0, 0, -800, 800, 0, 1}, /* stick_center_x_mv */
    {0x1241, 0, 0, -800, 800, 0, 1}, /* stick_center_y_mv */
    {0x1242, 0, 0, 100, 3300, 1600, 1}, /* stick_range_left_mv */
    {0x1243, 0, 0, 100, 3300, 1600, 1}, /* stick_range_right_mv */
    {0x1244, 0, 0, 100, 3300, 1600, 1}, /* stick_range_up_mv */
    {0x1245, 0, 0, 100, 3300, 1600, 1}, /* stick_range_down_mv */
    {0x1246, 0, 0, 0, 500, 75, 1}, /* stick_inner_deadzone */
    {0x1247, 0, 0, 0, 500, 0, 1}, /* stick_outer_deadzone */
    {0x1248, 0, 0, 200, 5000, 1000, 1}, /* stick_curve */
    {0x1249, 1, 0, 0, 1, 0, 1}, /* stick_recenter_on_boot */
    {0x124A, 0, 0, 4, 8, 4, 4}, /* stick_key_directions */
    {0x124B, 0, 0, 100, 1000, 500, 1}, /* stick_key_threshold */
    {0x2000, 1, 0, 0, 1, 1, 1}, /* roller_enabled */
    {0x2001, 1, 0, 0, 1, 0, 1}, /* roller_invert */
    {0x2002, 0, 0, 0, 100, 0, 1}, /* roller_debounce_ms */
    {0x2003, 0, 0, 1, 10, 1, 1}, /* roller_detents */
    {0x2004, 1, 0, 0, 1, 0, 1}, /* roller_accel */
    {0x2005, 0, 0, 1, 10, 4, 1}, /* roller_accel_max */
    {0x2100, 1, 0, 0, 1, 1, 1}, /* wheel_enabled */
    {0x2101, 1, 0, 0, 1, 0, 1}, /* wheel_invert */
    {0x2102, 0, 0, 0, 100, 0, 1}, /* wheel_debounce_ms */
    {0x2103, 0, 0, 1, 10, 1, 1}, /* wheel_detents */
    {0x2104, 1, 0, 0, 1, 0, 1}, /* wheel_accel */
    {0x2105, 0, 0, 1, 10, 4, 1}, /* wheel_accel_max */
};
#endif

/* ロックの下のパラメーター（定義の "lock": true）。ロック中は値を変えられない */
static inline bool conic_param_needs_unlock(uint16_t id) {
    switch (id) {
    case 0x0102: /* system_security_lock */
    case 0x1029: /* trackball_mode */
    case 0x1031: /* trackball_am_layer */
    case 0x1129: /* trackpad_mode */
    case 0x1131: /* trackpad_am_layer */
    case 0x1229: /* stick_mode */
        return true;
    default:
        return false;
    }
}

/* 予約のパラメーター（定義の "reserved": true・PARAM_DESC の flags の bit 2）。受けて覚えるが、ファームウェアは使っていない */
static inline bool conic_param_is_reserved(uint16_t id) {
    switch (id) {
    case 0x0101: /* system_idle_timeout_s */
        return true;
    default:
        return false;
    }
}

#ifdef CONIC_SCHEMA_DEFINE_TABLES
#define CONIC_FIELD_DESC_COUNT 31
static const conic_field_desc conic_field_descs[CONIC_FIELD_DESC_COUNT] = {
    {0, 1, -1, 1, 1, -1, 0LL, 3LL}, /* flags */
    {1, 1, -1, 1, 1, -1, 0LL, 8LL}, /* key_count */
    {2, 1, -1, 8, 1, -1, 0LL, 255LL}, /* keys */
    {10, 7, -1, 1, 10, -1, 0LL, 0LL}, /* binding */
    {20, 3, -1, 1, 2, -1, 0LL, 1000LL}, /* timeout_ms */
    {22, 3, -1, 1, 2, -1, 0LL, 5000LL}, /* prior_idle_ms */
    {24, 5, -1, 1, 4, -1, 0LL, 4294967295LL}, /* layers */
    {0, 3, -1, 1, 2, -1, 0LL, 5000LL}, /* wait_ms */
    {2, 3, -1, 1, 2, -1, 0LL, 5000LL}, /* tap_ms */
    {4, 1, -1, 1, 1, -1, 0LL, 20LL}, /* step_count */
    {5, 8, -1, 20, 11, 2, 0LL, 0LL}, /* steps */
    {0, 1, 3, 1, 1, -1, 0LL, 4LL}, /* kind */
    {1, 7, 3, 1, 10, -1, 0LL, 0LL}, /* binding */
    {0, 1, -1, 1, 1, -1, 0LL, 3LL}, /* flavor */
    {1, 3, -1, 1, 2, -1, 50LL, 2000LL}, /* tapping_term_ms */
    {3, 3, -1, 1, 2, -1, 0LL, 2000LL}, /* quick_tap_ms */
    {5, 3, -1, 1, 2, -1, 0LL, 2000LL}, /* prior_idle_ms */
    {0, 3, -1, 1, 2, -1, 0LL, 2000LL}, /* tapping_term_ms */
    {0, 7, -1, 1, 10, -1, 0LL, 0LL}, /* tap1 */
    {10, 7, -1, 1, 10, -1, 0LL, 0LL}, /* tap2 */
    {20, 7, -1, 1, 10, -1, 0LL, 0LL}, /* tap3 */
    {30, 3, -1, 1, 2, -1, 0LL, 1000LL}, /* term_ms */
    {0, 1, -1, 1, 1, -1, 0LL, 3LL}, /* flags */
    {1, 1, -1, 1, 1, -1, 0LL, 255LL}, /* mods */
    {2, 7, -1, 1, 10, -1, 0LL, 0LL}, /* normal */
    {12, 7, -1, 1, 10, -1, 0LL, 0LL}, /* morphed */
    {0, 1, -1, 1, 1, -1, 0LL, 4LL}, /* mode */
    {1, 3, -1, 1, 2, -1, 0LL, 10000LL}, /* speed */
    {0, 7, -1, 8, 10, -1, 0LL, 0LL}, /* dirs */
    {0, 7, -1, 1, 10, -1, 0LL, 0LL}, /* cw */
    {10, 7, -1, 1, 10, -1, 0LL, 0LL}, /* ccw */
};

static const conic_table_desc conic_table_descs[CONIC_TABLE_COUNT] = {
    {1, 32, 28, 28, 0, 0, 0, 7, 0, 28}, /* combo */
    {2, 32, 5, 225, 896, 32, 7, 6, 28, 5}, /* macro */
    {3, 8, 7, 7, 8096, 64, 13, 4, 33, 7}, /* hold_tap */
    {4, 62, 2, 2, 8152, 72, 17, 1, 54, 2}, /* key_timing */
    {5, 16, 32, 32, 8276, 134, 18, 4, 56, 32}, /* tap_dance */
    {6, 16, 22, 22, 8788, 150, 22, 4, 88, 22}, /* mod_morph */
    {7, 36, 3, 3, 9140, 166, 26, 2, 110, 3}, /* device_layer */
    {8, 12, 80, 80, 9248, 202, 28, 1, 119, 80}, /* stick_keys */
    {9, 24, 20, 20, 10208, 214, 29, 2, 199, 20}, /* encoder_layer */
};

#define CONIC_TABLE_BLOB_BYTES 219
static const uint8_t conic_table_blob[CONIC_TABLE_BLOB_BYTES] = {
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x1E, 0x00,
    0x00, 0x00, 0xC8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xC8, 0x00, 0x96, 0x00, 0x00, 0x00, 0x02,
    0xC8, 0x00, 0x96, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x22, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x00, 0x00, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF,
    0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

#define CONIC_TABLE_DEFAULT_COUNT 4
static const conic_table_default conic_table_defaults[CONIC_TABLE_DEFAULT_COUNT] = {
    {3, 0, 40, 7},
    {3, 1, 47, 7},
    {7, 6, 113, 3},
    {7, 30, 116, 3},
};
#endif /* CONIC_SCHEMA_DEFINE_TABLES */

#endif /* CONIC_SCHEMA_H */
