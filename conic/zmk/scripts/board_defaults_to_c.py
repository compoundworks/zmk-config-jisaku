#!/usr/bin/env python3
"""config/jisaku.keymap のコンボ・マクロ・エンコーダーを、ZMK 用の板の既定（conic_board_defaults）の C にする。

conic/tools/keymap_to_c.py（練習の相手用・別の人の担当）の読み取りと符号化をそのまま使い、
behavior の番号だけを「ZMK の devicetree のノードの名前」に置き換える。番号（local id）は組み立ての時には
決まらない（settings の表で決まる）ので、起動時に名前から引いて書き込む（src/board_defaults.c）。

  python3 conic/zmk/scripts/board_defaults_to_c.py          conic/zmk/gen/board_defaults_data.c を作る
  python3 conic/zmk/scripts/board_defaults_to_c.py --check  作った物が keymap と合っているかだけ確かめる
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CONIC = HERE.parent.parent
sys.path.insert(0, str(CONIC / "tools"))
import gen  # noqa: E402
import keymap_to_c  # noqa: E402

OUT = HERE.parent / "gen" / "board_defaults_data.c"

# 練習の相手の名前 → ZMK の device の名前（devicetree のノードの名前。app/dts/behaviors/*.dtsi）
ZMK_NAME = {
    "kp": "key_press", "mt": "mod_tap", "lt": "layer_tap", "mo": "momentary_layer", "tog": "toggle_layer",
    "to": "to_layer", "sl": "sticky_layer", "sk": "sticky_key", "trans": "transparent", "none": "none",
    "mkp": "mouse_key_press", "msc": "mouse_scroll", "mmv": "mouse_move", "bt": "bluetooth", "out": "outputs",
    "sys_reset": "sysreset", "bootloader": "bootload", "caps_word": "caps_word", "key_repeat": "key_repeat",
}
SIM_NAME = {i: n for n, i in keymap_to_c.BEH_ID.items()}


def binding_offsets(table: int, data: bytes) -> list[int]:
    """1件の中の binding（behavior u16 + param1 u32 + param2 u32）の behavior の位置"""
    if table == 1:  # combo: 10:binding
        return [10]
    if table == 2:  # macro: 5:steps[step_count]{kind u8, binding}
        return [5 + 11 * i + 1 for i in range(data[4])]
    if table == 9:  # encoder_layer: 0:cw / 10:ccw
        return [0, 10]
    if table == 3:  # hold_tap: no binding
        return []
    raise ValueError(f"表{table} の binding の位置を知らない")


def render() -> str:
    model = gen.load()
    macros, combos, sensors, _layers = keymap_to_c.parse(keymap_to_c.KEYMAP.read_text())
    entries = []
    for i, (n, timeout, keys, b) in enumerate(combos):
        entries.append((1, i, n, gen.encode_entry(model, "combo", {
            "flags": 1, "key_count": len(keys), "keys": keys + [255] * (8 - len(keys)),
            "binding": b, "timeout_ms": timeout})))
    for i, (n, steps) in enumerate(macros):
        entries.append((2, i, n, gen.encode_entry(model, "macro", {
            "step_count": len(steps), "steps": [{"kind": 0, "binding": s} for s in steps]})))
    # 表3 #2 = AIM・速くするの長押し（&conic_aim_tap・&conic_boost_tap、conic/zmk/dts/conic_typing_pointer.dtsi）。
    # 型は hold-preferred: 押している間ずっと効かせたい物（ポインターを遅く・速く）なので、200ms を待たずに
    # 別のキーが押されたら長押しに決める。quick_tap 0: 続けて押すのも長押しとして使う（&mt の 150 は文字の連打のため）。
    # #0 (&conic_mod_tap) = balanced 200/150、#1 (&conic_layer_tap) = tap-preferred 200/150 は定義の既定（conic_link.json）
    entries.append((3, 2, "AIM / boost hold-tap", gen.encode_entry(model, "hold_tap", {
        "flavor": 0, "tapping_term_ms": 200, "quick_tap_ms": 0, "prior_idle_ms": 0})))
    for enc, sname in enumerate(("scroll_v", "scroll_h")):
        cw, ccw = sensors[sname]
        entries.append((9, enc * model["consts"]["LAYER_CAPACITY"], f"{sname} (layer 0)",
                        gen.encode_entry(model, "encoder_layer", {"cw": cw, "ccw": ccw})))

    names: list[str] = []
    L = ["/* 作った物（conic/zmk/scripts/board_defaults_to_c.py が config/jisaku.keymap から作った）。手で直さない。",
         " * behavior の欄（2 バイト）は names[] の番号。起動時に src/board_defaults.c が ZMK の local id に書き換える。 */",
         '#include "../src/board_defaults.h"', ""]
    patches = []
    for k, (t, i, n, data) in enumerate(entries):
        data = bytearray(data)
        for off in binding_offsets(t, data):
            sim_id = data[off] | (data[off + 1] << 8)
            if sim_id == 0xFFFF:
                continue
            zname = ZMK_NAME[SIM_NAME[sim_id]]
            if zname not in names:
                names.append(zname)
            ni = names.index(zname)
            data[off], data[off + 1] = ni & 0xFF, ni >> 8
            patches.append((k, off))
        entries[k] = (t, i, n, bytes(data))
    L.append(f"const char *const conic_bd_names[] = {{{', '.join(chr(34) + x + chr(34) for x in names)}}};")
    L.append(f"const size_t conic_bd_name_count = {len(names)};")
    L.append("")
    for k, (t, i, n, data) in enumerate(entries):
        L.append(f"static const uint8_t bd_{k}[] = {{ /* 表{t} #{i} {n} */")
        L.append("    " + ", ".join(f"0x{x:02X}" for x in data))
        L.append("};")
    L.append("const struct conic_bd_entry conic_bd_entries[] = {")
    for k, (t, i, n, data) in enumerate(entries):
        L.append(f"    {{{t}, {i}, {len(data)}, bd_{k}}},")
    L.append("};")
    L.append(f"const size_t conic_bd_entry_count = {len(entries)};")
    L.append("const struct conic_bd_patch conic_bd_patches[] = {")
    for k, off in patches:
        L.append(f"    {{{k}, {off}}},")
    L.append("};")
    L.append(f"const size_t conic_bd_patch_count = {len(patches)};")
    return "\n".join(L) + "\n"


def main(argv: list[str]) -> int:
    out = render()
    if "--check" in argv:
        ok = OUT.exists() and OUT.read_text() == out
        print("board defaults --check: 合っている" if ok else f"keymap と合わない: {OUT}", file=sys.stdout if ok else sys.stderr)
        return 0 if ok else 1
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(out)
    print(f"board defaults: {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
