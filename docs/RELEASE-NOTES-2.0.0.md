# Acid-303 2.0.0

Acid-303 now runs on Akai's MPC Plugin SDK, with a new skin, a distortion and presets. It is the same circuit-modelled
voice and the same plugin (name, id and parameter numbers), so projects saved with 1.x open in it. Install it over 1.x.

**New**
- **A new skin:** an aged warm gold 303-style case, the same knobs and red keys, metal toggle switches.
- **Distortion**, modelled on the circuit of the Boss DS-1: ON, DIST, TONE, LEVEL. DIST runs from nearly clean to heavy
  at about the same loudness.
- **VOLUME is the master volume**, after the distortion. It is on both tabs.
- **24 factory presets**, and **your own**: SAVE names the sound with an on-screen keyboard and adds it to the PRESET
  menu (U01 to U64); DELETE removes the picked one. Presets leave VOLUME and QUALITY alone.
- **SUB OSC is one knob**, 0 is off.
- **Layout:** the distortion is on the 303 tab, DEVIL FISH on/off on its own tab. **Q-Links in blocks of four.**

**Fixed**
- A note that starts as the previous one ends now gets its attack (it played on at the faded level).
- ACCENT SWEEP and MUFFLER showed their end positions swapped, and every project load swapped them again.
- MIDI is applied at its exact position in the audio block.

**What changes in a project saved with 1.x**
- It opens with its sound. Old SUB OSC settings carry over to the new knob (LOW, MID, HIGH become 2.5, 5, 10).
- **VCO OFF is removed:** a project saved with it plays with the oscillator on.
- Automation or controller mappings on the old SUB OSC switch, SUB LEVEL or VCO do nothing (they show as "(unused)").
- ACCENT SWEEP and MUFFLER load as they were saved. If 1.x had swapped them in that project, check them once.

**Downloads**: `*-mpc-armv7.zip` for the Force and 32-bit MPCs, `*-mpc-aarch64.zip` for the MPC Live III and other
64-bit MPCs. `*-mpc-sdk.zip` is one folder for both, to copy by hand into `VST2 Plugins` on a drive (see the README);
updating from 1.x, use the zip for your device. Restart MPC after installing.

**Tested**: on an MPC Live III, including opening a project saved with 1.x (its 303-tab settings came back intact).
The Force (32-bit) build passes the offline tests, but 2.0 has not been run on a Force yet. The zips' `install.sh` and
the one-folder zip have not been tried on a device as packaged. CPU use has not been re-measured for 2.0. Reports
welcome.
