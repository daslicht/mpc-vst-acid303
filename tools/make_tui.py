#!/usr/bin/env python3
"""The native MPC skin: skins/TUI.json + skins/Q-Links.json + the pictures they use (the SDK method).

Each tab is one background (the case tools/make_acid_skin.py renders, with the printing and the controls' shadows) and
live widgets at the places tools/skin_pages.py gives them:
  knobs      a 64-frame film strip per size, transparent round the knob (1.0.2's knob, drawn by skin/make_skin.py)
  switches   one picture per position of the toggle, under one focusable control over its touch rows: a tap picks a
             position, the cursor keys focus it, the data wheel steps the choices and Enter opens the choice list
  keys       a button with 1.0.2's red keycap, off and on
  presets    SAVE and DELETE on both tabs; the naming keyboard, a page laid over either tab while kb_open = 1 (the
             controls under it are hidden, so no tap reaches them)
  skin       GOLD / SILVER in the top band: a radio pair on the local skin parameter; the case pictures and the
             keyboard panel come in both finishes (the silver ones from skin/silver/)
  Q-Links    skin_pages' blocks of up to four, top row first, each with its frame

    python3 tools/make_tui.py             -> skins/ (build.sh copies it to "Plugin Skins"); renders the cases first
    python3 tools/make_tui.py --reuse     on the case renders already in build/skin
It also writes build/skin/tui-<tab>.png, the page put together again from TUI.json at the default values."""
import argparse
import json
import os
import shutil
import types

from PIL import Image, ImageDraw, ImageFont

import make_acid_skin as art
import skin_pages
from local_params import LOCAL_OPTIONS

v1 = art.v1
ROOT = art.ROOT
OUT = os.path.join(ROOT, "skins")
W, H, SS, FRAMES = art.W, art.H, v1.SS, v1.FRAMES
with open(os.path.join(ROOT, "vst", "params.lock")) as f:
    LOCK = [line.strip() for line in f if line.strip()]
with open(os.path.join(ROOT, "vst", "params.json")) as f:
    PARAMS = {p["key"]: p for p in json.load(f)["params"]}


def P(key):
    return "Parameter %d" % LOCK.index(key)


def skin_cond(i):
    """Shown only while the skin choice is option i (GOLD = 0, SILVER = 1)."""
    return "IndexedEnabling/%d/%d/%s" % (i, len(LOCAL_OPTIONS["skin"]), P("skin"))


def even(n):
    return int(n) + int(n) % 2


# ---- a JSON writer that keeps key order and allows the overlay widget's duplicate "version" key ---------------------
class Obj:
    """An ordered JSON object that may repeat a key: Obj(("version", 2), ("version", 1), ...)."""
    def __init__(self, *pairs):
        self.pairs = list(pairs)


def dump(v, ind=0):
    sp = "  " * ind
    pairs = v.pairs if isinstance(v, Obj) else list(v.items()) if isinstance(v, dict) else None
    if pairs is not None:
        if not pairs:
            return "{}"
        return "{\n%s\n%s}" % (",\n".join("%s  %s: %s" % (sp, dump(k), dump(x, ind + 1)) for k, x in pairs), sp)
    if isinstance(v, list):
        if not v:
            return "[]"
        return "[\n%s\n%s]" % (",\n".join(sp + "  " + dump(x, ind + 1) for x in v), sp)
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, (int, float)):
        return repr(v)
    return json.dumps(str(v))


# ---- TUI.json building blocks (the SDK's schema) --------------------------------------------------------------------
def bounds(b, focus="No", visible="Always", invalid="Show", ind=None):
    return {"version": 2, "acceptsHWFocus": focus, "showWhenDataModelInvalid": invalid, "whenVisible": visible,
            "boundsType": "Absolute", "bounds": b, "additionalInvalidatingHandles": ind or []}


def entry(name, typ, data, b, remap=None, focus="No", visible="Always", invalid="Show", ind=None):
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": typ, "data": data},
            "handle remapping": {"version": 1, "map": [{"key": "Data", "value": remap}] if remap else []},
            "bounds": bounds(b, focus, visible, invalid, ind)}


