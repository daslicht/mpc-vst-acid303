# Acid-303

**A circuit-modelled TB-303 for Akai MPC and Force**, with the Devil Fish mods, a distortion, presets and a skin of its
own, as a native plugin.

Its voice is not a filter-and-oscillator imitation: every stage of the original (the oscillator and square shaper, the
four-capacitor transistor ladder filter and its resonance loop, the envelopes, accent sweep, slide and VCA) is solved
as a circuit, transistor by transistor, from Roland's service-notes schematic. The component values are fitted to a
real unit, so it is matched to the hardware: 3.0 dB average spectral distance from 400 recorded notes, against 2.2-2.5
dB between a real 303's own retakes.

It runs standalone on MPC OS (Force and MPC Live / One / X / Key; 32-bit and 64-bit builds), with no computer and no
other software.

## Screens

| **303**: the synth and the distortion | **DEVIL FISH**: the mods |
|---|---|
| ![303 tab](docs/img/303.png) | ![Devil Fish tab](docs/img/devil-fish.png) |

| The naming keyboard, for your own presets | |
|---|---|
| ![Keyboard](docs/img/keyboard.png) | |

(Pictures drawn from the skin's own files, at the MPC's 1280 x 628 plugin area.)

## New in 2.0

- **A new skin:** an aged, warm gold 303-style case, the same knobs and red keys, metal toggle switches.
- **Distortion**, modelled on the circuit of the Boss DS-1, stage by stage.
- **Presets:** 24 factory sounds, and your own, saved with an on-screen keyboard into MPC's PRESET menu.
- **SUB OSC is one knob** (0 is off). The **VCO OFF** switch is gone.
- **Q-Links in blocks of four**, each a section printed on the panel.
- **Fixes:** a note starting as the one before ends now gets its attack; ACCENT SWEEP and MUFFLER read back and load as
  set; MIDI is timed to the sample.

See [the release notes](docs/RELEASE-NOTES-2.0.0.md) for what changes in an existing project.

## Features

### 303 tab

- **CUTOFF, RESONANCE, ENV MOD, DECAY** (Q-Link bank 1).
- **ACCENT, TUNE** (±700 cents, as the service notes specify) and **VOLUME**, the master volume (bank 2).
- **DISTORTION** (bank 3): ON, DIST, TONE and LEVEL.
  - The DS-1's stages: transistor booster, op-amp gain, diode clipper, tone network and level. It runs at the voice's
    internal sample rate.
  - **DIST** runs from nearly clean to heavy at about the same loudness. It also sets how hard the pedal is fed, so it
    goes cleaner and a little further than the pedal's own knob would with this signal.
  - **LEVEL** balances the distorted sound against the clean one; at 5, with DIST at 5, they are about equal. VOLUME
    stays after it and does not change the distortion.
  - It works with the Devil Fish on or off. Off, it is not in the signal path.
- **WAVE** (saw / square), **ACCENT HOLD** (accents every note) and **QUALITY** (HQ / AUTO / ECO) (bank 4).

### Devil Fish tab

Robin Whittle's mods as on the TD-3-MO, built into the circuit model and checked against the figures in the Devil Fish
manual.

- **DEVIL FISH on/off.** Off is the standard 303. On, CUTOFF reaches about an octave further each way, ENV MOD has
  three times the range and goes down to zero, and DECAY sets the volume envelope (16 ms to 3 s, then a sustain level).
- **SOFT ATTACK**, 0.3-30 ms for non-accented notes. Notes start within 0.5 ms, and release decays smoothly from the
  end of the gate.
- **NORMAL DECAY** and **ACCENT DECAY**, 30 ms to 3 s each.
- **FILTER TRACKING**, up to 2.7 kHz per volt.
- **OVERDRIVE**, the oscillator into the filter at up to 66.6× normal.
- **SLIDE TIME**, 60-360 ms.
- **FILTER FM**, the VCA's output modulating the filter.
- **SWEEP SPEED** (fast / normal / slow), **ACCENT SWEEP** (0 / 1 / 2, with high resonance on 0 and 1) and **MUFFLER**
  (off / 1 / 2).
