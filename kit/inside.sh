#!/usr/bin/env bash
# kit/inside.sh DUMP OUT: the whole build, inside the kit's container (kit/build.sh starts it).
# Writes OUT/sd/switch/sm3dl/ (copy OUT/sd/switch to the SD card's switch folder) and keeps its
# work in OUT/.work (delete it to start from scratch; a second run reuses what it can).
# Release flags without -g (devkitPro's default has it): debug information for the 326 MB of
# generated code made a large shard take 367 s instead of 145 s and 14.6 MB instead of 1.1 MB;
# GCC's code is the same with and without it, and the symbol names stay for crash reports.
set -euo pipefail
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DUMP=$1; OUT=$2; JOBS=${JOBS:-$(nproc)}
W=$OUT/.work; mkdir -p "$W"
A32=$REPO/tools/sm3dl/native_a32_runtime
T0=$(date +%s)
step() { printf '\n[%s, %d min] %s\n' "$(date +%H:%M:%S)" $(( ($(date +%s) - T0) / 60 )) "$*"; }

step "1/7 Reading your dump"
python3 -I "$REPO/kit/extract_dump.py" "$DUMP" "$W/game"

step "2/7 Finding the game's functions"
python3 -E -s "$A32/discover_functions.py" --code "$W/game/code.bin" --exheader "$W/game/exheader.bin" \
  --output "$W/inventory.csv" --profile title --program-output "$W/aot_program.json" \
  --selection-output "$W/functions.json" > "$W/discover.log"

step "3/7 Translating the game's code to C++"
# The options of the training build the profile was made with (kit/profile/profile.json).
mapfile -t GEN_OPTIONS < <(python3 -I -c "import json,sys; print('\n'.join(json.load(open(sys.argv[1]))['generator_options']))" "$REPO/kit/profile/profile.json")
for i in "${!GEN_OPTIONS[@]}"; do [ "${GEN_OPTIONS[$i]}" = kit/profile/hot-functions.txt ] && GEN_OPTIONS[$i]="$REPO/kit/profile/hot-functions.txt"; done
rm -rf "$W/cpp.tmp"; mkdir -p "$W/cpp.tmp"
python3 -E -s "$A32/generate_whole_aot_cpp.py" --program "$W/aot_program.json" --selection "$W/functions.json" \
  --code "$W/game/code.bin" "${GEN_OPTIONS[@]}" --output "$W/cpp.tmp" > "$W/generate.log"
# Only the files whose content changed are replaced (new time stamps), so a second run recompiles
# only the pieces that changed (an unchanged run recompiles nothing).
if [ -d "$W/cpp" ]; then
  for f in "$W/cpp.tmp"/*; do b=${f##*/}; cmp -s "$f" "$W/cpp/$b" || cp "$f" "$W/cpp/$b"; done
  for f in "$W/cpp"/*; do [ -e "$W/cpp.tmp/${f##*/}" ] || rm -f "$f"; done
  rm -rf "$W/cpp.tmp"
else
  mv "$W/cpp.tmp" "$W/cpp"