def bg(colour="0"):
    side = {"version": 1, "colour": colour, "image": ""}
    return {"version": 1, "focussed": side, "unfocussed": dict(side)}


def component(children, actions=None, ignore=False, background=None):
    return {"version": 2, "actions": actions or [], "backgroundData": background or bg(), "ignoreMousePresses": ignore,
            "disableCoarseDataWheel": False, "componentsData": children}


def act(on, handler, extra="", handle="Data"):
    return {"version": 1, "onAction": on, "handler": handler, "handleName": handle, "additionalData": extra}


def image(name, picture, b, ind=None):
    return entry(name, "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": picture}, b, ind=ind)


def button(on, off, b, button_id, group):
    return entry("Button", "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": button_id,
                                      "numButtonsInGroup": group, "handleName": "Data", "gestureBehaviour": "Instant"}, b)


NO_FOCUS = {"version": 1, "backgroundColour": "00000000", "outlineColour": "00000000", "backgroundInset": 2.0,
            "outlineThickness": 0.0}
KNOB_ACTIONS = [act("Mouse Down", "Q-Link"), act("Double Click", "Show Overlay", "knob overlay", ""),
                act("Enter Pressed", "Show Overlay", "knob overlay", "")]
SWITCH_ACTIONS = [act("Mouse Down", "Q-Link"), act("Enter Pressed", "Show Overlay", "menu overlay", "Data")]


def overlay_def():
    """The MPC's big knob overlay (double tap / Enter on a knob)."""
    ov = Obj(("version", 2), ("version", 1), ("actions", [act("Focus Lost", "Focus Lost", handle="Focus Lost")]),
             ("overlayType", "Knob With Header"), ("scaleType", "Linear"), ("polarityType", "Unipolar"),
             ("showMinusSign", True), ("handleName", "Data"))
    return {"key": "knob overlay", "value": component([entry("overlay", "KnobOverlay", ov, "0 0 1280 800", focus="Yes")], ignore=True)}


def menu_overlay_def():
    """The MPC's choice list (Enter on a focused switch); its rows are the parameter's replacementStrings."""
    ov = Obj(("version", 1), ("version", 1), ("actions", [act("Focus Lost", "Focus Lost", handle="Focus Lost")]),
             ("withNumbers", False), ("handleName", "Data"))
    return {"key": "menu overlay", "value": component([entry("overlay", "MenuOverlay", ov, "0 0 1280 800", focus="Yes")], ignore=True)}


