#!/usr/bin/env bash
# Builds dk3render.nro: main.cpp linked with the Switch build's runtime
# library (the port's whole deko3d renderer; no game code, no dump).
#   build.sh REPO BUILD [OUT_DIR]
# BUILD: a Switch build directory of REPO in which three_ds_recomp_runtime was
# built (port/cloud-switch-check.sh three_ds_recomp_runtime; ~/build-switch).
# Run inside the Switch toolchain container. The .nro is a build product.
set -euo pipefail
REPO=$1; BUILD=$2; OUT=${3:-$PWD}
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
D=${DEVKITPRO:-/opt/devkitpro}
export PATH=$D/devkitA64/bin:$D/tools/bin:$PATH
mkdir -p "$OUT"
# main.cpp is compiled like the renderer's own files: the compile command of
# gfx_deko3d.cpp with the source and the object replaced.
OBJ=three_ds_recomp_runtime/src/CMakeFiles/three_ds_recomp_runtime.dir/fast/backends/gfx_deko3d.o
CMD=$(ninja -C "$BUILD" -t commands "$OBJ" | grep -- "-o $OBJ" | tail -1)
[ -n "$CMD" ] || { echo "no compile command for $OBJ in $BUILD" >&2; exit 1; }
CMD=${CMD/-o $OBJ/-o $OUT/dk3render-main.o}
CMD=$(printf '%s' "$CMD" | sed -e "s| -c [^ ]*gfx_deko3d\.cpp| -c $HERE/main.cpp|" -e 's| -MD -MT [^ ]* -MF [^ ]*||')
(cd "$BUILD" && eval "$CMD -I$REPO/runtime/three_ds_recomp/src/fast/backends")
A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
LIBS=$(find "$BUILD" -name '*.a' | sort | tr '\n' ' ')
aarch64-none-elf-g++ -specs="$D/libnx/switch.specs" $A "$OUT/dk3render-main.o" \
  -Wl,--start-group $LIBS -Wl,--end-group -Wl,--gc-sections \
  -L"$D/portlibs/switch/lib" -L"$D/libnx/lib" ${EXTRA_LIBS:--lz} -ldeko3d -lnx -o "$OUT/dk3render.elf"
nacptool --create "dk3render" "sm3dl port" "1.0" "$OUT/dk3render.nacp" > /dev/null
elf2nro "$OUT/dk3render.elf" "$OUT/dk3render.nro" --nacp="$OUT/dk3render.nacp" > /dev/null
ls -l "$OUT/dk3render.nro"
