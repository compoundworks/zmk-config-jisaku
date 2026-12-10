/* 作った物（tools/keymap_to_c.py）。手で直さない。練習の相手の behavior の id（続き番号ではない） */
#ifndef CONIC_SIM_BEHAVIORS_H
#define CONIC_SIM_BEHAVIORS_H

#define CONIC_SIM_BEHAVIOR_COUNT 35
#define CONIC_SIM_BEH_KP 0x20 /* key_press */
#define CONIC_SIM_BEH_KT 0x25 /* key_toggle */
#define CONIC_SIM_BEH_TRANS 0x2A /* transparent */
#define CONIC_SIM_BEH_NONE 0x2F /* none */
#define CONIC_SIM_BEH_MT 0x34 /* mod_tap */
#define CONIC_SIM_BEH_LT 0x39 /* layer_tap */
#define CONIC_SIM_BEH_GRESC 0x3E /* grave_escape */
#define CONIC_SIM_BEH_SK 0x43 /* sticky_key */
#define CONIC_SIM_BEH_SL 0x48 /* sticky_layer */
#define CONIC_SIM_BEH_MO 0x4D /* momentary_layer */
#define CONIC_SIM_BEH_TOG 0x52 /* toggle_layer */
#define CONIC_SIM_BEH_TO 0x57 /* to_layer */
#define CONIC_SIM_BEH_SYS_RESET 0x5C /* sysreset */
#define CONIC_SIM_BEH_BOOTLOADER 0x61 /* bootload */
#define CONIC_SIM_BEH_BT 0x66 /* bluetooth */
#define CONIC_SIM_BEH_OUT 0x6B /* output */
#define CONIC_SIM_BEH_CAPS_WORD 0x70 /* caps_word */
#define CONIC_SIM_BEH_KEY_REPEAT 0x75 /* key_repeat */
#define CONIC_SIM_BEH_MKP 0x7A /* mouse_key_press */
#define CONIC_SIM_BEH_MMV 0x7F /* mouse_move */
#define CONIC_SIM_BEH_MSC 0x84 /* mouse_scroll */
#define CONIC_SIM_BEH_STUDIO_UNLOCK 0x89 /* studio_unlock */
#define CONIC_SIM_BEH_CONIC_AIM 0x8E /* conic_aim */
#define CONIC_SIM_BEH_CONIC_BOOST 0x93 /* conic_boost */
#define CONIC_SIM_BEH_CONIC_ENC 0x98 /* conic_enc */
#define CONIC_SIM_BEH_CONIC_SL 0x9D /* conic_sl */
#define CONIC_SIM_BEH_CONIC_MACRO 0xA2 /* conic_macro */
#define CONIC_SIM_BEH_CONIC_TAP_DANCE 0xA7 /* conic_tap_dance */
#define CONIC_SIM_BEH_CONIC_MOD_MORPH 0xAC /* conic_mod_morph */
#define CONIC_SIM_BEH_CONIC_MOD_TAP 0xB1 /* conic_mod_tap */
#define CONIC_SIM_BEH_CONIC_LAYER_TAP 0xB6 /* conic_layer_tap */
#define CONIC_SIM_BEH_CONIC_AIM_TAP 0xBB /* conic_aim_tap */
#define CONIC_SIM_BEH_CONIC_BOOST_TAP 0xC0 /* conic_boost_tap */
#define CONIC_SIM_BEH_CONIC_STICKY_KEY 0xC5 /* conic_sticky_key */
#define CONIC_SIM_BEH_CONIC_STICKY_LAYER 0xCA /* conic_sticky_layer */

#endif
