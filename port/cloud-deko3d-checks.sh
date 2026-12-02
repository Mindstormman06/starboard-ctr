#!/usr/bin/env bash
# One command for a cloud container: builds the Switch runtime library and the
# three dump-free deko3d programs, runs them in Ryujinx (software Vulkan) and
# prints a verdict per program.
#
#   port/cloud-deko3d-checks.sh            all three
#   port/cloud-deko3d-checks.sh render     only the named ones (parts, device, render)
#
# parts   port/dk3parts: deko3d itself (state across lists, control memory)
# device  port/dk3device: the port's gfx_deko3d_device.o with scene parts
# render  port/dk3render: the port's whole deko3d renderer with synthetic draws;
#         pictures with the scene in one piece and in parts must be the same
#
# Needs docker with docker.io/devkitpro/devkita64 (start dockerd by hand when
# no daemon runs) and what port/cloud-ryujinx.sh needs. The first build of the
# runtime library takes about 25 minutes on four cores. Functional checks: an
# emulator's GPU timestamps are not times. Written 2026-12-01.
set -uo pipefail
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BUILD=${BUILD:-$HOME/build-switch}
OUT=${OUT:-$HOME/cloud-emu/nro}
IMAGE=${IMAGE:-docker.io/devkitpro/devkita64:latest}
WHAT=("$@"); [ ${#WHAT[@]} -eq 0 ] && WHAT=(parts device render)
mkdir -p "$OUT"
in_container() { docker run --rm -u "$(id -u):$(id -g)" -v "$REPO:$REPO:ro" -v "$BUILD:$BUILD" -v "$OUT:$OUT" -w "$OUT" "$IMAGE" "$@"; }
SD=$("$REPO/port/cloud-ryujinx.sh" --sd)/switch/sm3dl
failed=0
verdict() { if [ "$2" = 0 ]; then echo "  ok    $1"; else echo "  FAIL  $1"; failed=1; fi; }

JOBS=${JOBS:-$(nproc)} "$REPO/port/cloud-switch-check.sh" three_ds_recomp_runtime || exit 1
OBJ=$BUILD/three_ds_recomp_runtime/src/CMakeFiles/three_ds_recomp_runtime.dir/fast/backends/gfx_deko3d_device.o
for what in "${WHAT[@]}"; do
  case $what in
    parts)
      cp "$REPO/port/dk3parts/main.cpp" "$REPO/port/dk3parts/build.sh" "$OUT/" &&
        in_container ./build.sh > "$OUT/dk3parts.build.log" 2>&1 || { verdict "dk3parts build" 1; continue; }
      rm -f "$SD/config/"* "$SD/logs/dk3parts.txt"
      "$REPO/port/cloud-ryujinx.sh" "$OUT/dk3parts.nro" 60 | tail -1
      grep -E "^(1|5) " "$SD/logs/dk3parts.txt" 2>/dev/null
      grep -q "^1 state across lists: OK" "$SD/logs/dk3parts.txt" 2>/dev/null &&
        grep -q "^5  12 lists per frame.*+0 bytes" "$SD/logs/dk3parts.txt" && grep -q "^done" "$SD/logs/dk3parts.txt"
      verdict "dk3parts (state across lists; no heap growth at 12 lists per frame)" $?
      ;;
    device)
      in_container "$REPO/port/dk3device/build.sh" "$REPO" "$OBJ" "$OUT" > "$OUT/dk3device.build.log" 2>&1 ||
        { verdict "dk3device build" 1; continue; }
      rm -f "$SD/config/"* "$SD/logs/dk3device.txt"; echo 4 > "$SD/config/deko3d_swapchain_images"
      "$REPO/port/cloud-ryujinx.sh" "$OUT/dk3device.nro" 100 | tail -1
      grep -E "^(OK|FAIL)" "$SD/logs/dk3device.txt" 2>/dev/null | cut -c1-150
      grep -q "^all cases OK" "$SD/logs/dk3device.txt" 2>/dev/null
      verdict "dk3device (the port's device layer with scene parts)" $?
      ;;
    render)
      in_container "$REPO/port/dk3render/build.sh" "$REPO" "$BUILD" "$OUT" > "$OUT/dk3render.build.log" 2>&1 ||
        { verdict "dk3render build" 1; continue; }
      SECS=${SECS:-100} "$REPO/port/dk3render/run.sh" "$OUT/dk3render.nro" 16 > "$OUT/dk3render.run.log" 2>&1
      code=$?
      grep -E "^(OK|FAIL)|part_submits" "$OUT/dk3render.run.log"
      verdict "dk3render (the port's renderer: pictures the same with and without parts)" $code
      ;;
    *) echo "unknown: $what (parts, device, render)"; failed=1 ;;
  esac
done
exit $failed
