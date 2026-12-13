#!/usr/bin/env bash
# Builds (and optionally runs) the windowed executable (sm3dl_native_game) of
# any CTR title converted by tools/ctr/ctr_convert.py, on the Linux host,
# with the Vulkan renderer and the title profile selected by the program id
# (ctr_title_profile.h: another title gets the generic profile, without the
# SM3DL hooks).
#
# Usage:
#   tools/ctr/build_title_window.sh --work ~/sm3dl-work/conv/sm3dl \
#       [--jobs 2] [--no-build] [--run] [--seconds 20] \
#       [--shots <dir>] [--shot-start 120] [--shot-interval 240] \
#       [--width 1280] [--height 720] [-- <extra executable arguments>]
#
# Everything after `--` goes to sm3dl_native_game as is (for example
# `-- --input-timeline input.json` or `-- --frames 900`).
#
# <work> is the ctr_convert.py directory: extract/{code,exheader,romfs}.bin,
# cpp/ (the whole-AOT shards) and build/ (the same Ninja build as the boot
# probe: the shard objects are reused, only the rest of the runtime compiles).
#
#  1. compiles the sm3dl_native_game target with build_title_boot_probe.sh
#     --target sm3dl_native_game (nice, --jobs compile jobs, pauses at 85 °C);
#  2. with --run, runs the window for --seconds seconds (default 20) in
#     <work>/window (config, save data, empty resources) and writes a PNG of
#     the presented frame every --shot-interval frames from --shot-start on
#     into --shots (default <work>/shots). stderr goes to
#     <work>/window/stderr.log, the summary to <work>/window/summary.json.
#
# Variables: OPT (default -O0; the probe's shard objects are reused only with
# the same OPT), SM3DL_SHADER_PREPARATION (default sync: each PICA program is
# translated and compiled when it is first drawn, with short stalls, without
# the SM3DL pre-translated program family).
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
WORK="" JOBS=2 BUILD_STEP=1 RUN=0 SECONDS_LIMIT=20
SHOTS="" SHOT_START=120 SHOT_INTERVAL=240 WIDTH=1280 HEIGHT=720
EXTRA=()

usage() { sed -n '2,32p' "$0" | sed 's/^# \{0,1\}//'; exit "${1:-64}"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --work) WORK=$2; shift 2 ;;
    --jobs) JOBS=$2; shift 2 ;;
    --no-build) BUILD_STEP=0; shift ;;
    --run) RUN=1; shift ;;
    --seconds) SECONDS_LIMIT=$2; shift 2 ;;
    --shots) SHOTS=$2; shift 2 ;;
    --shot-start) SHOT_START=$2; shift 2 ;;
    --shot-interval) SHOT_INTERVAL=$2; shift 2 ;;
    --width) WIDTH=$2; shift 2 ;;
    --height) HEIGHT=$2; shift 2 ;;
    -h|--help) usage 0 ;;
    --) shift; EXTRA=("$@"); break ;;
    *) echo "unknown option: $1" >&2; usage ;;
  esac
done
[ -n "$WORK" ] || { echo "missing --work" >&2; usage; }
WORK=$(realpath "$WORK")
EXTRACT=$WORK/extract BUILD=$WORK/build
SHOTS=${SHOTS:-$WORK/shots}
for f in "$EXTRACT/code.bin" "$EXTRACT/exheader.bin" "$EXTRACT/romfs.bin"; do
  [ -f "$f" ] || { echo "does not exist: $f (run ctr_convert.py first)" >&2; exit 66; }
done

if [ "$BUILD_STEP" = 1 ]; then
  "$REPO/tools/ctr/build_title_boot_probe.sh" --shards "$WORK/cpp" \
    --code-bin "$EXTRACT/code.bin" --exheader "$EXTRACT/exheader.bin" \
    --romfs "$EXTRACT/romfs.bin" --build "$BUILD" --jobs "$JOBS" \
    --target sm3dl_native_game
fi
BIN=$BUILD/sm3dl_native_game
MANIFEST=$BUILD/title/process.json
[ -x "$BIN" ] || { echo "does not exist: $BIN" >&2; exit 66; }
# Always written again (cheap): picks up ExeFS sections extracted after the build.
mkdir -p "$BUILD/title"
EXEFS_ARGS=()
[ -d "$EXTRACT/exefs" ] && EXEFS_ARGS=(--exefs-dir "$EXTRACT/exefs")
KIT_TOOLS="$REPO/tools/sm3dl/native_a32_runtime/rust_aot/target/release/starboard-kit-tools"
if [ -x "$KIT_TOOLS" ] && [ "${KIT_RUST_TOOLS:-1}" != "0" ]; then
  "$KIT_TOOLS" process-manifest \
    --exheader "$EXTRACT/exheader.bin" --code-bin "$EXTRACT/code.bin" \
    --romfs-image "$EXTRACT/romfs.bin" ${EXEFS_ARGS[@]+"${EXEFS_ARGS[@]}"} \
    --output "$MANIFEST" > /dev/null
else
  python3 -I "$REPO/tools/sm3dl/native_a32_runtime/build_process_manifest.py" \
    --exheader "$EXTRACT/exheader.bin" --code-bin "$EXTRACT/code.bin" \
    --romfs-image "$EXTRACT/romfs.bin" ${EXEFS_ARGS[@]+"${EXEFS_ARGS[@]}"} \
    --output "$MANIFEST" > /dev/null
fi

RUN_DIR=$WORK/window
mkdir -p "$RUN_DIR/config" "$RUN_DIR/savedata" "$RUN_DIR/resources" "$SHOTS"
CMD=("$BIN"
     --a32-process-manifest "$MANIFEST"
     --resource-root "$RUN_DIR/resources"
     --config "$RUN_DIR/config/sm3dl_native_game.json"
     --save-data "$RUN_DIR/savedata"
     --ui-profile sm3dl
     --renderer vulkan
     --width "$WIDTH" --height "$HEIGHT"
     --max-seconds "$SECONDS_LIMIT"
     --output "$RUN_DIR/summary.json"
     --screenshot "$SHOTS/frame.png"
     --screenshot-sequence
     --screenshot-start-frame "$SHOT_START"
     --screenshot-interval "$SHOT_INTERVAL"
     ${EXTRA[@]+"${EXTRA[@]}"})
if [ "$RUN" = 0 ]; then
  printf 'to run:'; printf ' %q' "${CMD[@]}"; printf '\n'
  exit 0
fi
echo "running ${SECONDS_LIMIT} s: $BIN (screenshots in $SHOTS)"
cd "$RUN_DIR"
set +e
SM3DL_SHADER_PREPARATION=${SM3DL_SHADER_PREPARATION:-sync} \
  timeout --kill-after=10 $((SECONDS_LIMIT + 60)) "${CMD[@]}" \
  > "$RUN_DIR/stdout.log" 2> "$RUN_DIR/stderr.log"
STATUS=$?
set -e
echo "saída $STATUS; stderr: $RUN_DIR/stderr.log"
ls -1 "$SHOTS"/*.png 2>/dev/null || echo "nenhuma captura gravada"
exit "$STATUS"
