#!/usr/bin/env python3
"""The art library of the skin. For each tab it draws the printing (the 1.0.2 lettering and wordmark, skin/assets) and
the case's wear (tools/patina.py) as textures, renders the case in Blender (tools/blender/case.py, Cycles, in Docker),
and lays the controls on it: the 1.0.2 skin's own knobs and keycaps, drawn by its code (skin/make_skin.py), and
Model-72's toggle switch (skin/assets/toggle-*.png).

    python3 tools/make_acid_skin.py mock [--samples N] [--tab 303]     mock-ups of both tabs -> docs/skin-preview/
    python3 tools/make_acid_skin.py mock --draft                       quick, noisy, for trying things
    python3 tools/make_acid_skin.py mock --reuse                       the controls again, on the last case renders

Needs Pillow and numpy here, and the Blender image (tools/blender/Dockerfile; BLENDER_IMAGE names it)."""
import argparse
import json
import math
import os
import subprocess
import sys
import types

from PIL import Image, ImageDraw, ImageFont

import patina
import skin_pages

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.join(ROOT, "skin"))
import make_skin as v1      # noqa: E402  the 1.0.2 skin: its knob_sprite, knob_shadow, bat_sprite and keycap_sprite
ASSETS = os.path.join(ROOT, "skin", "assets")
BUILD = os.path.join(ROOT, "build", "skin")
IMAGE = os.environ.get("BLENDER_IMAGE", "analogspice-blender")
W, H = 1280, 628
TS = 4                      # the print texture's pixels per screen pixel
SWEEP = 300                 # a pot's travel in degrees (-150 .. +150)
TOGGLE_W = 52               # the toggle's hex nut on screen
LABEL_FONT = "Univers_53_Extended_Regular.otf"
LOGO_FONT = "Earth_Normal.ttf"
WIDE = 0.78                 # Univers Extended runs wide: sizes are given for a semi-condensed face
_fonts = {}


def font(size, logo=False):
    key = (size, logo)
    if key not in _fonts:
        _fonts[key] = ImageFont.truetype(os.path.join(ASSETS, LOGO_FONT if logo else LABEL_FONT),
                                         int(round(size * (1 if logo else WIDE) * TS)))
    return _fonts[key]


def polar(cx, cy, r, deg):
    a = math.radians(deg)
    return cx + r * math.sin(a), cy - r * math.cos(a)