class Skin:
    def __init__(self):
        self.defs = {}
        self.pictures = {}

    def save(self, im, name):
        if name not in self.pictures:
            im.save(os.path.join(OUT, name), optimize=True)
            self.pictures[name] = im
        return name

    def copy(self, src, name):
        """A picture the generator does not draw (the silver case renders): copied byte for byte."""
        if name not in self.pictures:
            shutil.copyfile(src, os.path.join(OUT, name))
            self.pictures[name] = Image.open(src).convert("RGBA")
        return name

    def define(self, key, value):
        self.defs.setdefault(key, value)
        return key

    def button(self, b, ind=None):
        """A momentary key: 1 while pressed (the plugin puts it back)."""
        pictures = []
        for pressed in (False, True):
            im = art.button_sprite(b, pressed)
            w, h = im.width // SS, im.height // SS
            pictures.append(self.save(im.resize((w, h), Image.LANCZOS), "btn_%s_%s.png" % (b["key"], "on" if pressed else "off")))
        e = button(pictures[1], pictures[0], "%d %d %d %d" % (b["x"] - w // 2, b["y"] - h // 2, w, h), 1, 1)
        e["componentData"]["name"] = b["key"]
        e["handle remapping"]["map"] = [{"key": "Data", "value": P(b["key"])}]
        e["bounds"]["additionalInvalidatingHandles"] = list(ind or [])
        return e

    def clear(self, w, h):
        """Alpha 3: invisible, and (unlike a fully transparent picture) it still has a touch area."""
        return self.save(Image.new("RGBA", (w, h), (0, 0, 0, 3)), "clear_%dx%d.png" % (w, h))

    def instance(self, name, key, x, y, w, h, focus="No"):
        return entry("", name, {"version": 1, "handleName": "Data"}, "%d %d %d %d" % (x, y, w, h), P(key), focus, invalid="Hide")

    # ---- widgets -----------------------------------------------------------------------------------------------------
    def knob(self, k):
        side = even(2 * k["r"] + 12)
        strip = "knob_r%d.png" % k["r"]
        if strip not in self.pictures:
            film = Image.new("RGBA", (side, side * FRAMES), (0, 0, 0, 0))
            for i in range(FRAMES):
                frame = Image.new("RGBA", (side * SS, side * SS), (0, 0, 0, 0))
                art.place(frame, v1.knob_sprite(k["r"], -art.SWEEP / 2 + art.SWEEP * i / (FRAMES - 1)), side / 2, side / 2)
                film.paste(frame.resize((side, side), Image.LANCZOS), (0, i * side))
            self.save(film, strip)
        name = self.define("knob_r%d" % k["r"], component([
            entry("Focus", "Focus", NO_FOCUS, "0 0 %d %d" % (side, side), visible="WhenFocussed"),
            entry("Knob", "Knob", {"version": 3, "knobType": "FilmStrip", "filmStrip": strip, "numFrames": FRAMES, "invert": False,
                                   "dragOrientation": "Vertical", "handleName": "Data"}, "0 0 %d %d" % (side, side))],
            actions=KNOB_ACTIONS))
        return [self.instance(name, k["key"], k["x"] - side // 2, k["y"] - side // 2, side, side, "Yes")]

    def switch(self, s):
        """Pictures first (one shows at a time), then one focusable control over the touch rows.

        The control is the SDK's radio-group pattern: acceptsHWFocus on the placed instance, an invisible Focus child
        that shows WhenFocussed (no highlight, like the knobs and keys), one Button per position (a tap picks it); the
        data wheel steps the choices through the replacementStrings, and Enter opens the choice list."""
        key, n = s["key"], s["n"]
        positions = ["up", "down"] if n == 2 else ["up", "mid", "down"]
        kids = []
        for i, pos in enumerate(positions):
            im = art.toggle_sprite(pos)
            w, h = im.width // SS, im.height // SS
            picture = self.save(im.resize((w, h), Image.LANCZOS), "toggle_%s.png" % pos)
            kids.append(image(key, picture, "%d %d %d %d" % (s["x"] - w // 2, s["y"] - h // 2, w, h),
                              ind=["IndexedEnabling/%d/%d/%s" % (i, n, P(key))]))
        rows = s["rows"]
        x0 = min(r[0] for r in rows)
        y0 = min(r[1] for r in rows)
        x1 = max(r[0] + r[2] for r in rows)
        y1 = max(r[1] + r[3] for r in rows)
        name = "switch_" + "_".join("%dx%d" % (r[2], r[3]) for r in rows)
        if name not in self.defs:
            kids_def = [entry("focus", "Focus", NO_FOCUS, "0 0 %d %d" % (x1 - x0, y1 - y0), visible="WhenFocussed")]
            for i, (rx, ry, rw, rh) in enumerate(rows):
                clear = self.clear(rw, rh)
                kids_def.append(button(clear, clear, "%d %d %d %d" % (rx - x0, ry - y0, rw, rh), i, n))
            self.defs[name] = component(kids_def, actions=SWITCH_ACTIONS)
        kids.append(self.instance(name, key, x0, y0, x1 - x0, y1 - y0, focus="Yes"))
        return kids

    def skin_switch(self):
        """GOLD / SILVER: a focusable radio pair in the top band, bound to the local skin parameter."""
        w, h, size, y = skin_pages.SKIN_SWITCH
        pics = []
        for label in LOCAL_OPTIONS["skin"]:
            pair = []
            for pressed in (False, True):
                b = {"key": "skin_" + label.lower(), "w": w, "h": h, "label": label, "style": "grey", "size": size}
                im = art.button_sprite(b, pressed)
                sw, sh = im.width // SS, im.height // SS
                pair.append(self.save(im.resize((sw, sh), Image.LANCZOS),
                                      "btn_skin_%s_%s.png" % (label.lower(), "on" if pressed else "off")))
            pics.append(pair)
        total = sw * len(pics)
        pad = (sw - w) // 2
        x0, y0 = skin_pages.RIGHT + pad - total, y - sh // 2   # right-aligned with the tagline
        if "skin_switch" not in self.defs:
            kids = [entry("focus", "Focus", NO_FOCUS, "0 0 %d %d" % (total, sh), visible="WhenFocussed")]
            for i, pair in enumerate(pics):
                kids.append(button(pair[1], pair[0], "%d 0 %d %d" % (i * sw, sw, sh), i, len(pics)))
            self.defs["skin_switch"] = component(kids, actions=[act("Enter Pressed", "Show Overlay", "menu overlay", "Data")])
        return [self.instance("skin_switch", "skin", x0, y0, total, sh, focus="Yes")]

    def keycap(self, k):
        pictures = []
        for on in (False, True):
            im = v1.keycap_sprite(on, k["w"], k["h"], k["label"])
            w, h = im.width // SS, im.height // SS
            pictures.append(self.save(im.resize((w, h), Image.LANCZOS), "key_%s_%s.png" % (k["key"], "on" if on else "off")))
        name = self.define("key_%s" % k["key"], component([
            entry("Focus", "Focus", NO_FOCUS, "0 0 %d %d" % (w, h), visible="WhenFocussed"),
            button(pictures[1], pictures[0], "0 0 %d %d" % (w, h), 1, 1)],
            actions=[act("Mouse Down", "Q-Link"), act("Enter Pressed", "Toggle Switch")]))
        return [self.instance(name, k["key"], k["x"] - w // 2, k["y"] - h // 2, w, h)]


def background(canvas, scene):
    """The rendered case (2x) with the shadows of the parts that stand on it, at screen size."""
    for k in scene["knobs"]:
        v1.knob_shadow(types.SimpleNamespace(hi=canvas), k["x"], k["y"], k["r"])
    for s in scene["switches"]:
        art.toggle_shadow(canvas, s["x"], s["y"])
    return canvas.convert("RGB").resize((W, H), Image.LANCZOS)


def keyboard_page(skin, opt):
    """The keyboard's entries, each shown only while kb_open = 1."""
    name, draw = skin_pages.KEYBOARD
    page = art.Page(name, art.defaults())
    draw(page)
    rendered = os.path.join(art.BUILD, "keyboard-case.png")
    if opt.reuse and os.path.exists(rendered):
        canvas = Image.open(rendered).convert("RGBA")
    else:
        canvas = art.case(name, page, opt.samples)
    shown = ["IndexedEnabling/1/2/%s" % P("kb_open")]
    panel = skin.save(background(canvas, page.scene), "bg_keyboard.png")
    silver = skin.copy(os.path.join(ROOT, "skin", "silver", "bg_keyboard.png"), "bg_keyboard_silver.png")
    x0, y0, x1, y1 = skin_pages.NAME_FIELD
    style = {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": "SemiBold", "height": 40.0},
             "colour": "ffe8e8e2", "justification": "horizontallyCentred verticallyCentred", "case": "Original"}
    text = entry("kb name", "Label", {"version": 1, "textStyle": style, "type": "Value", "handleName": "Data"},
                 "%d %d %d %d" % (x0 + 8, y0, x1 - x0 - 16, y1 - y0), remap=P("fav_name"), ind=shown)
    return [image("kb panel", panel, "0 0 %d %d" % (W, H), ind=shown + [skin_cond(0)]),
            image("kb panel silver", silver, "0 0 %d %d" % (W, H), ind=shown + [skin_cond(1)]), text] + [
        skin.button(b, shown) for b in page.scene["buttons"]]


def check_groups(name, page):
    controls = [c["key"] for kind in ("knobs", "switches", "keys") for c in page.scene[kind]]
    grouped = [k for keys, _ in page.groups for k in keys]
    assert sorted(controls) == sorted(grouped), (name, "every control in one Q-Link block", controls, grouped)
    assert len(page.groups) <= 4 and all(len(keys) <= 4 for keys, _ in page.groups), (name, "blocks of four")
    for i, (keys, (x0, y0, x1, y1)) in enumerate(page.groups):
        for _, (a0, b0, a1, b1) in page.groups[i + 1:]:
            assert not (x0 < a1 and a0 < x1 and y0 < b1 and b0 < y1), (name, "Q-Link frames overlap")
        for kind in ("knobs", "switches", "keys"):
            for c in page.scene[kind]:
                assert c["key"] not in keys or (x0 < c["x"] < x1 and y0 < c["y"] < y1), (name, c["key"], "outside its frame")


def qlinks_json(pages):
    maps = []
    for tab, page in enumerate(pages):
        q = {"Q-Link %d" % n: -1 for n in range(1, 17)}
        for block, (keys, _) in enumerate(page.groups):
            first = 13 - 4 * block                      # block 1 = the top row (Q-Links 13-16)
            for i, key in enumerate(keys):
                q["Q-Link %d" % (first + i)] = LOCK.index(key)
        maps.append({"Tab": tab + 1, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": q})
    return {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
            "Screen Mode Q-Links": {"version": 4, "map": maps}, "Program Mode Q-Links": dict(maps[0]["Q-Links"])}


def preview(skin, tab, values, typed=""):
    """The page as the MPC would put it together from TUI.json's entries at these parameter values (0..1)."""
    def paint(im, kids, ox, oy, data):
        for e in kids:
            kind, d = e["componentData"]["type"], e["componentData"]["data"]
            x, y, w, h = (int(v) for v in e["bounds"]["bounds"].split())
            remap = e["handle remapping"]["map"]
            index = int(remap[0]["value"].split()[1]) if remap else data
            conditions = (h.split("/") for h in e["bounds"]["additionalInvalidatingHandles"])
            if not all(int(i) == round(values[LOCK[int(p.split()[1])]] * (int(n) - 1)) for _, i, n, p in conditions):
                continue
            picture = None
            if kind == "Label":   # roughly as the MPC draws it
                face = ImageFont.truetype(os.path.join(art.ASSETS, art.LABEL_FONT), int(d["textStyle"]["font"]["height"] * 0.62))
                ImageDraw.Draw(im).text((ox + x + w / 2, oy + y + h / 2), typed, font=face, fill=(232, 232, 226), anchor="mm")
            elif kind in skin.defs:
                paint(im, skin.defs[kind]["componentsData"], ox + x, oy + y, index)
            elif kind == "Image":
                picture = skin.pictures[d["image"]]
            elif kind == "Knob":
                frame = int(round(values[LOCK[index]] * (d["numFrames"] - 1)))
                picture = skin.pictures[d["filmStrip"]].crop((0, frame * h, w, (frame + 1) * h))
            elif kind == "Button":
                n = d["numButtonsInGroup"]
                step = round(values[LOCK[index]] * (max(n, 2) - 1))
                picture = skin.pictures[d["onImage" if step == d["buttonId"] else "offImage"]]
            if picture is not None:
                assert picture.size == (w, h) or kind == "Knob", (d, picture.size, w, h)   # the MPC draws some unscaled
                im.alpha_composite(picture.convert("RGBA"), (ox + x, oy + y))
    im = Image.new("RGBA", (W, H), (0, 0, 0, 255))
    paint(im, tab["componentDefinition"]["componentsData"], 0, 0, None)
    return im.convert("RGB")


def main(opt):
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(os.path.join(OUT, "browser_images"))
    skin, tabs, pages = Skin(), [], []
    values = dict.fromkeys(LOCK, 0.0)
    values.update(art.defaults())
    keyboard = keyboard_page(skin, opt)
    hidden = "IndexedEnabling/0/2/%s" % P("kb_open")
    for number, (name, draw) in enumerate(skin_pages.TABS):
        slug = name.lower().replace(" ", "_")
        page = art.Page(name, values)
        draw(page)
        check_groups(name, page)
        rendered = os.path.join(art.BUILD, name.lower().replace(" ", "-") + "-case.png")
        if opt.reuse and os.path.exists(rendered):
            canvas = Image.open(rendered).convert("RGBA")
        else:
            canvas = art.case(name, page, opt.samples)
        back = background(canvas, page.scene)
        silver = os.path.join(ROOT, "skin", "silver", "bg_%s.png" % slug)
        kids = [image("bg", skin.save(back, "bg_%s.png" % slug), "0 0 %d %d" % (W, H), ind=[skin_cond(0)]),
                image("bg_silver", skin.copy(silver, "bg_%s_silver.png" % slug), "0 0 %d %d" % (W, H), ind=[skin_cond(1)])]
        for s in page.scene["switches"]:
            kids += skin.switch(s)
        for k in page.scene["keys"]:
            kids += skin.keycap(k)
        for k in page.scene["knobs"]:
            kids += skin.knob(k)
        kids += [skin.button(b) for b in page.scene["buttons"]]
        kids += skin.skin_switch()
        takes_touch = [e for e in kids if e["componentData"]["type"] in skin.defs or e["componentData"]["type"] == "Button"]
        touch = [[int(v) for v in e["bounds"]["bounds"].split()] for e in takes_touch]
        for i, (x, y, w, h) in enumerate(touch):   # no two things that take a finger may overlap
            for a, b, c, d in touch[i + 1:]:
                assert not (x < a + c and a < x + w and y < b + d and b < y + h), (name, "touch areas overlap", (x, y, w, h), (a, b, c, d))
        for e in takes_touch:   # none of them under the keyboard (only the switches' pictures have a condition already)
            e["bounds"]["additionalInvalidatingHandles"].append(hidden)
        kids += keyboard
        tabs.append({"version": 1, "tabName": name, "fnKeyIndex": number, "fnKeySubIndex": 0,
                     "componentDefinition": component(kids, background=bg("ff000000")),
                     "qlinkBoundsData": ["%d %d %d %d" % (x0, y0, x1 - x0, y1 - y0) for _, (x0, y0, x1, y1) in page.groups]})
        pages.append(page)
        again = preview(skin, tabs[-1], values)
        again.save(os.path.join(art.BUILD, "tui-%s.png" % slug))
        if number == 0:
            preview(skin, tabs[-1], dict(values, kb_open=1.0), "My Acid Bass_").save(os.path.join(art.BUILD, "tui-keyboard.png"))
        if number == 0:   # the plugin browser's tile: the name and the first knobs
            again.crop((30, 30, 570, 250)).resize((270, 110), Image.LANCZOS).save(os.path.join(OUT, "browser_images", "soundsmode.png"))
    # The switch parameters (and the local skin choice) as discrete steps for the UI: the host only knows their step
    # count from here (the data wheel, overlays, Q-Links, IndexedEnabling and a segment tap then use the exact steps).
    replacements = [{"key": P(s["key"]), "value": list(PARAMS[s["key"]]["options"])}
                    for s in sorted((s for page in pages for s in page.scene["switches"]), key=lambda s: LOCK.index(s["key"]))]
    replacements += [{"key": P(k), "value": list(v)} for k, v in LOCAL_OPTIONS.items()]
    replacements.sort(key=lambda r: int(r["key"].split()[1]))
    tui = {"pageData": {"version": 1,
                        "componentDefinitions": {"version": 2, "importFiles": [],
                                                 "localComponentDefinitions": [overlay_def(), menu_overlay_def()] +
                                                 [{"key": k, "value": v} for k, v in skin.defs.items()]},
                        "replacementStrings": replacements, "info": {"version": 1, "type": "CompleteDescription"}, "tabs": tabs}}
    with open(os.path.join(OUT, "TUI.json"), "w") as f:
        f.write(dump(tui) + "\n")
    with open(os.path.join(OUT, "Q-Links.json"), "w") as f:
        json.dump(qlinks_json(pages), f, indent=1)
    print("skins/: %d tabs, %d pictures" % (len(tabs), len(skin.pictures)))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--reuse", action="store_true", help="keep the case renders in build/skin")
    ap.add_argument("--samples", type=int, default=96)
    main(ap.parse_args())
