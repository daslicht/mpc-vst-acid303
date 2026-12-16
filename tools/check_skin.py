#!/usr/bin/env python3
"""Offline check of the skin: its radio switches against vst/params.json and the local choices (tools/local_params.py),
and its generator output against a golden list.

Switches: every radio group in skins/TUI.json (Button entries with numButtonsInGroup > 1, bound to a Parameter N) must
name a parameter that has options, must cover the buttons 0 .. N-1 once each, and N must equal the parameter's option
count; the skin's replacementStrings must have an entry for that parameter with exactly those options, in the same
order. (The MPC learns the step count of a parameter only from replacementStrings; without it the host treats the
parameter as continuous and a segment tap can land between steps.) Every replacementStrings entry must also name a
parameter with options and list exactly those options.

Focus: every radio group must be placed with acceptsHWFocus "Yes" (the hardware cursor keys and a touch focus it, and
the data wheel then steps through its replacementStrings choices), its component must have an invisible Focus child
that shows WhenFocussed (no highlight, like the knobs and keys), and it must open a local MenuOverlay (Enter Pressed
-> Show Overlay).

Golden reference: every file tools/make_tui.py writes without the Blender render (TUI.json, Q-Links.json, the toggle,
knob, key and button pictures, the clear touch areas) is listed with its SHA-256 in tools/skin_golden.json and must
match it (file bytes, PNG encoding included). The rendered case pictures bg_*.png and browser_images/soundsmode.png are
not in the list. This check does not run the generator: a generator change is caught once the skin is regenerated and
the list is refreshed. After an intentional skin change or a regeneration with another Pillow version, refresh the list
with --update-golden.

  python3 tools/check_skin.py [skins folder]                (default: skins)
  python3 tools/check_skin.py --update-golden [skins folder]
"""
import hashlib
import json
import os
import sys

from local_params import LOCAL_OPTIONS

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
GOLDEN = os.path.join(ROOT, "tools", "skin_golden.json")


def param_index(handle):
    """N for a 'Parameter N' handle, else None."""
    parts = str(handle).split()
    if len(parts) == 2 and parts[0] == "Parameter" and parts[1].isdigit():
        return int(parts[1])
    return None


def buttons(tui, defs):
    """(handle, buttonId, numButtonsInGroup, placed entry id) for every Button under the tabs, resolving handle
    remapping and local components."""
    out = []

    def walk(entry, remap, depth, placed):
        data = entry["componentData"]
        typ = data["type"]
        local = dict(remap)                             # handles the parent scope already maps stay mapped
        for r in entry.get("handle remapping", {}).get("map", []):
            local[r["key"]] = remap.get(r["value"], r["value"])
        placed = placed or entry
        if typ == "Button":
            bd = data["data"]
            handle = local.get(bd.get("handleName", "Data"), bd.get("handleName", "Data"))
            out.append((handle, bd.get("buttonId", 1), bd.get("numButtonsInGroup", 1), id(placed)))
        elif typ in defs and depth < 8:
            for child in defs[typ]["componentsData"]:
                walk(child, local, depth + 1, placed)

    for tab in tui["pageData"]["tabs"]:
        for entry in tab["componentDefinition"]["componentsData"]:
            walk(entry, {}, 0, None)
    return out


def focusable_groups(tui, defs):
    """(handle, placed entry, its component definition) for every radio group under the tabs, once per group."""
    out, seen = [], set()

    def walk(entry, remap, depth, placed):
        data = entry["componentData"]
        typ = data["type"]
        local = dict(remap)
        for r in entry.get("handle remapping", {}).get("map", []):
            local[r["key"]] = remap.get(r["value"], r["value"])
        placed = placed or entry
        if typ == "Button":
            bd = data["data"]
            if bd.get("numButtonsInGroup", 1) > 1:
                handle = local.get(bd.get("handleName", "Data"), bd.get("handleName", "Data"))
                if (handle, id(placed)) not in seen:
                    seen.add((handle, id(placed)))
                    out.append((handle, placed, defs.get(placed["componentData"]["type"])))
        elif typ in defs and depth < 8:
            for child in defs[typ]["componentsData"]:
                walk(child, local, depth + 1, placed)

    for tab in tui["pageData"]["tabs"]:
        for entry in tab["componentDefinition"]["componentsData"]:
            walk(entry, {}, 0, None)
    return out


