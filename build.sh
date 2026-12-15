#!/usr/bin/env bash
# Build Acid-303 (src/Acid303Plugin.cpp) into build/folder/"sd88me - VST - <name>"/: arm32 (Force, MPC Live / One / X;
# glibc 2.29 at most) and arm64 (Live III).
#
# The plugin builder's framework, exports map, validator and host simulator with its zig compiler; its build.py is not
# called because it has no way to pass compiler flags, and the voice is built, as 1.x was, with -O3 -ffast-math
# (-fno-finite-math-only): the circuit solvers are the CPU load.
#
#   ./build.sh          the table, both targets, the folder (plugin.json, version.xml, Plugin Skins), validation
#   ./build.sh beta     the same as "Acid-303 2 Beta" (uid A30B): installs next to the release
#   ./build.sh test     the offline tests (tests/run.sh: ASan/UBSan/TSan) and the host simulator on an x86 build
# MPC_SDK: the plugin builder checkout. ZIG: zig 0.14.
set -euo pipefail
cd "$(dirname "$0")"
SDK="${MPC_SDK:-$HOME/mpc-plugin-builder-sdk}"
ZIG="${ZIG:-$(command -v zig || echo "$HOME/.local/zig/zig-x86_64-linux-0.14.1/zig")}"
[ -f "$SDK/framework/mpc_plugin.h" ] || { echo "need the plugin builder (MPC_SDK, now $SDK)" >&2; exit 1; }
NAME="Acid-303"; UID_="'A','3','0','3'"; UIDS=A303; SLUG=acid303
if [ "${1:-}" = beta ]; then NAME="Acid-303 2 Beta"; UID_="'A','3','0','B'"; UIDS=A30B; SLUG=acid303beta; fi
python3 tools/gen_params.py
python3 tools/check_skin.py
FLAGS=(-std=c++17 -pthread -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections
       -Wall -Wextra -O3 -ffast-math -fno-finite-math-only -I"$SDK/framework" -Isrc -Isrc/lemus
       -Wl,--gc-sections -Wl,-s -Wl,--version-script="$SDK/tools/exports.map")
SOURCES=(src/Acid303Plugin.cpp src/lemus_voice.cpp src/lemus_oversampler.cpp)

native() {   # an x86 build for the host simulator
  mkdir -p build/native
  "$ZIG" c++ "${FLAGS[@]}" -target x86_64-linux-gnu.2.31 -o build/native/acid303.so "${SOURCES[@]}"
  cp plugin.json build/native/
}

if [ "${1:-}" = test ]; then
  tests/run.sh
  native
  "$SDK/.sdk-tools/host_sim" build/native/acid303.so dump > build/native/params.json
  "$SDK/.sdk-tools/host_sim" build/native/acid303.so test --notes 36,48 --wav build/native/test.wav
  exit
fi

FOLDER="build/folder/sd88me - VST - $NAME"
rm -rf "build/folder/sd88me - VST - ${NAME:?}"; mkdir -p "$FOLDER/VST" "$FOLDER/Plugin Skins"
DEFS=(-DAC_NAME="\"$NAME\"" -DAC_UID="$UID_")
"$ZIG" c++ "${FLAGS[@]}" "${DEFS[@]}" -target arm-linux-gnueabihf.2.29 -mcpu=cortex_a17 -o "$FOLDER/VST/$SLUG-arm32.so" "${SOURCES[@]}" &
p32=$!
"$ZIG" c++ "${FLAGS[@]}" "${DEFS[@]}" -target aarch64-linux-gnu.2.31 -mcpu=cortex_a55 -o "$FOLDER/VST/$SLUG-arm64.so" "${SOURCES[@]}" &
p64=$!
wait "$p32"; wait "$p64"
for so in "$FOLDER"/VST/*.so; do   # the Force has glibc 2.29: refuse anything newer; only the entry point may be exported
  newest=$(readelf -V "$so" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
  exports=$(readelf --dyn-syms -W "$so" | awk '$5=="GLOBAL" && $7!="UND" {print $8}' | tr '\n' ' ')
  echo "$(basename "$so"): newest $newest, exports: $exports"
  case "$so" in *arm32.so) [ "$(printf '%s\n' "$newest" GLIBC_2.29 | sort -V | tail -1)" = GLIBC_2.29 ] || { echo "arm32 needs $newest (> 2.29)" >&2; exit 1; } ;; esac
done
python3 - "$NAME" "$SLUG" "$UIDS" "$FOLDER" <<'PY'
import json, sys
name, slug, uid, folder = sys.argv[1:]
m = json.load(open("plugin.json"))
m.update(name=name, uid=uid, file32="VST/%s-arm32.so" % slug, file64="VST/%s-arm64.so" % slug)
json.dump(m, open(folder + "/plugin.json", "w"), indent=2)
open(folder + "/version.xml", "w").write('<?xml version="1.0" encoding="utf-8"?>\n<plugincontent version="1.0">\n    <version>%s.0</version>\n    <uiversion>0.1.0.0</uiversion>\n</plugincontent>\n' % m["version"])
PY
if [ -d skins ]; then cp -r skins/. "$FOLDER/Plugin Skins/"
else   # until the native skin exists: the builder's default pages
  native
  "$SDK/.sdk-tools/host_sim" build/native/acid303.so dump > build/native/params.json
  python3 "$SDK/tools/gen_ui.py" --params build/native/params.json --out "$FOLDER/Plugin Skins" >/dev/null
fi
cp LICENSE "$FOLDER/"
python3 "$SDK/tools/validate.py" "$FOLDER" || true
echo "built: $FOLDER"
