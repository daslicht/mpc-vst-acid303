#!/usr/bin/env python3
"""Offline check of the skin's radio switches against vst/params.json.

Every radio group in skins/TUI.json (Button entries with numButtonsInGroup > 1, bound to a Parameter N) must name a
parameter that has options, must cover the buttons 0 .. N-1 once each, and N must equal the parameter's option count;
the skin's replacementStrings must have an entry for that parameter with exactly those options, in the same order. (The
MPC learns the step count of a parameter only from replacementStrings; without it the host treats the parameter as
continuous and a segment tap can land between steps.) Every replacementStrings entry must also name a parameter with
options and list exactly those options.

  python3 tools/check_skin.py [skins folder]      (default: skins)
"""
import json
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def param_index(handle):
    """N for a 'Parameter N' handle, else None."""
    parts = str(handle).split()
    if len(parts) == 2 and parts[0] == "Parameter" and parts[1].isdigit():
        return int(parts[1])
    return None


def buttons(tui, defs):
    """(handle, buttonId, numButtonsInGroup) for every Button under the tabs, resolving handle remapping and local components."""
    out = []

    def walk(entry, remap, depth):
        data = entry["componentData"]
        typ = data["type"]
        local = dict(remap)                             # handles the parent scope already maps stay mapped
        for r in entry.get("handle remapping", {}).get("map", []):
            local[r["key"]] = remap.get(r["value"], r["value"])
        if typ == "Button":
            bd = data["data"]
            handle = local.get(bd.get("handleName", "Data"), bd.get("handleName", "Data"))
            out.append((handle, bd.get("buttonId", 1), bd.get("numButtonsInGroup", 1)))
        elif typ in defs and depth < 8:
            for child in defs[typ]["componentsData"]:
                walk(child, local, depth + 1)

    for tab in tui["pageData"]["tabs"]:
        for entry in tab["componentDefinition"]["componentsData"]:
            walk(entry, {}, 0)
    return out


def check(skins_dir):
    errors = []
    with open(os.path.join(ROOT, "vst/params.lock")) as f:
        lock = [line.strip() for line in f if line.strip()]
    with open(os.path.join(ROOT, "vst/params.json")) as f:
        by_key = {p["key"]: p for p in json.load(f)["params"]}
    with open(os.path.join(skins_dir, "TUI.json")) as f:
        tui = json.load(f)
    page = tui["pageData"]
    defs = {d["key"]: d["value"] for d in page["componentDefinitions"]["localComponentDefinitions"]}
    if page["componentDefinitions"].get("importFiles"):
        errors.append("componentDefinitions.importFiles is not empty: this check does not read imported components")

    strings = {}
    for r in page.get("replacementStrings", []):
        key = r.get("key", "")
        if key in strings:
            errors.append("replacementStrings: %s listed twice" % key)
        strings[key] = r.get("value")

    groups = {}                                         # handle -> [(buttonId, numButtonsInGroup)] of its radio buttons
    for handle, button_id, n in buttons(tui, defs):
        if n > 1:                                       # n == 1 is a toggle, not a radio group
            groups.setdefault(handle, []).append((button_id, n))

    def order(handle):
        i = param_index(handle)
        return (i is None, i if i is not None else 0, str(handle))

    for handle in sorted(set(groups) | set(strings), key=order):
        i = param_index(handle)
        if i is None or i >= len(lock):
            errors.append("%s: not a parameter of this plugin (it has %d parameters)" % (handle, len(lock)))
            continue
        name = lock[i]
        opts = list(by_key.get(name, {}).get("options") or [])
        if handle in groups:
            got = sorted(groups[handle])
            if not opts:
                errors.append("%s (%s): radio group %s, but the parameter has no options" % (handle, name, got))
            elif [b for b, _ in got] != list(range(len(opts))) or any(m != len(opts) for _, m in got):
                errors.append("%s (%s): radio buttons %s, numButtonsInGroup %d; the parameter has %d options"
                              % (handle, name, [b for b, _ in got], max(m for _, m in got), len(opts)))
            if handle not in strings:
                errors.append("%s (%s): radio group has no replacementStrings entry" % (handle, name))
        if handle in strings:
            value = strings[handle]
            if not opts:
                errors.append("replacementStrings %s (%s): the parameter has no options" % (handle, name))
            elif not isinstance(value, list) or value != opts:
                errors.append("replacementStrings %s (%s): %r, the parameter's options are %r" % (handle, name, value, opts))

    if errors:
        for e in errors:
            print("FAIL   " + e)
        return False
    print("OK     TUI.json: %d radio switches, each with a replacementStrings entry matching its options (%s)"
          % (len(groups), ", ".join("%s: %d" % (h, len(strings[h])) for h in sorted(groups, key=order))))
    return True


def main():
    skins = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "skins")
    return 0 if check(skins) else 1


if __name__ == "__main__":
    sys.exit(main())