fi
# The profile: only for generated C++ identical to the training build's.
PROFILE_ARGS=(-DSM3DL_WHOLE_AOT_PROFILE_MODE=none)
expected=$(python3 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['generated_sha256'])" "$REPO/kit/profile/profile.json")
actual=$(python3 -I "$REPO/kit/generated_digest.py" "$W/cpp")
if [ "$expected" = "$actual" ]; then
  # GCC names each .gcda after its object's path in the build folder ('/' -> '#').
  rm -rf "$W/profile"; mkdir -p "$W/profile"
  prefix="CMakeFiles#sm3dl_native_whole_aot.dir#$(printf '%s' "${W#/}/cpp" | tr '/' '#')#"
  for f in "$REPO/kit/profile/gcda/"*.gcda; do
    b=$(basename "$f")
    case "$b" in CMakeFiles#*) cp "$f" "$W/profile/$b" ;; *) cp "$f" "$W/profile/$prefix$b" ;; esac
  done
  PROFILE_ARGS=(-DSM3DL_WHOLE_AOT_PROFILE_MODE=use -DSM3DL_WHOLE_AOT_PROFILE_FILE="$W/profile")
  # The build does not see the counter files as inputs: when the profile changed since the last
  # build (a newer repository with the same translation), every game piece is compiled again.
  profile_sum=$(cat "$REPO/kit/profile/profile.json" "$REPO/kit/profile/gcda/"*.gcda | sha256sum | cut -c1-64)
  if [ -f "$W/profile.sha256" ] && [ "$(cat "$W/profile.sha256")" != "$profile_sum" ]; then
    touch "$W/cpp/"*
  fi
  echo "$profile_sum" > "$W/profile.sha256"
  echo "profile: matches this game version and generator ($(ls "$W/profile" | wc -l) files)"
elif [ "${KIT_ALLOW_NO_PROFILE:-0}" = 1 ]; then
  echo "profile: does NOT match (generated $actual); building without it (slower game code)"
else
  echo "profile: does NOT match this translation (expected $expected, got $actual)." >&2
  echo "The game code would be about twice as slow without it. Use the supported game version and" >&2
  echo "the repository's own generator, or set KIT_ALLOW_NO_PROFILE=1 to build without it." >&2
  exit 1
fi

step "4/7 Building the console's shader compiler (UAM)"
if [ ! -s "$W/uam/lib/libuam.a" ]; then
  "$REPO/tools/sm3dl/uam/fetch-uam.sh" "$W/uam-src"
  "$REPO/tools/sm3dl/uam/build-uam-inside.sh" "$W/uam-src" "$W/uam-build" "$W/uam"
fi

step "5/7 Configuring"
# The homebrew menu shows this version: the source commit names the code a tester built.
VERSION="0.1.0-$(git -c safe.directory='*' -C "$REPO" rev-parse --short=7 HEAD 2>/dev/null || echo local)"
mkdir -p "$W/build/sem_registro_a32"
cmake -S "$REPO" -B "$W/build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG" -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" \
  -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF -DSM3DL_DIRECT_AOT_PLUGIN=OFF \
  -DSM3DL_REQUIRE_WHOLE_AOT=ON -DSM3DL_REBUILD_WHOLE_AOT=ON -DSM3DL_REGENERATE_WHOLE_AOT=OFF \
  -DSM3DL_WHOLE_AOT_LEAN_STATS=ON -DSM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=OFF "${PROFILE_ARGS[@]}" \
  -DSM3DL_WHOLE_AOT_THINLTO=OFF -DSM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES="$JOBS" \
  -DSM3DL_WHOLE_AOT_GENERATED_DIR="$W/cpp" -DSM3DL_WHOLE_AOT_PROGRAM="$W/aot_program.json" \
  -DSM3DL_WHOLE_AOT_SELECTION="$W/functions.json" -DSM3DL_WHOLE_AOT_CODE_BIN="$W/game/code.bin" \
  -DSM3DL_WHOLE_AOT_EXHEADER="$W/game/exheader.bin" -DSM3DL_A32_AOT_GENERATED_DIR="$W/build/sem_registro_a32" \
  -DSM3DL_UAM_DIR="$W/uam" -DSM3DL_SWITCH_HEAP_MB=0 \
  -DSM3DL_SWITCH_NRO_NAME="$(cat "$W/game/title.txt")" -DSM3DL_SWITCH_NRO_AUTHOR="built with the sm3dl kit" \
  -DSM3DL_SWITCH_NRO_ICON="$W/game/icon.jpg" -DSM3DL_SWITCH_NRO_VERSION="$VERSION" > "$W/configure.log" 2>&1 \
  || { tail -30 "$W/configure.log"; exit 1; }

step "6/7 Compiling with $JOBS jobs (the longest step)"
ninja -C "$W/build" -j"$JOBS" sm3dl_native_game_nro > "$W/build.log" 2>&1 \
  || { grep -m5 -B2 -A10 "error" "$W/build.log"; exit 1; }

step "7/7 Making the SD card folder"
D=$OUT/sd/switch/sm3dl
mkdir -p "$D/game/exefs" "$D/config" "$D/savedata" "$D/logs" "$D/shadercache"
install -m 0644 "$W/build/sm3dl_native_game.nro" "$D/sm3dl.nro"
for f in code.bin exheader.bin romfs.bin; do
  cmp -s "$W/game/$f" "$D/game/$f" || install -m 0644 "$W/game/$f" "$D/game/$f"
done
cp -f "$W/game/exefs/"* "$D/game/exefs/"
( cd "$D/game" && python3 -E -s "$A32/build_process_manifest.py" --exheader exheader.bin --code-bin code.bin \
    --romfs-image romfs.bin --exefs-dir exefs --output sm3dl_native_process_manifest.json > /dev/null )
python3 -I - "$D/game/sm3dl_native_process_manifest.json" <<'PY'
import json, sys
path = sys.argv[1]
m = json.load(open(path)); s = m["source"]
s["code_bin_path"] = "code.bin"; s["exheader_path"] = "exheader.bin"; s["romfs_image_path"] = "romfs.bin"
if "exefs_directory" in s: s["exefs_directory"] = "exefs"
json.dump(m, open(path, "w"), indent=1)
PY
R=$(mktemp -d); mkdir -p "$R/shaders/opengl"
install -m 0644 "$REPO/runtime/three_ds_recomp/src/fast/shaders/opengl/default.shader.glsl" "$R/shaders/opengl/"
( cd "$R" && cmake -E tar cf resources.o2r --format=zip shaders ) && install -m 0644 "$R/resources.o2r" "$D/resources.o2r"
rm -rf "$R"
# Default settings, only where the card has none (a second build keeps the player's choices).
for f in "$REPO/kit/config-defaults/"*; do
  [ -e "$D/config/$(basename "$f")" ] || install -m 0644 "$f" "$D/config/"
done
step "Done in $(( ($(date +%s) - T0) / 60 )) min: copy $OUT/sd/switch to your SD card's switch folder"
