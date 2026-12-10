#!/usr/bin/env python3
"""Writes conic/zmk/tests/typing-* (keymap, conf, patterns, expected snapshot).
Run: python3 conic/zmk/tests/gen_typing_tests.py  (the expected records are written by hand below,
with the reason for each one next to the events).
"""
from pathlib import Path
T = Path(__file__).resolve().parent
COLS = 8

def rc(pos): return divmod(pos, COLS)

HDR = """/*
 * {title}
 * Run on Linux / GitHub Actions only (native_posix_64 does not build on macOS):
 *   ZMK_EXTRA_MODULES=<zmk-config> ZMK_SRC_DIR=zmk/app zmk/app/run-test.sh conic/zmk/tests/{name}
 * 8 x 8 mock matrix, position = row * 8 + column (the same numbers as config/jisaku.keymap).
 */
#include <dt-bindings/zmk/keys.h>
#include <behaviors.dtsi>
#include <dt-bindings/zmk/kscan_mock.h>
"""

def keymap(title, name, layers, events, includes="", nodes=""):
    """events: (PRESS|RELEASE, position, ms to wait BEFORE this event)."""
    out = [HDR.format(title=title, name=name), includes]
    out.append("/ {")
    if nodes:
        out.append(nodes)
    out.append("    keymap {\n        compatible = \"zmk,keymap\";\n")
    for i, layer in enumerate(layers):
        b = [layer.get(p, "&none") for p in range(64)]
        out.append(f"        layer_{i} {{\n            bindings = <")
        for r in range(8):
            out.append("                " + " ".join(f"{x:<22}" for x in b[r*8:(r+1)*8]).rstrip())
        out.append("            >;\n        };\n")
    out.append("    };\n};\n")
    # The lists above give each event's delay BEFORE it. The mock wants the delay AFTER each event
    # (kscan_mock.c schedules the next event with the msec of the one it just sent; the first
    # event's msec is also the wait before it). A leading &none press/release (position 63) gives
    # 1 s for boot (and for the conic core to start) before the first real event.
    full = [("PRESS", 63, 0), ("RELEASE", 63, 1000)] + list(events)
    ev = []
    for i, (kind, pos, _) in enumerate(full):
        after = full[i + 1][2] if i + 1 < len(full) else 500
        r, c = rc(pos)
        ev.append(f"        ZMK_MOCK_{kind}({r},{c},{after})")
    out.append("&kscan {\n    rows = <8>;\n    columns = <8>;\n    events = <\n" + "\n".join(ev) + "\n    >;\n};\n")
    return "\n".join(out)

def tap(pos, hold=30, before=300):
    return [("PRESS", pos, before), ("RELEASE", pos, hold)]

def line(st, code, imp=0):
    return f"{st}: usage_page 0x07 keycode 0x{code:02X} implicit_mods 0x{imp:02X} explicit_mods 0x00"
def tp(code, imp=0): return [line("pressed", code, imp), line("released", code, imp)]

END = [("PRESS", 63, 500), ("RELEASE", 63, 500)]  # &none, lets a running macro finish
PATTERNS = "s/.*hid_listener_keycode_//p\n"
CONF_CONIC = """CONFIG_CONIC=y
CONFIG_CONIC_CENTRAL=y
CONFIG_CONIC_CORE=y
CONFIG_CONIC_TYPING=y
# no flash on native_posix: settings work in RAM only (the core still starts at the settings commit)
CONFIG_SETTINGS=y
CONFIG_SETTINGS_NONE=y
"""

# HID usage ids
A,B,C,D,E,F,G,H,I,J,K = 0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E
X,Z = 0x1B, 0x1D
L, R = 0x0F, 0x15
N1,N2,N6,N7 = 0x1E,0x1F,0x23,0x24
N9,N0 = 0x26,0x27
ESC,DEL,LEFT,LBKT,RBKT,SQT = 0x29,0x4C,0x50,0x2F,0x30,0x34
LSHFT,LGUI,LANG2 = 0xE1,0xE3,0x91

def write(name, keymap_text, conf, snapshot):
    d = T / name
    d.mkdir(parents=True, exist_ok=True)
    (d / "native_posix_64.keymap").write_text(keymap_text)
    if conf:
        (d / "native_posix_64.conf").write_text(conf)
    (d / "events.patterns").write_text(PATTERNS)
    (d / "keycode_events.snapshot").write_text("\n".join(snapshot) + "\n")