class Page:
    """One tab: `ink` is everything printed on the metal (alpha = covered), the lists are what the scene models."""

    INK = (22, 22, 23)
    DIM = (52, 52, 54)
    PLATE = (18, 18, 19)            # the black section titles, reversed out
    PLATE_TEXT = (216, 217, 212)

    def __init__(self, name, values):
        self.name = name
        self.values = values
        self.ink = Image.new("RGBA", (W * TS, H * TS), (0, 0, 0, 0))
        self.draw = ImageDraw.Draw(self.ink)
        self.scene = {"size": [W, H], "wells": [], "seams": [108], "knobs": [], "switches": [], "keys": [], "buttons": [],
                      "plates": [], "face": [10, 9, 1270, 602]}
        self.groups = []

    # ---- printing ----------------------------------------------------------------------------------------------------
    def text(self, x, y, s, size=17, weight="SemiBold", fill=None, anchor="mm"):
        fill = (fill or self.INK) + (255,)
        stroke = {"Medium": 0, "SemiBold": int(0.35 * TS), "Bold": int(0.7 * TS)}[weight]
        self.draw.text((x * TS, y * TS), s, font=font(size), fill=fill, anchor=anchor, stroke_width=stroke, stroke_fill=fill)

    def wordmark(self, x, y, name, size):
        """Earth Normal has no dash: the name's two halves set apart, the dash drawn between them at the letters' weight."""
        f = font(size, True)
        fill = self.INK + (255,)
        self.draw.text((x * TS, y * TS), name[0], font=f, fill=fill, anchor="lm")
        x += f.getlength(name[0]) / TS + 8
        self.draw.rectangle((x * TS, (y - 5.5) * TS, (x + 22) * TS, (y + 1.5) * TS), fill=fill)
        self.draw.text(((x + 30) * TS, y * TS), name[1], font=f, fill=fill, anchor="lm")

    def line(self, x0, y0, x1, y1, w=2.0, fill=None):
        self.draw.line([(x0 * TS, y0 * TS), (x1 * TS, y1 * TS)], fill=(fill or self.INK) + (255,), width=int(round(w * TS)))

    def ticks(self, cx, cy, r, n=11):
        for i in range(n):
            a = -SWEEP / 2 + SWEEP * i / (n - 1)
            long = i in (0, (n - 1) // 2, n - 1)
            x0, y0 = polar(cx, cy, r + 6, a)
            x1, y1 = polar(cx, cy, r + 6 + (12 if long else 8), a)
            self.line(x0, y0, x1, y1, 2.6 if long else 2.0)

    def saw_icon(self, x, y, s=9):
        self.draw.line([((x - s) * TS, (y + s * 0.6) * TS), ((x + s) * TS, (y - s * 0.6) * TS), ((x + s) * TS, (y + s * 0.6) * TS)],
                       fill=self.INK + (255,), width=int(2.2 * TS), joint="curve")

    def square_icon(self, x, y, s=9):
        p = [(x - s, y + s * 0.6), (x - s, y - s * 0.6), (x, y - s * 0.6), (x, y + s * 0.6), (x + s, y + s * 0.6), (x + s, y - s * 0.6)]
        self.draw.line([(a * TS, b * TS) for a, b in p], fill=self.INK + (255,), width=int(2.2 * TS), joint="curve")

    def end_labels(self, cx, cy, r, lo, hi):
        x0, y0 = polar(cx, cy, r + 28, -150)
        x1, y1 = polar(cx, cy, r + 28, 150)
        self.text(x0 - 6, y0 + 2, lo, 14)
        self.text(x1 + 6, y1 + 2, hi, 14)

    # ---- the box's features and its parts ----------------------------------------------------------------------------
    def well(self, x0, y0, x1, y1):
        self.scene["wells"].append([x0, y0, x1, y1, 1.0])
        self.draw.rectangle([(x0 + 5) * TS, (y0 + 5) * TS, (x1 - 5) * TS, (y1 - 4) * TS], outline=self.INK + (255,),
                            width=int(1.1 * TS))

    def header(self, cx, cy, w, label, h=28):
        self.scene["plates"].append([cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2])
        self.draw.rectangle([(cx - w / 2) * TS, (cy - h / 2) * TS, (cx + w / 2) * TS, (cy + h / 2) * TS], fill=self.PLATE + (255,))
        self.text(cx, cy + 1, label, 19, "Bold", self.PLATE_TEXT)

    def knob(self, key, cx, cy, r, name=None, name_dy=None):
        self.ticks(cx, cy, r)
        if name:
            self.text(cx, cy - r - 34 if name_dy is None else cy + name_dy, name, 18)
        angle = -SWEEP / 2 + SWEEP * int(round(self.values[key] * (v1.FRAMES - 1))) / (v1.FRAMES - 1)   # a film-strip frame
        self.scene["knobs"].append({"key": key, "x": cx, "y": cy, "r": r, "angle": angle})

    def switch(self, key, cx, cy, n, labels=None, label_dx=34, name=None, name_dy=-78, label_side="r", reach=None, row_h=None,
               touch=None, top=None, bottom=None):
        """reach: how far the touch area runs to the labels' side (from the labels' width when not given). row_h: height of
        one touch row in pixels (44 for two positions, 32 for three when not given). touch: (x0, x1) of the touch area,
        when not taken from the labels' reach. top / bottom: extend the first / last touch row out to this y; the
        borders between the rows stay those of the equal rows."""
        if reach is None and touch is None:
            reach = label_dx + 8 + max(font(15).getlength(s) / TS for s in labels) if labels else 34
        if touch is None:
            touch = [cx - 34, cx + max(34, reach)] if label_side == "r" else [cx - max(34, reach), cx + 34]
        touch = [int(touch[0]), int(round(touch[1]))]
        if labels:
            ys = [cy - 30, cy, cy + 30] if n == 3 else [cy - 26, cy + 26]
            for y, s in zip(ys, labels):
                x = cx + label_dx if label_side == "r" else cx - label_dx
                self.text(x, y, s, 15, anchor="lm" if label_side == "r" else "rm")
        if name:
            for i, ln in enumerate(name.split("\n")[::-1]):
                self.text(cx, cy + name_dy - i * 19, ln, 17)
        position = int(round(self.values[key] * (n - 1)))
        row_h = row_h or (44 if n == 2 else 32)
        y0 = cy - n * row_h // 2 if top is None else top
        y1 = cy - n * row_h // 2 + n * row_h if bottom is None else bottom
        rows, y = [], y0
        for i in range(1, n):
            b = cy + (2 * i - n) * row_h // 2
            rows.append([touch[0], y, touch[1] - touch[0], b - y])
            y = b
        rows.append([touch[0], y, touch[1] - touch[0], y1 - y])
        self.scene["switches"].append({"key": key, "x": cx, "y": cy, "n": n, "position": position, "rows": rows})

    def key(self, key, cx, cy, label, w=104, h=40):
        self.scene["keys"].append({"key": key, "x": cx, "y": cy, "w": w, "h": h, "label": label, "on": self.values[key] >= 0.5})

    def button(self, key, cx, cy, label, w=104, h=40, style="grey", size=17):
        """A momentary key (the preset buttons, the keyboard): not on the Q-Links."""
        self.scene["buttons"].append({"key": key, "x": cx, "y": cy, "w": w, "h": h, "label": label, "style": style, "size": size})

    def qlinks(self, *groups):
        """Each group: (its parameter keys, its frame)."""
        self.groups = [(list(keys), list(frame)) for keys, frame in groups]


def defaults():
    with open(os.path.join(ROOT, "vst/params.json")) as f:
        out = {}
        for p in json.load(f)["params"]:
            if "options" in p:
                out[p["key"]] = p["options"].index(p["default"]) / (len(p["options"]) - 1)
            else:
                out[p["key"]] = (p["default"] - p["min"]) / (p["max"] - p["min"])
    return out


def blender(args):
    cmd = ["docker", "run", "--rm", "-u", "%d:%d" % (os.getuid(), os.getgid()), "-e", "HOME=/tmp",
           "-v", ROOT + ":/w", IMAGE, "blender", "-b", "--factory-startup", "--python-exit-code", "1",
           "-P", "/w/tools/blender/case.py", "--"] + args
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit("Blender failed:\n" + r.stdout[-6000:] + r.stderr[-3000:])
    for line in r.stdout.splitlines():
        if line.startswith("case:"):
            print(line)


def place(canvas, sprite, x, y):
    """A control sprite centred on screen point (x, y) of the 2x canvas."""
    canvas.alpha_composite(sprite, (int(round(x * v1.SS - sprite.width / 2)), int(round(y * v1.SS - sprite.height / 2))))


def toggle_sprite(pos):
    """Model-72's toggle at its drawn size: the pictures share one canvas with the nut at its centre."""
    im = Image.open(os.path.join(ASSETS, "toggle-%s.png" % pos)).convert("RGBA")
    return im.resize((TOGGLE_W * v1.SS, round(im.height * TOGGLE_W * v1.SS / im.width)), Image.LANCZOS)


def toggle_shadow(canvas, cx, cy):
    """As the knobs': a soft shadow cast down-right and a tight contact one."""
    r = TOGGLE_W / 2 - 1
    box = ((cx - r) * v1.SS, (cy - r) * v1.SS, (cx + r) * v1.SS, (cy + r) * v1.SS)
    canvas.alpha_composite(v1.soft_shadow(canvas.size, box, 5, 130, (4, 6)))
    canvas.alpha_composite(v1.soft_shadow(canvas.size, box, 2, 150, (1, 2)))


def button_sprite(b, pressed):
    """1.0.2's keycap for a momentary key: grey (or red) at rest, lit red while pressed; cut close to the cap, so that
    keys set side by side do not share touch areas."""
    im = v1.keycap_sprite(pressed, b["w"], b["h"], "")
    if b["style"] == "grey" and not pressed:
        alpha = im.getchannel("A")
        im = im.convert("L").point(lambda v: min(255, int(v * 1.1 + 14))).convert("RGBA")
        im.putalpha(alpha)
    d = ImageDraw.Draw(im)
    d.text((im.width / 2, im.height / 2 + (2 * v1.SS if pressed else 0)), b["label"], anchor="mm", fill=(255, 255, 255, 255),
           font=ImageFont.truetype(os.path.join(ASSETS, LABEL_FONT), int(round(b["size"] * WIDE * v1.SS))),
           stroke_width=int(0.35 * v1.SS), stroke_fill=(255, 255, 255, 255))
    cw, ch = (b["w"] + 10) * v1.SS, (b["h"] + 12) * v1.SS
    x, y = (im.width - cw) // 2, (im.height - ch) // 2
    return im.crop((x, y, x + cw, y + ch))


def add_controls(canvas, scene):
    """The controls in the positions the scene holds: 1.0.2's knobs and keycaps as that skin drew them, Model-72's
    toggle."""
    tab = types.SimpleNamespace(hi=canvas)
    for k in scene["knobs"]:
        v1.knob_shadow(tab, k["x"], k["y"], k["r"])
        place(canvas, v1.knob_sprite(k["r"], k["angle"]), k["x"], k["y"])
    for s in scene["switches"]:
        positions = ["up", "down"] if s["n"] == 2 else ["up", "mid", "down"]
        toggle_shadow(canvas, s["x"], s["y"])
        place(canvas, toggle_sprite(positions[s["position"]]), s["x"], s["y"])
    for k in scene["keys"]:
        place(canvas, v1.keycap_sprite(k["on"], k["w"], k["h"], k["label"]), k["x"], k["y"])
    for b in scene["buttons"]:
        place(canvas, button_sprite(b, False), b["x"], b["y"])


def case(name, page, samples):
    """The aged, printed case of one tab, rendered at 2x."""
    slug = name.lower().replace(" ", "-")
    os.makedirs(BUILD, exist_ok=True)
    patina.age_print(page.ink, page.scene).save(os.path.join(BUILD, slug + "-ink.png"))
    patina.grime(page.scene).save(os.path.join(BUILD, slug + "-grime.png"))
    patina.wear(page.scene).save(os.path.join(BUILD, slug + "-wear.png"))
    with open(os.path.join(BUILD, slug + ".json"), "w") as f:
        json.dump(page.scene, f)
    files = ["/w/build/skin/%s%s" % (slug, s) for s in (".json", "-ink.png", "-grime.png", "-wear.png", "-case.png")]
    blender(files + [str(samples), str(v1.SS)])
    return Image.open(os.path.join(BUILD, slug + "-case.png")).convert("RGBA")


def mock(opt):
    # the states worth seeing: the Devil Fish and the distortion on (their keys lit), the other keys off
    values = defaults()
    values["devil_fish"] = values["distortion"] = 1.0
    previews = os.path.join(ROOT, "docs", "skin-preview")
    os.makedirs(previews, exist_ok=True)
    for name, draw in skin_pages.TABS + [skin_pages.KEYBOARD]:
        if opt.tab and name != opt.tab:
            continue
        slug = name.lower().replace(" ", "-")
        page = Page(name, values)
        draw(page)
        rendered = os.path.join(BUILD, slug + "-case.png")
        if opt.reuse and os.path.exists(rendered):      # lay the controls on the case already rendered
            canvas = Image.open(rendered).convert("RGBA")
        else:
            canvas = case(name, page, opt.samples or (16 if opt.draft else 96))
        add_controls(canvas, page.scene)
        im = canvas.convert("RGB").resize((W, H), Image.LANCZOS)
        out = os.path.join(previews, "mock-%s.png" % slug)
        im.save(out, optimize=True)
        print(out)
        if not page.groups:
            continue
        # the same with the Q-Link groups outlined
        d = ImageDraw.Draw(im)
        for i, (x0, y0, x1, y1) in enumerate(frame for _, frame in page.groups):
            d.rectangle((x0, y0, x1, y1), outline=(0, 190, 255), width=3)
            d.rectangle((x0, y0, x0 + 24, y0 + 20), fill=(0, 190, 255))
            d.text((x0 + 12, y0 + 10), str(i + 1), font=ImageFont.truetype(os.path.join(ASSETS, LABEL_FONT), 15), fill=(0, 0, 0), anchor="mm")
        im.save(os.path.join(previews, "mock-%s-qlinks.png" % slug), optimize=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("what", choices=["mock"])
    ap.add_argument("--samples", type=int)
    ap.add_argument("--tab")
    ap.add_argument("--draft", action="store_true")
    ap.add_argument("--reuse", action="store_true", help="keep the case renders in build/skin: only redraw the controls")
    mock(ap.parse_args())
