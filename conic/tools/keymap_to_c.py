#!/usr/bin/env python3
"""今の jisaku.keymap を読み、練習の相手（conic/sim）の初期の割り当てを C の表にする。手で写さない。

  python3 tools/keymap_to_c.py            sim/gen/keymap_default.c を作る
  python3 tools/keymap_to_c.py --check    作った物が keymap と合っているかだけ確かめる

keys.h などの数は、ZMK のヘッダーを C のプリプロセッサー（clang -E）に通して求める。
ZMK のソースの場所は環境変数 ZMK_APP（無ければ ~/conic-fw/zmk/app）。
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen

ROOT = Path(__file__).resolve().parent.parent
KEYMAP = ROOT.parent / "config" / "jisaku.keymap"
OUT = ROOT / "sim" / "gen" / "keymap_default.c"
ZMK_APP = Path(os.environ.get("ZMK_APP", str(Path.home() / "conic-fw" / "zmk" / "app")))
ZEPHYR = Path(os.environ.get("ZEPHYR_BASE", str(ZMK_APP.parent.parent / "zephyr")))

# 練習の相手が答える behavior の一覧（番号 = 並びの位置。名前はファームウェアを更新しても変えない）
BEHAVIORS = [
    ("kp", 1), ("mt", 2), ("lt", 2), ("mo", 1), ("tog", 1), ("to", 1), ("sl", 1), ("sk", 1),
    ("trans", 0), ("none", 0), ("mkp", 1), ("msc", 1), ("mmv", 1), ("bt", 2), ("out", 1),
    ("sys_reset", 0), ("bootloader", 0), ("caps_word", 0), ("key_repeat", 0),
    ("conic_macro", 1), ("conic_tap_dance", 1), ("conic_mod_morph", 1), ("conic_aim", 0), ("conic_boost", 0),
]
BEH_ID = {name: i for i, (name, _) in enumerate(BEHAVIORS)}
PARAMS = dict(BEHAVIORS)


def preprocess(text: str) -> str:
    text = "\n".join(line for line in text.splitlines() if "behaviors.dtsi" not in line)
    text = re.sub(r"^(\s*)#([a-z-]+-cells)", r"\1\2", text, flags=re.M)  # devicetree の #binding-cells は指示ではない
    clang = os.environ.get("CC_PP", "clang")
    proc = subprocess.run([clang, "-E", "-P", "-x", "c", "-I", str(ZMK_APP / "include"),
                           "-I", str(ZEPHYR / "include"), "-"],
                          input=text, capture_output=True, text=True, check=True)
    return proc.stdout


def safe_eval(expr: str) -> int:
    expr = re.sub(r"(?<=[0-9a-fA-F])[uU]?[lL]{1,2}\b|(?<=[0-9])[uU]\b", "", expr)  # 1UL などの C の後ろ付き
    if not re.fullmatch(r"[0-9a-fA-FxX()|&<>~+\-* \t]+", expr):
        raise ValueError(f"数にできない: {expr!r}")
    return int(eval(expr, {"__builtins__": {}}, {})) & 0xFFFFFFFF  # noqa: S307（数と記号だけ）


def split_exprs(s: str) -> list[str]:
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch.isspace() and depth == 0:
            if cur:
                out.append(cur)
            cur = ""
        else:
            cur += ch
    if cur:
        out.append(cur)
    return out


def parse_bindings(text: str, macros: dict[str, int]):
    result = []
    text = re.sub(r">\s*,\s*<", " ", text)  # <&a>, <&b> の並び
    groups: list[list[str]] = []
    for tok in split_exprs(text.strip()):
        if re.match(r"&[A-Za-z_]", tok):
            groups.append([tok[1:]])
        elif groups:
            groups[-1].append(tok)
        else:
            raise ValueError(f"& で始まらない: {tok}")
    for toks in groups:
        name, args = toks[0], [safe_eval(t) for t in toks[1:]]
        if name in macros:
            result.append((BEH_ID["conic_macro"], macros[name], 0))
            continue
        if name not in BEH_ID:
            raise ValueError(f"知らない behavior &{name}")
        if len(args) != PARAMS[name]:
            raise ValueError(f"&{name} の引数の数が合わない: {args}")
        args += [0, 0]
        result.append((BEH_ID[name], args[0], args[1]))
    return result


def block(text: str, name: str) -> str:
    m = re.search(r"\b" + name + r"\s*\{", text)
    if not m:
        raise ValueError(f"{name} が無い")
    i, depth = m.end(), 1
    while depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def parse(text: str):
    pp = preprocess(text)
    macros_src = block(pp, "macros")
    macro_names = re.findall(r"(\w+)\s*:\s*\w+\s*\{", macros_src)
    macro_idx = {n: i for i, n in enumerate(macro_names)}
    macros = []
    for n in macro_names:
        body = block(macros_src, n + r"\s*:\s*" + n)
        b = re.search(r"bindings\s*=\s*<(.*?)>\s*;", body, re.DOTALL).group(1)
        macros.append((n, parse_bindings(b, {})))
    combos = []
    for n, body in re.findall(r"(\w+)\s*\{([^{}]*key-positions[^{}]*)\}", block(pp, "combos")):
        timeout = int(re.search(r"timeout-ms\s*=\s*<(\d+)>", body).group(1))
        keys = [int(x) for x in re.search(r"key-positions\s*=\s*<([^>]*)>", body).group(1).split()]
        b = parse_bindings(re.search(r"bindings\s*=\s*<(.*?)>\s*;", body, re.DOTALL).group(1), macro_idx)
        combos.append((n, timeout, keys, b[0]))
    sensors = {}
    beh_src = block(pp, "behaviors")
    for n in ("scroll_v", "scroll_h"):
        body = block(beh_src, n + r"\s*:\s*" + n)
        sensors[n] = parse_bindings(re.search(r"bindings\s*=\s*<(.*?)>\s*;", body, re.DOTALL).group(1), {})
    layers = []
    km = block(pp, "keymap")
    for n, dn, b, sb in re.findall(
            r"(\w+)\s*\{\s*display-name\s*=\s*\"([^\"]*)\"\s*;\s*bindings\s*=\s*<(.*?)>\s*;\s*sensor-bindings\s*=\s*<(.*?)>\s*;",
            km, re.DOTALL):
        bindings = parse_bindings(b, macro_idx)
        if len(bindings) != gen.load()["consts"]["KEY_COUNT"]:
            raise ValueError(f"{n}: キーの数が {len(bindings)}")
        layers.append((n, dn, bindings, sb.split()))
    return macros, combos, sensors, layers


def c_str(s: str) -> str:
    return '"' + "".join(c if c.isascii() and c not in '"\\' else "".join(f"\\x{b:02x}" for b in c.encode()) for c in s) + '"'


def render(macros, combos, sensors, layers) -> str:
    model = gen.load()
    L = ["/* 作った物（tools/keymap_to_c.py が config/jisaku.keymap から作った）。手で直さない。 */",
         '#include "sim_board.h"', ""]
    L.append("const conic_sim_behavior conic_sim_behaviors[CONIC_SIM_BEHAVIOR_COUNT] = {")
    for i, (n, pc) in enumerate(BEHAVIORS):
        L.append(f'    {{{i}, {pc}, "{n}"}},')
    L.append("};")
    L.append("")
    L.append(f"const uint8_t conic_sim_default_layer_count = {len(layers)};")
    L.append("const char *const conic_sim_default_layer_names[CONIC_LAYER_CAPACITY] = {")
    for n, dn, _, _ in layers:
        L.append(f"    {c_str(dn)}, /* {n} */")
    L.append("};")
    L.append("const conic_binding conic_sim_default_keymap[CONIC_LAYER_CAPACITY][CONIC_KEY_COUNT] = {")
    for n, _, bindings, _ in layers:
        L.append(f"    {{ /* {n} */")
        for i in range(0, len(bindings), 6):
            L.append("        " + " ".join(f"{{{b}, 0x{p1:X}u, 0x{p2:X}u}}," for b, p1, p2 in bindings[i:i + 6]))
        L.append("    },")
    L.append("};")
    L.append("")
    entries = []
    for i, (n, timeout, keys, b) in enumerate(combos):
        entries.append((1, i, n, gen.encode_entry(model, "combo", {
            "flags": 1, "key_count": len(keys), "keys": keys + [255] * (8 - len(keys)),
            "binding": b, "timeout_ms": timeout})))
    for i, (n, steps) in enumerate(macros):
        entries.append((2, i, n, gen.encode_entry(model, "macro", {
            "step_count": len(steps), "steps": [{"kind": 0, "binding": s} for s in steps]})))
    for enc, sname in enumerate(("scroll_v", "scroll_h")):
        cw, ccw = sensors[sname]
        entries.append((9, enc * model["consts"]["LAYER_CAPACITY"], f"{sname} (layer 0)",
                        gen.encode_entry(model, "encoder_layer", {"cw": cw, "ccw": ccw})))
    for k, (t, i, n, data) in enumerate(entries):
        L.append(f"static const uint8_t init_{k}[] = {{ /* 表{t} #{i} {n} */")
        L.append("    " + ", ".join(f"0x{x:02X}" for x in data))
        L.append("};")
    L.append("static const conic_table_init inits[] = {")
    for k, (t, i, n, data) in enumerate(entries):
        L.append(f"    {{{t}, {i}, {len(data)}, init_{k}}},")
    L.append("};")
    L.append("const conic_board_defaults conic_sim_board_defaults = {inits, sizeof(inits) / sizeof(inits[0])};")
    return "\n".join(L) + "\n"


def main(argv):
    out = render(*parse(KEYMAP.read_text()))
    if "--check" in argv:
        ok = OUT.exists() and OUT.read_text() == out
        print("keymap --check: 合っている" if ok else f"keymap と合わない: {OUT}（make keymap）", file=sys.stdout if ok else sys.stderr)
        return 0 if ok else 1
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(out)
    print(f"keymap: {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