# ------------------------------------------------------------------ (a) defaults: ZMK vs conic
base = {0: "&mt LGUI LANG2", 1: "&lt 1 N1", 6: "&kp N6", 14: "&kp A", 15: "&kp B", 16: "&kp C",
        20: "&kp D", 21: "&kp E"}
layer1 = {6: "&kp N7"}
ev_a = []
ev_a += [("PRESS", 20, 1000), ("PRESS", 21, 10), ("RELEASE", 20, 10), ("RELEASE", 21, 10)]   # ESC
ev_a += [("PRESS", 15, 300), ("PRESS", 16, 10), ("RELEASE", 15, 10), ("RELEASE", 16, 10)]    # DEL
ev_a += [("PRESS", 14, 300), ("PRESS", 15, 10), ("RELEASE", 14, 10), ("RELEASE", 15, 10)]    # LG(Z)
ev_a += tap(20, hold=100)                                                                    # D (combo timeout)
ev_a += tap(0, hold=100)                                                                     # mt tap
ev_a += tap(0, hold=300)                                                                     # mt hold (timer)
ev_a += [("PRESS", 0, 300), ("PRESS", 6, 50), ("RELEASE", 6, 50), ("RELEASE", 0, 50)]       # mt balanced interrupt
ev_a += [("PRESS", 1, 300), ("PRESS", 6, 300), ("RELEASE", 6, 30), ("RELEASE", 1, 30)]      # lt hold -> layer 1
ev_a += tap(1, hold=50)                                                                      # lt tap
ev_a += tap(3, before=300) + tap(4, before=300) + tap(5, before=300)                         # macros
ev_a += END
snap_a = (tp(ESC) + tp(DEL) + tp(Z, 0x08) + tp(D) + tp(LANG2) + tp(LGUI)
          + [line("pressed", LGUI), line("pressed", N6), line("released", N6), line("released", LGUI)]
          + tp(N7) + tp(N1)
          + tp(N9, 2) + tp(N0, 2) + tp(LEFT)
          + tp(LBKT) + tp(RBKT) + tp(LEFT)
          + tp(SQT, 2) + tp(SQT, 2) + tp(LEFT))

zmk_nodes = """    macros {
        m_paren: m_paren { compatible = "zmk,behavior-macro"; #binding-cells = <0>; bindings = <&kp LPAR &kp RPAR &kp LEFT>; };
        m_square: m_square { compatible = "zmk,behavior-macro"; #binding-cells = <0>; bindings = <&kp LBKT &kp RBKT &kp LEFT>; };
        m_dquote: m_dquote { compatible = "zmk,behavior-macro"; #binding-cells = <0>; bindings = <&kp DQT &kp DQT &kp LEFT>; };
    };

    combos {
        compatible = "zmk,combos";
        combo_esc { timeout-ms = <50>; key-positions = <20 21>; bindings = <&kp ESC>; };
        combo_del { timeout-ms = <50>; key-positions = <15 16>; bindings = <&kp DEL>; };
        combo_undo { timeout-ms = <50>; key-positions = <14 15>; bindings = <&kp LG(Z)>; };
    };
"""
zmk_inc = """
/* ZMK's own behaviors with the values config/jisaku.keymap had before conic (2026-12-10) */
&lt {
    tapping-term-ms = <200>;
    quick-tap-ms = <150>;
};

&mt {
    flavor = "balanced";
    tapping-term-ms = <200>;
    quick-tap-ms = <150>;
};
"""
write("typing-default-zmk",
      keymap("typing (a), ZMK side: the combos, macros, &mt, &lt config/jisaku.keymap had before conic. "
             "Same events and expected record as typing-default-conic.",
             "typing-default-zmk", [{**base, 3: "&m_paren", 4: "&m_square", 5: "&m_dquote"}, layer1],
             ev_a, zmk_inc, zmk_nodes), None, snap_a)
conic_inc = "#include <conic_typing.dtsi>\n"
base_c = {**base, 0: "&conic_mod_tap LGUI LANG2", 1: "&conic_layer_tap 1 N1"}
write("typing-default-conic",
      keymap("typing (a), conic side: the same as typing-default-zmk, from the conic board defaults "
             "(conic/zmk/gen/board_defaults_data.c = config/jisaku.keymap) and table 3's defaults.",
             "typing-default-conic", [{**base_c, 3: "&conic_macro 0", 4: "&conic_macro 1", 5: "&conic_macro 2"}, layer1],
             ev_a, conic_inc), CONF_CONIC, snap_a)

