"""The two tabs of the skin: the 1.0.2 layout (skin/tabs.py), lettering and wordmark, described once for the renderer.
Each function draws the page's printing and the case's sections (tools/make_acid_skin.py Page) and places the controls at
the same coordinates. Coordinates are pixels of the MPC's 1280 x 628 plugin area.

Q-Link groups are blocks of up to four neighbouring controls, in reading order, each with the frame the MPC draws
round it (x0, y0, x1, y1): kept to the printed sections, clear of captions under the Q tag in its top-left corner."""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from local_params import FAV_NAME_MAX, KB_CHARS, KB_KEYS

NAME = ("ACID", "303")
NAME_FIELD = (440, 46, 880, 96)     # the typed name on the keyboard page
RIGHT = 1218                        # right edge of the top band's printing (the tagline)
SKIN_SWITCH = (72, 26, 14, 28)      # GOLD / SILVER keycaps: w, h, label size, y centre; right-aligned with the tagline


def logo(p, sub):
    p.wordmark(60, 66, NAME, 46)
    p.text(RIGHT, 67, sub, 19, "Bold", p.DIM, "rm")
    p.text(640, 35, "USER PRESET", 15)
    p.button("fav_add", 565, 72, "SAVE", 120, 34)
    p.button("fav_del", 715, 72, "DELETE", 120, 34)


def tb303(p):
    logo(p, "CIRCUIT-MODELLED ACID BASS SYNTHESIZER")
    row = 238
    p.well(26, 124, 700, 336)
    p.well(712, 124, 1252, 336)
    for x, key, name in ((111, "cutoff", "CUTOFF"), (279, "resonance", "RESONANCE"), (447, "env_mod", "ENV MOD"),
                         (615, "decay", "DECAY"), (802, "accent", "ACCENT"), (982, "tune", "TUNE"), (1162, "volume", "VOLUME")):
        p.knob(key, x, row, 46, name)
    p.end_labels(1162, row, 46, "MIN", "MAX")
    y = 492
    p.well(26, 354, 700, 578)
    p.header(363, 384, 260, "DISTORTION")
    p.key("distortion", 111, y, "ON", w=90)
    for x, key, name in ((279, "dist_drive", "DIST"), (447, "dist_tone", "TONE"), (615, "dist_level", "LEVEL")):
        p.knob(key, x, y, 46, name, name_dy=-82)
    for x0, x1 in ((712, 886), (898, 1066), (1078, 1252)):
        p.well(x0, 354, x1, 578)
    p.header(799, 384, 150, "WAVE")
    p.switch("waveform", 782, y, 2, row_h=48, touch=(720, 878), top=412, bottom=572)
    p.saw_icon(828, y - 28)
    p.square_icon(828, y + 28)
    p.header(982, 384, 144, "ACCENT")
    p.key("accent_hold", 982, y, "HOLD")
    p.header(1165, 384, 150, "QUALITY")
    p.switch("quality", 1142, y, 3, ["HQ", "AUTO", "ECO"], label_dx=36, row_h=48, touch=(1086, 1244), top=412, bottom=572)
    p.qlinks((["cutoff", "resonance", "env_mod", "decay"], (30, 128, 696, 330)),
             (["accent", "tune", "volume"], (716, 128, 1248, 330)),
             (["distortion", "dist_drive", "dist_tone", "dist_level"], (30, 358, 696, 576)),
             (["waveform", "accent_hold", "quality"], (716, 358, 1248, 576)))


def devil_fish(p):
    logo(p, "DEVIL FISH MODS  -  OFF: THE STANDARD 303")
    row = 238
    p.well(26, 124, 1024, 336)
    p.knob("soft_attack", 100, row, 46, "SOFT ATTACK")
    p.knob("normal_decay", 270, row, 46)
    p.knob("accent_decay", 440, row, 46)
    p.text(355, row - 80, "NORMAL  \u2014  DECAY  \u2014  ACCENT", 18)
    p.knob("filter_tracking", 610, row, 46, "FILTER TRACKING")
    p.knob("overdrive", 780, row, 46, "OVERDRIVE")
    p.knob("filter_fm", 950, row, 46, "FILTER FM")
    p.well(1040, 124, 1252, 336)
    p.header(1146, 156, 180, "SUB OSC")
    p.knob("sub_volume", 1146, row, 46)
    p.end_labels(1146, row, 46, "OFF", "MAX")
    y = 492
    for x0, x1 in ((26, 182), (192, 462), (472, 632), (642, 1024), (1040, 1252)):
        p.well(x0, 354, x1, 578)
    p.knob("slide_time", 100, y, 46, "SLIDE TIME", name_dy=-82)
    p.switch("sweep_speed", 288, y, 3, ["FAST", "NORM", "SLOW"], label_dx=34, label_side="l", name="SWEEP\nSPEED", name_dy=-62, row_h=40,
             touch=(198, 336), top=412, bottom=572)
    p.switch("accent_sweep", 394, y, 3, ["2", "1", "0"], label_dx=34, name="ACCENT\nSWEEP", name_dy=-62, row_h=40,
             touch=(348, 452), top=412, bottom=572)
    p.text(394, y + 64, "1, 0: HI RES", 14, "SemiBold", p.DIM)
    p.switch("muffler", 548, y, 3, ["2", "1", "0"], label_dx=34, name="MUFFLER", name_dy=-62, row_h=40,
             touch=(480, 624), top=412, bottom=572)
    p.header(833, 384, 260, "DEVIL FISH")
    p.key("devil_fish", 833, y, "ON")
    p.header(1146, 384, 180, "VOLUME")
    p.knob("volume", 1146, y, 46)
    p.end_labels(1146, y, 46, "MIN", "MAX")
    p.qlinks((["soft_attack", "normal_decay", "accent_decay", "filter_tracking"], (30, 128, 690, 330)),
             (["overdrive", "filter_fm", "sub_volume"], (704, 128, 1248, 330)),
             (["slide_time", "sweep_speed", "accent_sweep", "muffler"], (30, 358, 628, 576)),
             (["devil_fish", "volume"], (646, 358, 1248, 576)))


def keyboard(p):
    """The naming keyboard, over either tab while kb_open = 1."""
    p.wordmark(60, 66, NAME, 46)
    x0, y0, x1, y1 = NAME_FIELD
    p.text((x0 + x1) / 2, 28, "PRESET NAME", 15)
    p.header((x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, "", h=y1 - y0)
    p.text(RIGHT, 72, "MAX %d CHARACTERS" % FAV_NAME_MAX, 16, "SemiBold", p.DIM, "rm")
    p.well(26, 124, 1252, 578)
    kw, kh, pitch, row = 92, 72, 104, 86
    keys = dict(zip(KB_CHARS, (k for k, _ in KB_KEYS)))

    def key(name, left, line, w, caption, style="grey", size=20):
        p.button(name, left + w // 2, 176 + line * row, caption, w, kh, style, size)

    for line, chars in enumerate(("1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM")):
        left = 70 + line * 30
        for i, c in enumerate(chars):
            key(keys[c], left + i * pitch, line, kw, c, size=28)
        end = left + len(chars) * pitch
        if line == 0:
            key("kb_bksp", end, line, 1210 - end, "DEL")
        if line == 3:
            key("kb_space", end, line, 1210 - end, "SPACE")
    key("kb_shift", 70, 4, 200, "SHIFT")
    key("kb_cancel", 510, 4, 260, "CANCEL")
    key("kb_save", 950, 4, 260, "SAVE", "red")


TABS = [("303", tb303), ("DEVIL FISH", devil_fish)]
KEYBOARD = ("KEYBOARD", keyboard)