- **SUB OSC** (from the TD-3-MO): a square an octave down; its knob sets the level, 0 is off.
- Fuller bass: 32 Hz is down 1 dB instead of 5.
- A second **VOLUME** knob, the same control as on the 303 tab.

The Devil Fish circuit was never published, so the sweep-speed capacitor values and the muffler's clipping shape are
informed estimates that behave as the manual describes. Everything else follows the manual's figures. With the mods off
nothing of them is in the signal path, and every Devil Fish knob starts at the manual's "standard TB-303" setting, so
switching them on doesn't jump the sound.

### Presets

- The **PRESET** menu at the top of the plugin lists the factory presets: ten clean ones, four with distortion and ten
  Devil Fish ones. They are also preset files for MPC's browser (in the per-device downloads).
- **SAVE** (top of either tab) opens a keyboard with the picked preset's name, up to 20 characters. Its SAVE key stores
  the sound over your preset of that name, or in the first free slot (`U01` to `U64`).
- **DELETE** removes the picked preset of yours, at once.
- A preset holds the sound. **VOLUME and QUALITY stay as you set them.**
- Choosing the preset that is already picked does nothing, so it never undoes your edits; to reload it, choose another
  first. A project keeps its own sound.
- Your presets are shared by all projects, kept in the plugin's folder (`acid303-presets.dat`) and kept when you update
  with the installer. If you replace the folder by hand, keep that file.

## Playing it

Put Acid-303 on a plugin track, then play it from pads, a keyboard or the MPC sequencer:

- **Accent:** velocity 100 or more (or ACCENT HOLD).
- **Slide:** start a note before the previous one ends. The new note glides there without retriggering, through the
  original slide circuit. Releasing the newest of several held notes slides back to the one before. CC65 (portamento)
  also makes the next note slide while the gate is up.
- **From the Acid sequencer:** Acid's notes already carry accent (velocity) and slide (overlap plus CC65), so routing
  its MIDI output to an Acid-303 track plays the patterns as intended.
- **Classic acid line:**
  1. Start with DECAY low, ENV MOD high and RESONANCE high.
  2. Ride CUTOFF.
  3. Turn up ACCENT to make the accented notes shout.
- **MIDI control:** CC 20 cutoff, 21 resonance, 22 env mod, 23 decay, 24 accent, 25 tune, 26 volume, 27 wave,
  28 accent hold, 29 quality. NRPN n sets parameter n.

**QUALITY:** leave it on **AUTO** (ECO on 32-bit devices, HQ on 64-bit ones).

## Installing