def generator_files(skins_dir):
    """Relative paths of the files in skins_dir that tools/make_tui.py writes without the Blender render."""
    out = set()
    for root, _, files in os.walk(skins_dir):
        for name in files:
            if name.startswith("."):
                continue
            rel = os.path.relpath(os.path.join(root, name), skins_dir).replace(os.sep, "/")
            if rel not in ("TUI.json", "Q-Links.json") and not name.endswith(".png"):
                continue
            if "/" not in rel and name.startswith("bg_"):
                continue                                # the rendered case (tools/make_acid_skin.py case())
            if rel == "browser_images/soundsmode.png":
                continue                                # cropped from a rendered page
            out.add(rel)
    return out


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 16), b""):
            h.update(block)
    return h.hexdigest()


def check_golden(skins_dir, errors):
    """Compare the generator-written files in skins_dir with tools/skin_golden.json; returns the reference's file count."""
    try:
        with open(GOLDEN) as f:
            data = json.load(f)
        if not isinstance(data, dict) or data.get("version") != 1 or not isinstance(data.get("files"), dict):
            raise ValueError('expected {"version": 1, "files": {...}}')
        golden = data["files"]
        if not all(isinstance(k, str) and isinstance(v, str) for k, v in golden.items()):
            raise ValueError("expected file name -> sha256 strings")
    except (OSError, ValueError) as e:
        errors.append("golden %s: cannot read the reference (%s)" % (os.path.relpath(GOLDEN, ROOT), e))
        return None
    present = generator_files(skins_dir)
    for rel in sorted(set(golden) | present):
        if rel not in golden:
            errors.append("golden %s: in %s, but not in tools/skin_golden.json (run --update-golden after an intentional skin change)"
                          % (rel, skins_dir))
        elif rel not in present:
            errors.append("golden %s: in tools/skin_golden.json, but missing from %s" % (rel, skins_dir))
        else:
            got = sha256(os.path.join(skins_dir, rel))
            if got != golden[rel]:
                errors.append("golden %s: sha256 %s, the golden reference has %s (the skin differs from the generator output:"
                              " regenerate the skin, or run --update-golden after an intentional change)" % (rel, got, golden[rel]))
    return len(golden)


