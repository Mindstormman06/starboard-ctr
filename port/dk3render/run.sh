#!/usr/bin/env bash
# Cloud container: runs dk3render in Ryujinx without and with
# config/deko3d_early_submit and compares the window pictures' hashes.
#   run.sh NRO [EARLY_SUBMIT_VALUE]     (default value 16)
# Needs: port/cloud-ryujinx.sh, docker with the devkitA64 image (for uam).
# Steps: 1. a run without a shader pack, in which the renderer writes the three
# stages' GL 4.3 texts to logs/deko3d_shaders/; 2. the pack from those texts
# (tools/oot3d/deko3d_shader_pack.py with uam); 3. a run with the scene in
# one piece; 4. a run with the scene in parts; 5. the two hash lists compared.
set -uo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
NRO=${1:?usage: run.sh dk3render.nro [EARLY_SUBMIT_VALUE]}
VALUE=${2:-16}
SECS=${SECS:-150}
IMAGE=${IMAGE:-docker.io/devkitpro/devkita64:latest}
SD=$("$REPO/port/cloud-ryujinx.sh" --sd)/switch/sm3dl
WORK=${WORK:-$HOME/cloud-emu/dk3render}
mkdir -p "$SD/logs" "$SD/config" "$SD/shadercache" "$WORK"
run() { # run NAME
  rm -f "$SD/logs/dk3render.txt" "$SD/logs/deko3d.txt"
  "$REPO/port/cloud-ryujinx.sh" "$NRO" "$SECS" ${RYU_ARGS:+-- $RYU_ARGS} | tail -1
  cp "$SD/logs/dk3render.txt" "$WORK/$1.txt" 2>/dev/null
  cp "$SD/logs/deko3d.txt" "$WORK/$1.deko3d.txt" 2>/dev/null
  grep -E "^(frames|done)" "$WORK/$1.txt" 2>/dev/null
  grep -E "programs \(shutdown\)|pica \(shutdown\)" "$WORK/$1.deko3d.txt" 2>/dev/null | cut -c1-260
}
# CONFIG="name=value name ..." adds config files for all runs (for example
# CONFIG="resolution_scale=3 deko3d_present_thread"); RYU_ARGS="--disable-docked-mode"
# runs handheld.
rm -f "$SD/config/"*
echo 4 > "$SD/config/deko3d_swapchain_images"
for item in ${CONFIG:-}; do
  case $item in *=*) echo "${item#*=}" > "$SD/config/${item%%=*}" ;; *) : > "$SD/config/$item" ;; esac
done
if [ ! -f "$WORK/deko3d.pack" ] || [ "${REPACK:-0}" = 1 ]; then
  rm -rf "$SD/logs/deko3d_shaders" "$SD/shadercache/deko3d.pack" "$WORK/texts" "$WORK/deko3d.pack"
  mkdir -p "$WORK/texts"
  # A missing vertex stage hides its draws' fragment stages, so the texts come
  # in rounds: run, add what was written to the pack, until nothing is missing.
  for round in 1 2 3 4; do
    echo "== 1.$round run for the missing shader texts"
    run "nopack$round"
    if grep -q "missing=0 " "$WORK/nopack$round.deko3d.txt"; then break; fi
    cp "$SD/logs/deko3d_shaders/"*.glsl "$WORK/texts/" 2>/dev/null
    ls "$WORK/texts"
    echo "== 2.$round the pack"
    docker run --rm -v "$REPO:$REPO:ro" -v "$WORK:$WORK" "$IMAGE" python3 "$REPO/tools/oot3d/deko3d_shader_pack.py" \
      --glsl "$WORK/texts" -o "$WORK/deko3d.pack" --uam /opt/devkitpro/tools/bin/uam -j 2 2>&1 | tail -4
    [ -f "$WORK/deko3d.pack" ] || { echo "no pack"; exit 1; }
    cp "$WORK/deko3d.pack" "$SD/shadercache/deko3d.pack"
  done
fi
cp "$WORK/deko3d.pack" "$SD/shadercache/deko3d.pack"
echo "== 3. the scene in one piece"
run whole
echo "== 4. the scene in parts (config/deko3d_early_submit = $VALUE)"
echo "$VALUE" > "$SD/config/deko3d_early_submit"
run parts
rm -f "$SD/config/deko3d_early_submit"
grep -o "part_submits_per_frame=[0-9.]*" "$WORK/parts.txt" | tail -1
echo "== 5. the pictures"
grep "^hash" "$WORK/whole.txt" > "$WORK/whole.hashes"
grep "^hash" "$WORK/parts.txt" > "$WORK/parts.hashes"
COUNT=$(grep -c "" "$WORK/whole.hashes")
DISTINCT=$(awk '{print $4}' "$WORK/whole.hashes" | sort -u | grep -c "")
if [ "$COUNT" -gt 0 ] && [ "$DISTINCT" -gt 1 ] && cmp -s "$WORK/whole.hashes" "$WORK/parts.hashes" &&
   grep -q "missing=0 " "$WORK/whole.deko3d.txt"; then
  echo "OK: $COUNT pictures identical with and without parts ($DISTINCT different pictures among them)"
else
  echo "FAIL: the hash lists differ, are empty or show one picture only, or a stage was missing"
  diff "$WORK/whole.hashes" "$WORK/parts.hashes" | head -10
  exit 1
fi