Download from the [releases](https://github.com/sd88me/mpc-vst-acid303/releases), or install it with the Plugin Manager.

| Device | Download |
|---|---|
| **Force** and **MPC Live / Live II / One / X / Key 61** (32-bit ARM) | `Acid-303-<version>-mpc-armv7.zip` |
| **MPC Live III** and other 64-bit MPCs | `Acid-303-<version>-mpc-aarch64.zip` |
| Any MPC whose software has a `VST2 Plugins` folder, copied by hand | `Acid-303-<version>-mpc-sdk.zip` (one folder with both builds) |

- **Per-device zips:** unzip it and follow the included `INSTALL.md`: its `install.sh` copies the plugin folder to the
  device, registers it and restarts MPC. Installing this way needs root (SSH) access.
- **One-folder zip:** copy the folder `sd88me - VST - Acid-303` into `VST2 Plugins` at the root of a drive (external
  plugins switched on in MPC's preferences), then restart MPC. It has the factory presets in the PRESET menu, but not
  as separate preset files.

Then Acid-303 appears among the plugin instruments. Install it one way only, not both.

**Updating from 1.x:** install the zip for your device over it, the same way you installed 1.x. The plugin keeps its
name, its id and its parameter numbers.

## Where the voice comes from

The voice is the TB-303 machine from **[Lemus](https://github.com/lemus-dev/lemus)** (v0.1.3, `machines/tb303`), an
instrument host by the Lemus authors. It is played from MIDI or from the MPC's own sequencer.

What Lemus models, and how closely it matches:


- **The whole voice, part by part, from the schematic:**
  - the pitch DAC and slide circuit;
  - the exponential VCO with its saw core and the Q8 square-wave shaper;
  - the four-capacitor transistor ladder filter, with the Q21 output amplifier inside its resonance loop;
  - the main and volume envelope generators, the accent sweep and the gate conditioning;
  - the BA662 VCA and the output stage.
- **Solved as circuits, not approximated with filters:** the nonlinear stages (ladder, square shaper, envelope
  transistors, VCA chip) are solved as circuit equations at every sample. That's why accent "wow", resonance, slide
  and note starts behave like the hardware.
- **Checked against SPICE:** each circuit block is compared with a SPICE simulation of the same netlist, and most
  agree to within fractions of a dB.
- **Fitted to a real unit:** the trims and the part values the schematic leaves open are fitted to 400 recorded notes
  from a real TB-303 (Din Sync's reference set). Against those notes:
  - **Lemus:** 3.0 dB average spectral distance;
  - **Roland's own TB-303 software:** 3.3 dB;
  - **the real 303 against its own retakes:** 2.2–2.5 dB.

## What changed to make it run on a 32-bit MPC or Force

As published, the Lemus voice needs about **117% of one Force CPU core**: it can't keep up in real time. Acid-303
brings it down to about **33%** in ECO mode and **43%** in HQ mode (one voice, 44.1 kHz, measured on a Force). How
much the sound moved was measured against renders from the original code on ten test patterns:

- **HQ:** at most 0.03 dB average spectral change, at most 0.2 dB in the single worst moment.
- **ECO:** at most 0.04 dB average, at most 0.26 dB in the single worst moment.

For scale, a real 303 differs from its own retakes by about 2.2 dB on the same measure.

What was changed, all in `src/lemus/` (the git history has one commit per step):

- **Faster maths, same results:**
  - fast inline `exp`, and `tanh`/`expm1`/`log1p` built from it (accurate to about 1e-14);
  - the filter's five transistor-pair `tanh`s done four at a time with NEON;
  - the square shaper's exponentials done as a pair.
- **Smarter solvers:**
  - each Newton solver stops once its remaining error is far below anything audible;
  - exact slopes in the envelope solvers instead of numerical ones;
  - a third-order starting guess for the filter;
  - the square shaper usually finishes in one step.
- **An error in the original fixed:** the VCA's current solver could stop early after an accented note's gate
  closed. It is now solved in the junction voltage, where it converges reliably.
- **Envelopes at an adaptive rate:** the gate, envelope and accent circuits run every sample for 25 ms after any
  note, accent or slide change, then every other sample to 40 ms, then every fourth. Note starts and releases are
  untouched.
- **ECO mode:**
  - the filter and VCA run at 2× instead of 4×;
  - the oscillator and square shaper stay at 384 kHz, so aliasing is unchanged;
  - the filter's resonance is frequency-corrected so it stays where 4× puts it.
- **Unused work skipped:** while SAW is selected, the square shaper only keeps its bias state.
- **Leaner downsampling:** shorter oscillator downsampling filters, with a delay that keeps the original's timing
  between oscillator and envelopes.

These changes, and the percentages in this section, date from 1.x. With the distortion off, 2.0 renders as 1.0.2 does (80 dB or more under the signal, both
CPUs), except where a note starts as the previous one ends.

## CPU

2.0.0, measured on a Force (32-bit) and an MPC Live III (64-bit): one instance at 44.1 kHz, with `tools/bench.sh` of
mpc-vst-plugins changed to leave a short gap between notes. Figures are percentages of one audio block on one core,
**average / 99th percentile**.

| Playing single notes | Force | MPC Live III |
|---|---|---|
| AUTO (ECO on the Force, HQ on the Live III) | 20 / 43 | 9 / 16 |
| AUTO, distortion on | 22 / 45 | 10 / 17 |
| HQ | 28 / 51 | 9 / 16 |
| HQ, distortion on | 32 / 55 | 10 / 17 |
| ECO | 20 / 43 | 7 / 13 |
| AUTO, Devil Fish on | 23 / 47 | 10 / 17 |
| AUTO, Devil Fish and distortion on | 25 / 54 | 12 / 19 |

- **Worst single block while playing:** up to 74 % on the Force, 24 % on the Live III.
- **Sweeping many controls at once:** the 99th percentile reached about 70 % on the Force, with worst blocks of 86-106 %,
  so heavy knob movement there can click. On the Live III it was 21 %, worst 27 %.
- **Idle:** about 2 % on the Force and under 1 % on the Live III; the voice sleeps half a second after the last note.
- **Against 1.0.2** in the same test: averages within 2 points; the 99th percentile while playing 2-4 points higher,
  and about 10 points higher in the control sweep on the Force.

By the bench's limits (99th percentile up to 15 % passes, up to 35 % is a warning) the Live III is in the warning band
and the Force is over it. On a Force, use one instance, leave QUALITY on AUTO or ECO, and use fewer instances of other
heavy plugins if a project glitches.

## Building

Needs zig 0.14 and a checkout of Akai's [MPC Plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk)
(`MPC_SDK`, default `~/mpc-plugin-builder-sdk`).

```sh
./build.sh test              # offline host test with the real engine (ASan/UBSan/TSan) + the SDK's host simulator
./build.sh                   # both CPUs, with the skin -> build/folder/"sd88me - VST - Acid-303"/
./build.sh beta              # the same as "Acid-303 2 Beta" (its own id), to try next to the release
tools/package_catalog.sh     # the release zips -> dist/ (needs mpc-vst-plugins' tools: MPC_VST)
tests/compare_release.sh     # the sound against the released 1.0.2 binary, both CPUs (Docker, ARM emulation)
python3 tools/make_tui.py    # the skin (skins/): renders the case in Blender (tools/blender/Dockerfile)
tools/voicetest/build.sh && tools/voicetest/tbtest check tools/voicetest/golden   # voice vs the original renders
```

The parameter order is frozen in `vst/params.lock` (1.0.2's 24, then 2.0's, appended).

| | |
|---|---|
| `src/` | The plugin front end, presets and generated tables; `src/lemus/` the voice and the distortion |
| `vst/` | The parameters and their frozen order, the factory presets, the engine glue (and the 1.x build, no longer released) |
| `skin/`, `skins/` | The knob, key and lettering art; the skin as built |
| `tools/` | Table, skin, preset and packaging scripts |
| `tests/` | The offline host test, states saved by 1.0.2, the comparison with the release |

## Credits and licence

- **Voice:** [Lemus](https://github.com/lemus-dev/lemus) TB-303 machine (v0.1.3), AGPL-3.0. Acid-303 uses the voice
  only, not Lemus's emulated sequencer CPU, so you don't need any ROM. Acid-303 is a modified version and is AGPL-3.0
  too (`LICENSE`); its source is this repository.
- **Devil Fish:** the mods are by Robin Whittle (firstpr.com.au). Their behaviour is taken from his Devil Fish manual.
- **Toggle switch pictures:** from [CA-72](https://github.com/idlefoundry/ca-72), Copyright 2026 Idle Foundry Ltd.,
  GPL-3.0-or-later (`skin/assets/TOGGLES.md`).
- **Accent and slide over MIDI:** follows the convention of Roland's TB-303 software, the TB-03/TD-3 and Open303.
- **Plugin framework:** Akai's MPC Plugin SDK (MIT). **Installer and packaging:**
  [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins).
- **Fonts:** Univers 53 Extended and Earth Normal, as in the Acid sequencer (`skin/assets/FONTS.md`).

`THIRD-PARTY-NOTICES.txt` has the notices. TB-303 and TB-03 are Roland products, TD-3 and TD-3-MO are Behringer's, and
DS-1 is a Boss product. Acid-303 is not affiliated with Roland, Boss, Behringer, the Lemus authors, Robin Whittle or
Idle Foundry. The names only describe what is modelled.