# ------------------------------------------------------------------ (a) sticky key / layer: ZMK vs conic
ev_s = []
# position 22 is in no board-default combo (14, 15, 16, 20, 21 are), so A is not delayed on either side
ev_s += tap(0, before=300) + tap(22, before=100)    # one-shot Shift -> Shift A
ev_s += tap(0, before=300) + tap(22, before=1200)   # timed out (1000): Shift alone, then a
ev_s += tap(1, before=300) + tap(6, before=100)     # one-shot layer 1 -> N7 (quick-release)
ev_s += tap(6, before=300)                          # layer 1 is off again -> N6
ev_s += END
snap_s = ([line("pressed", LSHFT), line("pressed", A), line("released", A), line("released", LSHFT)]
          + tp(LSHFT) + tp(A) + tp(N7) + tp(N6))
for side, sk, sl in (("zmk", "&sk LSHFT", "&sl 1"), ("conic", "&conic_sticky_key LSHFT", "&conic_sticky_layer 1")):
    write(f"typing-sticky-{side}",
          keymap(f"typing (a) sticky, {side} side: one-shot Shift and one-shot layer with the default "
                 "release time (1000 ms). Same events and expected record as the other side.",
                 f"typing-sticky-{side}", [{0: sk, 1: sl, 6: "&kp N6", 22: "&kp A"}, {6: "&kp N7"}],
                 ev_s, "" if side == "zmk" else conic_inc), None if side == "zmk" else CONF_CONIC, snap_s)

# ------------------------------------------------------------------ (b) table changes take effect
TEST_NODE = """    behaviors {
        conic_test: conic_test {
            compatible = "conic,behavior-test-table";
            #binding-cells = <1>;
        };
        /* table 3 #2 (the AIM / boost hold-tap's entry) with &kp on both sides. The devicetree
         * values differ from the board default on purpose (balanced 400): the record shows the
         * table's hold-preferred 200 (conic/zmk/gen/board_defaults_data.c) is what runs. */
        ht2: ht2 {
            compatible = "conic,behavior-hold-tap";
            #binding-cells = <2>;
            conic-hold-tap = <2>;
            flavor = "balanced";
            tapping-term-ms = <400>;
            bindings = <&kp>, <&kp>;
        };
    };
"""
CONF_TEST = CONF_CONIC + "CONFIG_CONIC_TYPING_TEST=y\n"
def tk(n): return 48 + n  # &conic_test n at position 48 + n
lb = {0: "&conic_mod_tap LGUI LANG2", 2: "&conic_mod_tap LSHFT N2", 3: "&conic_macro 5", 4: "&conic_tap_dance 0",
      5: "&conic_mod_morph 0", 6: "&kp N6", 7: "&kp LSHFT", 8: "&kp Q", 9: "&kp W",
      10: "&conic_macro 8", 11: "&conic_sticky_key LSHFT", 12: "&ht2 LSHFT N2",
      20: "&kp D", 21: "&kp E"}
for n in range(1, 13):
    lb[tk(n)] = f"&conic_test {n}"
Q, W = 0x14, 0x1A

