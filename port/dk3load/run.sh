#!/usr/bin/env bash
# Cloud container: builds dk3load.nro (if needed) and runs it in Ryujinx for
# both font modes (built-in 8x8 bitmap fallback and imstb_truetype.h TTF via
# config/menu_font.ttf), verifying CPU framebuffer animation + framebufferClose
# + clean handoff to Fast::Deko3d::Device on nwindowGetDefault().
#   BUILD=/home/user/build-switch-sm3dl port/dk3load/run.sh
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
BUILD=${BUILD:-$HOME/build-switch-sm3dl}
OUT=${OUT:-$HOME/cloud-emu/nro}
IMAGE=${IMAGE:-docker.io/devkitpro/devkita64:latest}
SECS=${SECS:-45}
SD=$("$REPO/port/cloud-ryujinx.sh" --sd)/switch/sm3dl
mkdir -p "$OUT" "$SD/logs" "$SD/config"

docker run --rm -u "$(id -u):$(id -g)" \
  -v "$REPO:$REPO:ro" -v "$BUILD:$BUILD:ro" -v "$OUT:$OUT" -w "$OUT" \
  "$IMAGE" "$REPO/port/dk3load/build.sh" "$REPO" "$BUILD" "$OUT"

run_case() {
  local name=$1
  local expect_font=$2
  rm -f "$SD/logs/dk3load.txt" "$SD/logs/deko3d.txt"
  "$REPO/port/cloud-ryujinx.sh" "$OUT/dk3load.nro" "$SECS" | tail -3
  if [ ! -f "$SD/logs/dk3load.txt" ]; then
    echo "FAIL ($name): logs/dk3load.txt was not written"
    exit 1
  fi
  cat "$SD/logs/dk3load.txt"
  if ! grep -q "^OK: loading screen framebuffer + deko3d handoff passed" "$SD/logs/dk3load.txt"; then
    echo "FAIL ($name): missing OK verdict"
    exit 1
  fi
  if ! grep -q "font=${expect_font}" "$SD/logs/dk3load.txt"; then
    echo "FAIL ($name): expected font=${expect_font}"
    exit 1
  fi
  echo "  ok    dk3load ($name: font=$expect_font)"
}

# Case 1: built-in 8x8 bitmap fallback (menu_system_font=0 avoids pl:u abort without firmware).
rm -f "$SD/config/"*
echo 0 > "$SD/config/menu_system_font"
echo 4 > "$SD/config/deko3d_swapchain_images"
run_case "bitmap-fallback" "bitmap8x8"

# Case 2: TrueType rasterizer via imstb_truetype.h using config/menu_font.ttf.
TTF=""
for cand in /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf; do
  if [ -f "$cand" ]; then TTF=$cand; break; fi
done
if [ -n "$TTF" ]; then
  cp "$TTF" "$SD/config/menu_font.ttf"
  run_case "ttf-imstb" "sdmc:/switch/sm3dl/config/menu_font.ttf"
  rm -f "$SD/config/menu_font.ttf"
else
  echo "  note  no host DejaVuSans.ttf found; skipped ttf-imstb Ryujinx case"
fi
