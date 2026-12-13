#!/usr/bin/env bash
# Builds (and optionally runs) the boot probe of any CTR title from the
# whole-AOT shards (whole_aot_cpp.py), on the Linux host, at -O0.
#
# Usage:
#   tools/ctr/build_title_boot_probe.sh \
#       --shards ~/sm3dl-work/games/sm3dl/cpp \
#       --code-bin ~/sm3dl-work/games/sm3dl/extract/code.bin \
#       --exheader ~/sm3dl-work/games/sm3dl/extract/exheader.bin \
#       --romfs ~/sm3dl-work/games/sm3dl/extract/romfs.bin \
#       [--build ~/sm3dl-work/build-ctr-sm3dl] [--jobs 2] [--run] \
#       [--vblanks 2] [--title-profile auto|sm3dl|generic] [--configure-only]
#       [--complete-gpu-work] [--target ctr_title_boot_probe]
#
# Steps:
#  1. configures a Debug Ninja build with only the title's whole-AOT
#     (SM3DL_WHOLE_AOT_GENERATED_DIR=--shards, SM3DL_REBUILD_WHOLE_AOT=ON,
#     SM3DL_REGENERATE_WHOLE_AOT=OFF, outside product mode, without the SM3DL
#     A32 block registry) and compiles the ctr_title_boot_probe target at -O0
#     with nice and at most --jobs compile jobs (default 2). When the CPU
#     package reaches LIMITE (85 °C) the build pauses until RETOMA (75 °C);
#  2. writes the process manifest (build_process_manifest.py: ExHeader
#     layout, the program id that selects the title profile, RomFS window);
#  3. with --run, runs the probe: JSON report in <build>/title/report.json and
#     stderr (services without HLE, unimplemented SVCs, faults) in
#     <build>/title/stderr.log. The summary lists the frame boundaries
#     (ctr_frame_boundary.h); with --complete-gpu-work the probe completes the
#     work deferred to the GPU (P3D/PSC/PPF) and the game gets past frame 1.
#
# --target selects another target of the same build (e.g. sm3dl_native_game,
# the windowed executable; tools/ctr/build_title_window.sh uses this). With
# another target step 3 (--run of the probe) does not apply.
#
# Variables: OPT (C++ flags, default "-O0"), DEPS_FROM (the _deps directory of
# a configured host build, so the dependencies are not downloaded again;
# default ~/sm3dl-work/build-host-tests/_deps), HOST_DEPS (prefix with
# nlohmann_json/tinyxml2/Vulkan headers, default ~/sm3dl-work/host-deps),
# LIMITE/RETOMA (pause and resume temperatures in °C), NINJA_EXTRA (extra
# ninja flags, e.g. "-k 0").
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
SHARDS="" CODE_BIN="" EXHEADER="" ROMFS=""
BUILD="$HOME/sm3dl-work/build-ctr-title"
JOBS=2 RUN=0 VBLANKS=2 PROFILE=auto CONFIGURE_ONLY=0 GPU_WORK=0
TARGET=ctr_title_boot_probe
OPT=${OPT:--O0}
DEPS_FROM=${DEPS_FROM:-$HOME/sm3dl-work/build-host-tests/_deps}
# Prefix with nlohmann_json, tinyxml2 and the Vulkan headers (the host-deps
# of the laptop host build); empty when the system has them all.
HOST_DEPS=${HOST_DEPS:-$HOME/sm3dl-work/host-deps}
LIMITE=${LIMITE:-85}
RETOMA=${RETOMA:-75}

usage() { sed -n '2,39p' "$0" | sed 's/^# \{0,1\}//'; exit "${1:-64}"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --shards) SHARDS=$2; shift 2 ;;
    --code-bin) CODE_BIN=$2; shift 2 ;;
    --exheader) EXHEADER=$2; shift 2 ;;
    --romfs) ROMFS=$2; shift 2 ;;
    --build) BUILD=$2; shift 2 ;;
    --jobs) JOBS=$2; shift 2 ;;
    --vblanks) VBLANKS=$2; shift 2 ;;
    --title-profile) PROFILE=$2; shift 2 ;;
    --run) RUN=1; shift ;;
    --configure-only) CONFIGURE_ONLY=1; shift ;;
    --complete-gpu-work) GPU_WORK=1; shift ;;
    --target) TARGET=$2; shift 2 ;;
    -h|--help) usage 0 ;;
    *) echo "unknown option: $1" >&2; usage ;;
  esac