ev_b = [("PRESS", 63, 1000), ("RELEASE", 63, 10)]
# table 3 #2 board default = hold-preferred 200 / quick-tap 0
ev_b += tap(12, hold=300)                   # 300 > 200 -> hold (DT 400 would be a tap)
ev_b += [("PRESS", 12, 300), ("PRESS", 6, 50), ("RELEASE", 12, 50), ("RELEASE", 6, 50)]
#   another key pressed -> hold at once (hold-preferred); balanced would wait and give a tap
ev_b += tap(2, hold=300)                    # key 2 &mt: hold (200ms)
ev_b += tap(tk(6))                          # table 4 #2 = 400
ev_b += tap(2, hold=300)                    # now a tap
ev_b += tap(0, hold=300)                    # &mt hold (200ms)
ev_b += tap(tk(1))                          # table 3 #0 term 400
ev_b += tap(0, hold=300)                    # now a tap
ev_b += [("PRESS", 20, 300), ("PRESS", 21, 10), ("RELEASE", 20, 10), ("RELEASE", 21, 10)]  # ESC
ev_b += tap(tk(2))                          # combo 0 = 8+9 -> X
ev_b += [("PRESS", 20, 300), ("PRESS", 21, 10), ("RELEASE", 20, 10), ("RELEASE", 21, 10)]  # D E
ev_b += [("PRESS", 8, 300), ("PRESS", 9, 10), ("RELEASE", 8, 10), ("RELEASE", 9, 10)]      # X
ev_b += tap(tk(3))                          # tap dance 0 = A / B
ev_b += tap(4, hold=50)                     # single -> A (by the timer)
ev_b += [("PRESS", 4, 400), ("RELEASE", 4, 50), ("PRESS", 4, 50), ("RELEASE", 4, 50)]      # double -> B
ev_b += tap(tk(4))                          # mod-morph 0 = C / Shift D
ev_b += tap(5, before=400)                  # C
ev_b += [("PRESS", 7, 300), ("PRESS", 5, 30), ("RELEASE", 5, 30), ("RELEASE", 7, 30)]      # Shift -> D
ev_b += tap(tk(5))                          # macros 5 -> 6 -> 7
ev_b += tap(3)                              # E F G
# sticky key: release time = parameter typing_sticky_release_ms (default 1000)
ev_b += tap(11, before=500) + tap(20, before=500)   # 500 < 1000: Shift is still on for D
ev_b += tap(tk(12), before=1500)                    # parameter -> 300
ev_b += tap(11, before=300) + tap(20, before=500)   # 500 > 300: Shift is released first
ev_b += END
snap_b = (tp(LSHFT)
          + [line("pressed", LSHFT), line("pressed", N6), line("released", LSHFT), line("released", N6)]
          + tp(LSHFT) + tp(N2) + tp(LGUI) + tp(LANG2) + tp(ESC)
          + [line("pressed", D), line("pressed", E), line("released", D), line("released", E)]
          + tp(X) + tp(A) + tp(B) + tp(C)
          + [line("pressed", LSHFT), line("pressed", D), line("released", D), line("released", LSHFT)]
          + tp(E) + tp(F) + tp(G)
          + [line("pressed", LSHFT), line("pressed", D), line("released", D), line("released", LSHFT)]
          + tp(LSHFT) + tp(D))
write("typing-table-change",
      keymap("typing (b): writing the tables at run time (&conic_test N = what the Conic app writes, "
             "see src/typing_test.c) changes hold-tap times, combos, tap-dance, mod-morph and macro CALL.",
             "typing-table-change", [lb], ev_b, conic_inc, TEST_NODE), CONF_TEST, snap_b)

# ------------------------------------------------------------------ (c) table changes while held
ev_c = [("PRESS", 63, 1000), ("RELEASE", 63, 10)]
ev_c += tap(tk(4))                          # mod-morph 0 = C / Shift D
ev_c += [("PRESS", 20, 300), ("PRESS", 21, 10)]                     # combo ESC held
ev_c += [("PRESS", tk(7), 50), ("RELEASE", tk(7), 30)]              # combo 0 disabled while held
ev_c += [("RELEASE", 20, 50), ("RELEASE", 21, 10)]                  # ESC released
ev_c += tap(20, hold=100)                                           # now plain D
ev_c += [("PRESS", 7, 300), ("PRESS", 5, 30)]                       # Shift + mod-morph -> D held
ev_c += [("PRESS", tk(8), 50), ("RELEASE", tk(8), 30)]              # mod-morph 0 = H / I while held
ev_c += [("RELEASE", 5, 50), ("RELEASE", 7, 30)]                    # D released
ev_c += [("PRESS", 0, 300)]                                         # &mt held -> LGUI (200ms)
ev_c += [("PRESS", tk(11), 300), ("RELEASE", tk(11), 30)]           # table 3 #0 changed while held
ev_c += [("RELEASE", 0, 30)]                                        # LGUI released
ev_c += tap(tk(9))                                                  # macro 8 = PRESS J, WAIT 300, RELEASE J
ev_c += [("PRESS", 10, 300), ("RELEASE", 10, 20)]                   # J down
ev_c += [("PRESS", tk(10), 80), ("RELEASE", tk(10), 30)]            # macro 8 rewritten while running
ev_c += tap(10, before=500)                                         # macro 8 = TAP K
ev_c += END
snap_c = (tp(ESC) + tp(D)
          + [line("pressed", LSHFT), line("pressed", D), line("released", D), line("released", LSHFT)]
          + tp(LGUI) + tp(J) + tp(K))
