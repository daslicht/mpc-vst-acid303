"""The front end's own parameters, after the engine's (vst/params.json) in the VST order: the preset buttons, the
naming keyboard and the skin choice. The engine never sees them. vst/params.lock lists them too: append only."""

KB_CHARS = "1234567890QWERTYUIOPASDFGHJKLZXCVBNM-"
KB_KEYS = [("kb_" + ("dash" if c == "-" else c.lower()), "Key " + c) for c in KB_CHARS] + [
    ("kb_space", "Key Space"), ("kb_bksp", "Key Delete"), ("kb_shift", "Key Shift"), ("kb_cancel", "Key Cancel"),
    ("kb_save", "Key Save")]
LOCAL = [("fav_add", "Save Preset"), ("fav_del", "Delete Preset"), ("fav_name", "Preset Name"), ("kb_open", "Keyboard")] + KB_KEYS + [
    ("skin", "Skin")]

# local choice parameters (the rest are momentary keys or the preset name)
SKIN_OPTIONS = ["GOLD", "SILVER"]
LOCAL_OPTIONS = {"skin": SKIN_OPTIONS}

FAV_SLOTS = 64          # user presets in the PRESET menu, after the factory ones
FAV_NAME_MAX = 20       # "U01 " + 20 fills a VST program name

# parameters a preset does not hold: the master volume, the device's quality choice, and the retired controls
NOT_IN_PRESETS = {"volume", "quality", "sub_osc", "sub_level", "vco"}
