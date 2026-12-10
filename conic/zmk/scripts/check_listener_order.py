#!/usr/bin/env python3
"""Check that Conic's position_state_changed listener is linked before ZMK's.

ZMK calls listeners in the order of the `.event_subscription` section (link order).
ZMK_SUBSCRIPTION(mod, ev) emits a symbol `zmk_event_sub_<mod><ev>` in that section,
so sorting those symbols by address gives the call order.

Exit status 1 (fails the build) if conic_keys is not before behavior_hold_tap,
combo or keymap (each only if it is linked).
"""

import argparse
import subprocess
import sys

PREFIX = "zmk_event_sub_"
EVENT = "zmk_position_state_changed"
CONIC = "conic_keys"
MUST_FOLLOW = ("behavior_hold_tap", "combo", "keymap")
# conic typing (src/typing_*.c): the same relative order as ZMK's hold-tap -> combo -> tap-dance,
# all after conic_keys and before keymap (each only if it is linked)
TYPING_CHAIN = ("conic_keys", "conic_hold_tap", "conic_combo", "conic_tap_dance", "keymap")
# keycode_state_changed: ZMK's order is hold-tap -> sticky key -> caps word -> key repeat -> HID.
# conic's hold-tap and sticky key keep that place (the conic combo's keycode listener only
# notes the time and is placed between them; see NOTES.md)
KEYCODE_EVENT = "zmk_keycode_state_changed"
KEYCODE_CHAIN = ("conic_hold_tap", "conic_sticky_key", "behavior_caps_word", "behavior_key_repeat",
                 "hid_listener")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--nm", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--out")
    args = ap.parse_args()

    nm = subprocess.run([args.nm, "-n", args.elf], check=True, capture_output=True, text=True)
    subs = []  # (address, module, event)
    for line in nm.stdout.splitlines():
        parts = line.split()
        if len(parts) != 3 or not parts[2].startswith(PREFIX):
            continue
        rest = parts[2][len(PREFIX):]
        idx = rest.find("zmk_")
        if idx <= 0:
            continue
        subs.append((int(parts[0], 16), rest[:idx], rest[idx:]))
    subs.sort()

    lines = [f"{addr:08x}  {mod:28s} {ev}" for addr, mod, ev in subs]
    order = [mod for _, mod, ev in subs if ev == EVENT]

    report = ["# .event_subscription (address order)", *lines, "",
              f"# {EVENT} listeners in call order", *order, ""]
    ok = True
    if CONIC not in order:
        report.append(f"FAIL: {CONIC} has no {EVENT} subscription")
        ok = False
    else:
        ci = order.index(CONIC)
        for other in MUST_FOLLOW:
            if other not in order:
                report.append(f"skip: {other} not linked")
            elif order.index(other) < ci:
                report.append(f"FAIL: {other} (#{order.index(other)}) is before {CONIC} (#{ci})")
                ok = False
            else:
                report.append(f"ok: {CONIC} (#{ci}) before {other} (#{order.index(other)})")

    chain = [m for m in TYPING_CHAIN if m in order]
    for a_mod, b_mod in zip(chain, chain[1:]):
        if order.index(a_mod) > order.index(b_mod):
            report.append(f"FAIL: {a_mod} (#{order.index(a_mod)}) is after {b_mod} (#{order.index(b_mod)})")
            ok = False
        else:
            report.append(f"ok: {a_mod} before {b_mod}")

    kc_order = [mod for _, mod, ev in subs if ev == KEYCODE_EVENT]
    report += ["", f"# {KEYCODE_EVENT} listeners in call order", *kc_order, ""]
    kc_chain = [m for m in KEYCODE_CHAIN if m in kc_order]
    for a_mod, b_mod in zip(kc_chain, kc_chain[1:]):
        if kc_order.index(a_mod) > kc_order.index(b_mod):
            report.append(f"FAIL: {a_mod} is after {b_mod} ({KEYCODE_EVENT})")
            ok = False
        else:
            report.append(f"ok: {a_mod} before {b_mod} ({KEYCODE_EVENT})")

    text = "\n".join(report) + "\n"
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
    if not ok:
        sys.stderr.write(text)
        sys.stderr.write("conic: listener order check failed (see conic/zmk/NOTES.md, check A)\n")
        return 1
    print(f"conic: listener order ok ({CONIC} is {EVENT} listener #{order.index(CONIC)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