write("typing-change-while-held",
      keymap("typing (c): changing the tables while a combo, a mod-morph, a hold-tap or a macro holds a "
             "key never leaves the key down.",
             "typing-change-while-held", [lb], ev_c, conic_inc, TEST_NODE), CONF_TEST, snap_c)
# ------------------------------------------------------------------ storage version (glue's settings names)
O_, L_, N_ = 0x12, 0x0F, 0x11   # answers of &conic_test: O = OK / true, L = LOCKED, N = other
write("conic-storage-version",
      keymap("conic storage: entries read at boot by their settings names (\"ver\", \"p/<id>\"). "
             "13: this version -> the parameter is taken (O). 14: another version -> nothing is read, "
             "the parameter is back to its default and STATUS's 'dropped at boot' mark is set (O).",
             "conic-storage-version", [{0: "&conic_test 13", 1: "&conic_test 14"}],
             tap(0) + tap(1) + END, conic_inc, TEST_NODE), CONF_TEST, tp(O_) + tp(O_))

# ------------------------------------------------------------------ lock (ZMK Studio's lock)
CONF_LOCK = CONF_TEST + """# ZMK Studio's lock (not implied on native_posix); no transport is needed for the lock itself
CONFIG_ZMK_STUDIO=y
CONFIG_ZMK_STUDIO_LOCKING=y
"""
# &studio_unlock at 33 = config/jisaku.keymap's place (layer "F キーと Bluetooth", right hand row 3, 2nd key)
lk_base = {8: "&kp Q", 9: "&kp W", 13: "&kp A",
           40: "&conic_test 20", 41: "&conic_test 21", 42: "&conic_test 22", 43: "&conic_test 23",
           44: "&conic_test 24", 45: "&conic_test 25", 46: "&conic_test 28", 47: "&conic_test 29",
           48: "&conic_test 30", 49: "&conic_test 31", 50: "&conic_test 32", 51: "&conic_test 33",
           52: "&conic_test 34", 53: "&conic_test 35", 54: "&conic_test 37", 55: "&conic_test 38"}
lk = {**lk_base, 33: "&studio_unlock"}
both = lambda: [("PRESS", 8, 300), ("PRESS", 9, 10), ("RELEASE", 8, 10), ("RELEASE", 9, 10)]
ev_l = (tap(40) + tap(13) + tap(41) + both() + tap(42)        # locked: KM_SET, TABLE_SET, REBOOT refused
        + tap(47) + tap(48)                                    # am_layer refused, am_enabled passes
        + tap(52) + tap(53)                                    # BT_SELECT, OUTPUT_SELECT refused
        + tap(33)                                              # &studio_unlock
        + tap(40) + tap(13) + tap(41) + both()                 # now they pass: A -> Z, 8+9 -> X
        + tap(46) + tap(40)                                    # HELLO closes the lock
        + tap(33) + tap(45) + tap(40)                          # open, port closed -> locked again
        + tap(43) + tap(40) + tap(45) + tap(40)                # security_lock = 0: passes, stays open
        + tap(46) + tap(40)                                    #   and HELLO does not close it
        + tap(44) + tap(40)                                    # security_lock 0 -> 1: closed at once
        + tap(49) + tap(50) + tap(40)                          # saved 0, current 1: DISCARD refused, still locked
        + tap(51) + tap(40)                                    # glue told "0" while locked: still locked
        + tap(33) + tap(40)                                    # open again
        + tap(54) + tap(55)                                    # port closed + KM_SET right after: LOCKED
        + END)
snap_l = (tp(L_) + tp(A) + tp(L_) + [line("pressed", Q), line("pressed", W), line("released", Q), line("released", W)]
          + tp(L_)
          + tp(L_) + tp(O_)
          + tp(L_) + tp(L_)
          + tp(O_) + tp(Z) + tp(O_) + tp(X)
          + tp(O_) + tp(L_)
          + tp(L_)
          + tp(O_) + tp(O_) + tp(O_)
          + tp(O_) + tp(O_)
          + tp(O_) + tp(L_)
          + tp(O_) + tp(L_) + tp(L_)
          + tp(O_) + tp(L_)
          + tp(O_)
          + tp(O_) + tp(L_))