done

for pair in "shards:$SHARDS" "code-bin:$CODE_BIN" "exheader:$EXHEADER" "romfs:$ROMFS"; do
  [ -n "${pair#*:}" ] || { echo "missing --${pair%%:*}" >&2; usage; }
done
SHARDS=$(realpath "$SHARDS"); CODE_BIN=$(realpath "$CODE_BIN")
EXHEADER=$(realpath "$EXHEADER"); ROMFS=$(realpath "$ROMFS")
mkdir -p "$BUILD"; BUILD=$(realpath "$BUILD")

for f in "$SHARDS/sm3dl_whole_aot_generated.h" "$SHARDS/sm3dl_whole_aot_generated.cpp" \
         "$CODE_BIN" "$EXHEADER" "$ROMFS"; do
  [ -f "$f" ] || { echo "does not exist: $f" >&2; exit 66; }
done
NSHARDS=$(find "$SHARDS" -maxdepth 1 -name 'sm3dl_whole_aot_shard_*.cpp' | wc -l)
echo "shards: $NSHARDS in $SHARDS"
[ -f "$SHARDS/whole_aot_cpp_manifest.json" ] || echo "warning: no whole_aot_cpp_manifest.json (only product mode needs it)"

# --- 1. configure ------------------------------------------------------------
LAUNCHER=()
command -v ccache >/dev/null && LAUNCHER=(-DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache)
DEPS=()
if [ -d "$DEPS_FROM" ]; then
  for dep in dxc ffx imgui monocypher ngx nri prism shadermake threadpool vma vulkan_headers zstd; do
    [ -d "$DEPS_FROM/$dep-src" ] && DEPS+=("-DFETCHCONTENT_SOURCE_DIR_${dep^^}=$DEPS_FROM/$dep-src")
  done
fi
if [ -n "$HOST_DEPS" ] && [ -d "$HOST_DEPS" ]; then
  DEPS+=("-DCMAKE_PREFIX_PATH=$HOST_DEPS")
  [ -f "$HOST_DEPS/include/vulkan/vulkan.h" ] && DEPS+=("-DVulkan_INCLUDE_DIR=$HOST_DEPS/include")
fi
mkdir -p "$BUILD/sem_registro_a32"   # empty: no sm3dl_native_a32_aot (SM3DL)
echo "configuring $BUILD (OPT=$OPT)"
cmake -S "$REPO" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  "-DCMAKE_CXX_FLAGS_DEBUG=$OPT" "-DCMAKE_C_FLAGS_DEBUG=$OPT" \
  "${LAUNCHER[@]}" "${DEPS[@]}" \
  -DSM3DL_WHOLE_AOT_GENERATED_DIR="$SHARDS" \
  -DSM3DL_REBUILD_WHOLE_AOT=ON \
  -DSM3DL_REGENERATE_WHOLE_AOT=OFF \
  -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF \
  -DSM3DL_DIRECT_AOT_PLUGIN=OFF \
  -DSM3DL_REQUIRE_WHOLE_AOT=ON \
  -DSM3DL_WHOLE_AOT_LEAN_STATS=OFF \
  -DSM3DL_WHOLE_AOT_PROFILE_MODE=none \
  -DSM3DL_WHOLE_AOT_THINLTO=OFF \
  -DSM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES="$JOBS" \
  -DSM3DL_A32_AOT_GENERATED_DIR="$BUILD/sem_registro_a32" \
  -DTHREE_DS_RECOMP_ENABLE_SSSR=OFF -DTHREE_DS_RECOMP_ENABLE_CACAO=OFF \
  > "$BUILD/configure.log" 2>&1 || { tail -30 "$BUILD/configure.log"; exit 1; }
[ "$CONFIGURE_ONLY" = 1 ] && { echo "configured: $BUILD"; exit 0; }

