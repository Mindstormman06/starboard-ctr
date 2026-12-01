#!/usr/bin/env bash
# Builds dk3device.nro: main.cpp linked with the port's own deko3d device
# object as the Switch build compiled it (no game code, no dump needed).
#   build.sh REPO DEVICE_OBJECT [OUT_DIR]
# REPO: the source tree; DEVICE_OBJECT: gfx_deko3d_device.o (or .cpp.o) of a
# Switch build of that tree, e.g.
#   <build>/three_ds_recomp_runtime/src/CMakeFiles/three_ds_recomp_runtime.dir/fast/backends/gfx_deko3d_device.o
# (port/cloud-switch-check.sh builds it in ~/build-switch). Run inside the
# Switch toolchain container. The .nro is a build product: do not commit it.
set -euo pipefail
REPO=$1; OBJ=$2; OUT=${3:-$PWD}
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
D=${DEVKITPRO:-/opt/devkitpro}
A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
mkdir -p "$OUT"
"$D/devkitA64/bin/aarch64-none-elf-g++" $A -O2 -std=gnu++20 -Wall -D__SWITCH__ \
  -I"$D/libnx/include" -I"$REPO/runtime/three_ds_recomp/include" -I"$REPO/runtime/three_ds_recomp/src/fast/backends" \
  -c "$HERE/main.cpp" -o "$OUT/dk3device-main.o"
"$D/devkitA64/bin/aarch64-none-elf-g++" -specs="$D/libnx/switch.specs" $A "$OUT/dk3device-main.o" "$OBJ" \
  -L"$D/libnx/lib" -ldeko3d -lnx -o "$OUT/dk3device.elf"
"$D/tools/bin/nacptool" --create "dk3device" "sm3dl port" "1.0" "$OUT/dk3device.nacp" > /dev/null
"$D/tools/bin/elf2nro" "$OUT/dk3device.elf" "$OUT/dk3device.nro" --nacp="$OUT/dk3device.nacp" > /dev/null
ls -l "$OUT/dk3device.nro"