# ZMK Studio needs a physical layout (app/src/physical_layouts.c BUILD_ASSERT): 8 x 8, the same
# positions (row * 8 + column) through a row-major matrix transform
PHYS_INC = "#include <dt-bindings/zmk/matrix_transform.h>\n#include <physical_layouts.dtsi>\n"
PHYS_NODES = ("""    chosen {
        zmk,physical-layout = &test_layout;
    };

    test_transform: test_transform {
        compatible = "zmk,matrix-transform";
        rows = <8>;
        columns = <8>;
        map = <""" + " ".join(f"RC({r},{c})" for r in range(8) for c in range(8)) + """>;
    };

    test_layout: test_layout {
        compatible = "zmk,physical-layout";
        display-name = "Test 8x8";
        transform = <&test_transform>;
        keys = """ + ", ".join(f"<&key_physical_attrs 100 100 {c * 100} {r * 100} 0 0 0>"
                               for r in range(8) for c in range(8)) + """;
    };
""")
write("conic-lock",
      keymap("conic lock = ZMK Studio's lock: KM_SET / TABLE_SET / REBOOT / BT_SELECT / OUTPUT_SELECT and the "
             "auto-mouse layer answer LOCKED until &studio_unlock; HELLO and the Conic Link port closing lock again, "
             "security_lock = 0 lets everything through, 0 -> 1 locks at once, DISCARD does not open it.",
             "conic-lock", [lk], ev_l, PHYS_INC + conic_inc, PHYS_NODES + TEST_NODE), CONF_LOCK, snap_l)
write("conic-lock-max-unlocked",
      keymap("conic lock: an absolute limit (CONFIG_CONIC_LOCK_MAX_UNLOCKED_S, 3 s here, 1800 s on the keyboard) "
             "closes the lock after it opened, whatever came in between.",
             "conic-lock-max-unlocked", [lk], tap(33) + tap(40) + tap(40, before=3500) + END,
             PHYS_INC + conic_inc, PHYS_NODES + TEST_NODE),
      CONF_LOCK + "CONFIG_CONIC_LOCK_MAX_UNLOCKED_S=3\n", tp(O_) + tp(L_))
write("conic-lock-no-unlock-key",
      keymap("conic lock without &studio_unlock anywhere in the keymap: nobody could open it, so the lock is "
             "not used (security_lock keeps its value 1): KM_SET passes, HELLO does not close anything.",
             "conic-lock-no-unlock-key", [lk_base], tap(40) + tap(13) + tap(46) + tap(40) + END,
             PHYS_INC + conic_inc, PHYS_NODES + TEST_NODE), CONF_LOCK, tp(O_) + tp(Z) + tp(O_) + tp(O_))

# ------------------------------------------------------------------ the Bluetooth link's queue (no Bluetooth here)
write("conic-link-ble-queue",
      keymap("conic Bluetooth link: the send queue takes whole frames or nothing, keeps their order, and is cut "
             "into ATT MTU - 3 pieces; a piece that could not be sent is sent again (link_ble_queue.c).",
             "conic-link-ble-queue", [{40: "&conic_test 36"}], tap(40) + END, conic_inc, TEST_NODE),
      CONF_TEST, tp(O_))

# ------------------------------------------------------------------ a combo with a click key, counted once
CONF_POINT = CONF_TEST + "CONFIG_ZMK_POINTING=y\n"
ck = {8: "&mkp MB1", 9: "&kp W", 10: "&kp E", 11: "&kp R", 40: "&conic_test 26", 41: "&conic_test 27"}
ev_k = (tap(40)                                                       # combo 9+8+10 -> X
        + [("PRESS", 9, 300), ("PRESS", 8, 10), ("PRESS", 11, 10)]    # 11 breaks the combo: 8 is raised again
        + [("RELEASE", 9, 10), ("RELEASE", 8, 10), ("RELEASE", 11, 10)]
        + tap(41) + END)                                              # O = no click key counted as held
snap_k = ([line("pressed", W), line("pressed", R), line("released", W), line("released", R)] + tp(O_))
write("conic-keys-combo-click",
      keymap("conic_keys counts a key the conic combo raises again only once: after a combo with a click "
             "key fails and its keys are released, no click key is counted as held (auto-mouse layer can leave).",
             "conic-keys-combo-click", [ck], ev_k, "#include <dt-bindings/zmk/pointing.h>\n" + conic_inc, TEST_NODE),
      CONF_POINT, snap_k)
print("ok")
