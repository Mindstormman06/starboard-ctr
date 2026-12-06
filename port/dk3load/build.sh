#!/usr/bin/env bash
# Builds dk3load.nro: main.cpp linked with sm3dl_switch_loading_screen.cpp and
# the Switch build's gfx_deko3d_device.o (no game code, no dump needed).
#   build.sh REPO BUILD [OUT_DIR]
# Run inside the Switch toolchain container (docker.io/devkitpro/devkita64).
set -euo pipefail
REPO=$1; BUILD=$2; OUT=${3:-$PWD}
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
D=${DEVKITPRO:-/opt/devkitpro}
OBJ="$BUILD/three_ds_recomp_runtime/src/CMakeFiles/three_ds_recomp_runtime.dir/fast/backends/gfx_deko3d_device.o"
IMGUI_DIR="$BUILD/_deps/imgui-src"
[ -f "$OBJ" ] || { echo "missing $OBJ (run port/cloud-switch-check.sh first)" >&2; exit 1; }
[ -f "$IMGUI_DIR/imstb_truetype.h" ] || { echo "missing $IMGUI_DIR/imstb_truetype.h" >&2; exit 1; }

A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
CXXFLAGS="$A -O2 -std=gnu++20 -Wall -D__SWITCH__"
mkdir -p "$OUT"

"$D/devkitA64/bin/aarch64-none-elf-g++" $CXXFLAGS \
  -I"$D/libnx/include" \
  -I"$REPO/tools/sm3dl/native_game_runtime" \
  -I"$IMGUI_DIR" \
  -c "$REPO/tools/sm3dl/native_game_runtime/sm3dl_switch_loading_screen.cpp" \
  -o "$OUT/dk3load-screen.o"

"$D/devkitA64/bin/aarch64-none-elf-g++" $CXXFLAGS \
  -I"$D/libnx/include" \
  -I"$REPO/tools/sm3dl/native_game_runtime" \
  -I"$REPO/runtime/three_ds_recomp/include" \
  -I"$REPO/runtime/three_ds_recomp/src/fast/backends" \
  -c "$HERE/main.cpp" \
  -o "$OUT/dk3load-main.o"

EXTRA_UNWIND=()
if [ -f "$BUILD/unwind-dw2-nogcs.o" ]; then
  EXTRA_UNWIND=("$BUILD/unwind-dw2-nogcs.o")
fi

"$D/devkitA64/bin/aarch64-none-elf-g++" -specs="$D/libnx/switch.specs" $A \
  "$OUT/dk3load-main.o" "$OUT/dk3load-screen.o" "$OBJ" "${EXTRA_UNWIND[@]}" \
  -L"$D/libnx/lib" -ldeko3d -lnx -o "$OUT/dk3load.elf"

"$D/tools/bin/nacptool" --create "dk3load" "sm3dl port" "1.0" "$OUT/dk3load.nacp" > /dev/null
"$D/tools/bin/elf2nro" "$OUT/dk3load.elf" "$OUT/dk3load.nro" --nacp="$OUT/dk3load.nacp" > /dev/null
ls -l "$OUT/dk3load.nro"