def write_golden(skins_dir):
    """Write the golden list for skins_dir; refuses to overwrite it when skins_dir has no skin."""
    names = sorted(generator_files(skins_dir))
    if "TUI.json" not in names or "Q-Links.json" not in names:
        print("FAIL   golden: %s has no TUI.json and Q-Links.json; the reference is left unchanged" % skins_dir)
        return False
    files = {rel: sha256(os.path.join(skins_dir, rel)) for rel in names}
    with open(GOLDEN, "w") as f:
        json.dump({"version": 1, "files": files}, f, indent=1)
        f.write("\n")
    print("wrote %s: %d generator files" % (os.path.relpath(GOLDEN, ROOT), len(files)))
    return True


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

    groups = {}                                         # (handle, placed entry id) -> [(buttonId, numButtonsInGroup)]
    for handle, button_id, n, placed in buttons(tui, defs):
        if n > 1:                                       # n == 1 is a toggle, not a radio group
            groups.setdefault((handle, placed), []).append((button_id, n))
    overlay_ok = lambda name: any(c["componentData"]["type"] == "MenuOverlay"
                                  for c in defs.get(name, {}).get("componentsData", []))
    for handle, placed, definition in focusable_groups(tui, defs):
        if placed["bounds"].get("acceptsHWFocus") != "Yes":
            errors.append("%s: radio switch is not focusable (acceptsHWFocus %r on its '%s' entry)"
                          % (handle, placed["bounds"].get("acceptsHWFocus"), placed["componentData"]["type"]))
        if definition is None:
            errors.append("%s: radio switch is not a local component definition with Focus and overlay" % handle)
            continue
        children = definition.get("componentsData", [])
        focus = [c for c in children if c["componentData"]["type"] == "Focus"
                 and c["bounds"].get("whenVisible") == "WhenFocussed"]
        if not focus:
            errors.append("%s: radio switch has no Focus child shown WhenFocussed" % handle)
        elif any(c["componentData"]["data"].get("backgroundColour") != "00000000"
                 or c["componentData"]["data"].get("outlineColour") != "00000000"
                 or c["componentData"]["data"].get("outlineThickness", 0) != 0 for c in focus):
            errors.append("%s: radio switch has a visible focus highlight (the Focus child must be transparent, like the knobs and keys)"
                          % handle)
        if not any(a.get("onAction") == "Enter Pressed" and a.get("handler") == "Show Overlay"
                   and overlay_ok(a.get("additionalData")) for a in definition.get("actions", [])):
            errors.append("%s: radio switch has no Enter Pressed -> Show Overlay to a local MenuOverlay" % handle)

    def order(handle):
        i = param_index(handle)
        return (i is None, i if i is not None else 0, str(handle))

    for (handle, _), buttons_ in sorted(groups.items(), key=lambda kv: order(kv[0][0])):
        i = param_index(handle)
        if i is None or i >= len(lock):
            errors.append("%s: not a parameter of this plugin (it has %d parameters)" % (handle, len(lock)))
            continue
        name = lock[i]
        opts = list(by_key.get(name, {}).get("options") or LOCAL_OPTIONS.get(name, []))
        got = sorted(buttons_)
        if not opts:
            errors.append("%s (%s): radio group %s, but the parameter has no options" % (handle, name, got))
        elif [b for b, _ in got] != list(range(len(opts))) or any(m != len(opts) for _, m in got):
            errors.append("%s (%s): radio buttons %s, numButtonsInGroup %d; the parameter has %d options"
                          % (handle, name, [b for b, _ in got], max(m for _, m in got), len(opts)))
        if handle not in strings:
            errors.append("%s (%s): radio group has no replacementStrings entry" % (handle, name))
    for handle in sorted(strings, key=order):
        i = param_index(handle)
        if i is None or i >= len(lock):
            errors.append("%s: not a parameter of this plugin (it has %d parameters)" % (handle, len(lock)))
            continue
        name = lock[i]
        opts = list(by_key.get(name, {}).get("options") or LOCAL_OPTIONS.get(name, []))
        value = strings[handle]
        if not opts:
            errors.append("replacementStrings %s (%s): the parameter has no options" % (handle, name))
        elif not isinstance(value, list) or value != opts:
            errors.append("replacementStrings %s (%s): %r, the parameter's options are %r" % (handle, name, value, opts))

    golden_count = check_golden(skins_dir, errors)

    if errors:
        for e in errors:
            print("FAIL   " + e)
        return False
    handles = sorted({h for h, _ in groups}, key=order)
    print("OK     TUI.json: %d radio switches, each focusable (invisible Focus child, Enter opens the MenuOverlay) and with a"
          " replacementStrings entry matching its options (%s)"
          % (len(groups), ", ".join("%s: %d" % (h, len(strings[h])) for h in handles)))
    print("OK     golden: %d generator files match tools/skin_golden.json (rendered bg_*.png and browser_images/soundsmode.png not hashed)"
          % golden_count)
    return True


def main():
    args = sys.argv[1:]
    update = "--update-golden" in args
    args = [a for a in args if a != "--update-golden"]
    if len(args) > 1 or any(a.startswith("-") for a in args):
        print("usage: check_skin.py [--update-golden] [skins folder]", file=sys.stderr)
        return 2
    skins = args[0] if args else os.path.normpath(os.path.join(ROOT, "skins"))
    if update and not write_golden(skins):
        return 2
    return 0 if check(skins) else 1


if __name__ == "__main__":
    sys.exit(main())