# --- 2. compile (nice, -j JOBS, temperature ceiling) ---------------------------
temp() { sensors 2>/dev/null | awk '/^(Package id 0|Tctl):/ {gsub(/[+°C]/, "", $2); gsub(/[+°C]/, "", $4); v=($1=="Tctl:")?$2:$4; print int(v); exit}'; }
# Regenerates build.ninja first (the shard glob forces a CMake re-run and the
# dry run would count 0 steps).
ninja -C "$BUILD" build.ninja > /dev/null 2>&1 || true
ETAPAS=$(cd "$BUILD" && ninja -n "$TARGET" | grep -c -E 'Building|Linking' || true)
echo "steps: $ETAPAS, $JOBS jobs, limit ${LIMITE} °C"
START=$(date +%s)
setsid nice -n 19 ninja -C "$BUILD" -j "$JOBS" ${NINJA_EXTRA:-} "$TARGET" > "$BUILD/build.log" 2>&1 &
PID=$!
PGID=$(ps -o pgid= "$PID" | tr -d ' ')
PAUSADO=0
while kill -0 "$PID" 2>/dev/null; do
  T=$(temp); T=${T:-0}
  if [ "$PAUSADO" = 0 ] && [ "$T" -ge "$LIMITE" ]; then
    kill -STOP -- "-$PGID" 2>/dev/null || true; PAUSADO=1; echo "$(date +%T) ${T} °C: paused"
  elif [ "$PAUSADO" = 1 ] && [ "$T" -le "$RETOMA" ]; then
    kill -CONT -- "-$PGID" 2>/dev/null || true; PAUSADO=0; echo "$(date +%T) ${T} °C: resumed"
  fi
  sleep 2
done
if ! wait "$PID"; then
  grep -E 'error|FAILED' "$BUILD/build.log" | head -40
  echo "build failed: $BUILD/build.log" >&2
  exit 1
fi
echo "compiled in $(( $(date +%s) - START )) s: $BUILD/$TARGET"

# --- 3. process manifest ------------------------------------------------------
OUT="$BUILD/title"
mkdir -p "$OUT"
# ExeFS sections (ncch_extract.py: <extract>/exefs) for the SelfNCCH archive.
EXEFS_ARGS=()
[ -d "$(dirname "$ROMFS")/exefs" ] && EXEFS_ARGS=(--exefs-dir "$(dirname "$ROMFS")/exefs")
KIT_TOOLS="$REPO/tools/sm3dl/native_a32_runtime/rust_aot/target/release/starboard-kit-tools"
if [ -x "$KIT_TOOLS" ] && [ "${KIT_RUST_TOOLS:-1}" != "0" ]; then
  "$KIT_TOOLS" process-manifest \
    --exheader "$EXHEADER" --code-bin "$CODE_BIN" --romfs-image "$ROMFS" \
    ${EXEFS_ARGS[@]+"${EXEFS_ARGS[@]}"} --output "$OUT/process.json"
else
  python3 -I "$REPO/tools/sm3dl/native_a32_runtime/build_process_manifest.py" \
    --exheader "$EXHEADER" --code-bin "$CODE_BIN" --romfs-image "$ROMFS" \
    ${EXEFS_ARGS[@]+"${EXEFS_ARGS[@]}"} --output "$OUT/process.json"
fi

# --- 4. run -------------------------------------------------------------------
if [ "$TARGET" != ctr_title_boot_probe ]; then
  echo "manifest: $OUT/process.json"
  exit 0
fi
CMD=("$BUILD/ctr_title_boot_probe" --manifest "$OUT/process.json"
     --output "$OUT/report.json" --save-data "$OUT/savedata"
     --vblanks "$VBLANKS" --title-profile "$PROFILE")
[ "$GPU_WORK" = 1 ] && CMD+=(--complete-gpu-work)
if [ "$RUN" = 1 ]; then
  echo "running: ${CMD[*]}"
  set +e
  "${CMD[@]}" > /dev/null 2> >(tee "$OUT/stderr.log" >&2)
  STATUS=$?
  set -e
  echo "exit $STATUS (0 = stopped at an SVC wait, 2 = fault/limit); report: $OUT/report.json"
  exit "$STATUS"
fi
echo "to run: ${CMD[*]}"
