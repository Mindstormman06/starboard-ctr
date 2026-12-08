#!/usr/bin/env bash
# port/fast-switch-dev.sh: ultra-fast incremental Switch developer build loop
# (designed for Apple Silicon Mac mini M4 Pro and Linux dev workstations).
#
# Why this exists:
#   - Keeps a persistent Switch CMake+Ninja build tree (OUT_DIR/build) AND cached
#     direct ELF64 .o AOT shards (OUT_DIR/aot) compiled by host-native Rust.
#   - Editing 1 C++ runtime/renderer file recompiles ONLY that 1 .cpp + direct-links
#     the cached .o shards (no 6-min prebuilt rebuild, no 108 MB ar archive!) -> ~3-5 s!
#   - Editing Rust AOT codegen rebuilds sm3dl-aot-gen incrementally (~1.5 s), re-emits
#     all 17,876 functions natively on all host cores (~0.4 s on M4 Pro!), and links
#     directly in ~3 s!
#
# Usage:
#   port/fast-switch-dev.sh <DUMP_DIR> [OUT_DIR]
#
# Options (env vars):
#   FORCE_AOT=1          Force re-running sm3dl-aot-gen (automatic when Rust sources change)
#   REBUILD_RUST=0       Skip incremental `cargo build --release` check
#   SEND_TO=auto|IP      Push built sm3dl.nro straight to the Switch via kit/send.sh
#   SWITCH_HEAP_MB=0     Heap size in MiB (0 = all console RAM; 2048 for emulator)
#   JOBS=N               Ninja parallelism (default: auto)
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
REPO=$(dirname "$HERE")

DUMP_DIR=${1:?usage: port/fast-switch-dev.sh <EXTRACTED_DUMP_DIR> [OUT_DIR]}
OUT_DIR=${2:-"$REPO/../sm3dl-switch-dev"}
mkdir -p "$OUT_DIR"
DUMP_DIR=$(cd "$DUMP_DIR" && pwd -P)
OUT_DIR=$(cd "$OUT_DIR" && pwd -P)

for req in code.bin exheader.bin romfs.bin; do
  [ -f "$DUMP_DIR/$req" ] || { echo "error: missing $DUMP_DIR/$req" >&2; exit 2; }
done

T0=$(date +%s)
elapsed() { echo "$(( $(date +%s) - T0 ))s"; }

# 1. Host-native Rust AOT compiler (Apple Silicon arm64 / Linux native cores — zero Rosetta!)
RUST_WS="$REPO/tools/sm3dl/native_a32_runtime/rust_aot"
AOT_BIN="$RUST_WS/target/release/sm3dl-aot-gen"
if [ "${REBUILD_RUST:-1}" != "0" ] && command -v cargo >/dev/null 2>&1; then
  cargo build --release --quiet --manifest-path "$RUST_WS/Cargo.toml" --bin sm3dl-aot-gen --bin starboard-kit-tools
fi
[ -x "$AOT_BIN" ] || {
  echo "error: missing $AOT_BIN (install cargo/rustc or run kit/build-rust-aot.sh)" >&2
  exit 1
}

# 2. Re-emit direct ELF64 .o shards natively on host if code.bin or sm3dl-aot-gen changed.
AOT_DIR="$OUT_DIR/aot"
mkdir -p "$AOT_DIR"
hash_file() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  else
    shasum -a 256 "$1" | awk '{print $1}'
  fi
}
AOT_STAMP="$(hash_file "$AOT_BIN"):$(hash_file "$DUMP_DIR/code.bin"):${WHOLE_AOT_SHARDS:-16}"
if [ "${FORCE_AOT:-0}" = "1" ] || [ ! -f "$AOT_DIR/sm3dl_whole_aot_shard_00.o" ] || \
   [ "$(cat "$AOT_DIR/.dev-stamp" 2>/dev/null || true)" != "$AOT_STAMP" ]; then
  HOST_CPUS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 8)
  echo "[+$(elapsed)] Emitting ELF64 .o shards natively ($HOST_CPUS host threads)..."
  "$AOT_BIN" --code "$DUMP_DIR/code.bin" --exheader "$DUMP_DIR/exheader.bin" \
    --profile title --write-program-dir "$OUT_DIR" \
    --shards "${WHOLE_AOT_SHARDS:-16}" --jobs "$HOST_CPUS" \
    --out-dir "$AOT_DIR"
  printf '%s\n' "$AOT_STAMP" > "$AOT_DIR/.dev-stamp"
else
  echo "[+$(elapsed)] Rust ELF64 .o shards up to date (set FORCE_AOT=1 to regenerate)."
fi

# 3. Pick container engine (or use native DEVKITPRO if installed directly on macOS/Linux!).
BUILD_DIR="$OUT_DIR/build"
mkdir -p "$BUILD_DIR" "$OUT_DIR/sd/switch/sm3dl"

COMMIT=$(git -C "$REPO" rev-parse --short=7 HEAD 2>/dev/null || echo dev)
VERSION="0.1.0-${COMMIT}"
HEAP_MB="${SWITCH_HEAP_MB:-0}"

if [ "${USE_NATIVE_DEVKITPRO:-1}" != "0" ] && [ -n "${DEVKITPRO:-}" ] && \
   [ -x "$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++" ] && [ -f "$DEVKITPRO/cmake/Switch.cmake" ]; then
  JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 8)}
  echo "[+$(elapsed)] Using native DEVKITPRO=$DEVKITPRO ($JOBS jobs)..."
  if [ ! -f "$BUILD_DIR/build.ninja" ]; then
    [ -s "$OUT_DIR/uam/lib/libuam.a" ] || {
      bash "$REPO/tools/sm3dl/uam/fetch-uam.sh" "$OUT_DIR/uam-src"
      bash "$REPO/tools/sm3dl/uam/build-uam-inside.sh" "$OUT_DIR/uam-src" "$OUT_DIR/uam-build" "$OUT_DIR/uam"
    }
    cmake -S "$REPO" -B "$BUILD_DIR" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
      -DCMAKE_BUILD_TYPE=Release \
      -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF -DSM3DL_DIRECT_AOT_PLUGIN=OFF \
      -DSM3DL_REQUIRE_WHOLE_AOT=ON -DSM3DL_REBUILD_WHOLE_AOT=ON -DSM3DL_REGENERATE_WHOLE_AOT=OFF \
      -DSM3DL_WHOLE_AOT_LEAN_STATS=ON -DSM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=OFF \
      -DSM3DL_WHOLE_AOT_PROFILE_MODE=none -DSM3DL_WHOLE_AOT_THINLTO=OFF \
      -DSM3DL_WHOLE_AOT_GENERATED_DIR="$AOT_DIR" \
      -DSM3DL_WHOLE_AOT_PROGRAM="$OUT_DIR/aot_program.json" \
      -DSM3DL_WHOLE_AOT_SELECTION="$OUT_DIR/functions.json" \
      -DSM3DL_WHOLE_AOT_CODE_BIN="$DUMP_DIR/code.bin" \
      -DSM3DL_WHOLE_AOT_EXHEADER="$DUMP_DIR/exheader.bin" \
      -DSM3DL_UAM_DIR="$OUT_DIR/uam" \
      -DSM3DL_SWITCH_HEAP_MB="$HEAP_MB" \
      -DSM3DL_SWITCH_NRO_VERSION="$VERSION"
  fi
  ninja -C "$BUILD_DIR" -j"$JOBS" sm3dl_native_game_nro
else
  # Containerized devkitA64 (works out of the box on macOS Apple Silicon & Linux)
  C=""
  USERNS=""
  for cand in "${CONTAINER_ENGINE:-}" podman docker; do
    [ -n "$cand" ] || continue
    if command -v "$cand" >/dev/null 2>&1 && "$cand" info >/dev/null 2>&1; then
      C=$cand
      if [ "$cand" = "podman" ]; then USERNS="--userns=keep-id"; else USERNS="--user $(id -u):$(id -g)"; fi
      break
    fi
  done
  [ -n "$C" ] || { echo "error: need native DEVKITPRO or running podman/docker" >&2; exit 1; }

  KIT="$REPO/kit"
  if command -v sha256sum >/dev/null 2>&1; then
    KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | sha256sum | cut -c1-12)
  else
    KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | shasum -a 256 | cut -c1-12)
  fi
  IMAGE=${IMAGE:-sm3dl-kit:2-$KIT_HASH}
  if ! "$C" image inspect "$IMAGE" >/dev/null 2>&1; then
    if "$C" image inspect sm3dl-kit:2 >/dev/null 2>&1; then
      IMAGE=sm3dl-kit:2
    else
      echo "error: build the kit container once via kit/build.sh first" >&2
      exit 1
    fi
  fi
  PLAT_ARGS=()
  case "$(uname -m 2>/dev/null || echo x86_64)" in
    x86_64|amd64) ;;
    *) PLAT_ARGS=(--platform linux/amd64) ;;
  esac
  JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 8)}
  echo "[+$(elapsed)] Building incrementally in $IMAGE ($JOBS jobs)..."
  "$C" run --rm ${PLAT_ARGS[@]+"${PLAT_ARGS[@]}"} $USERNS --security-opt label=disable \
    -v "$REPO:/repo:ro" -v "$DUMP_DIR:/dump:ro" -v "$OUT_DIR:/out" \
    -e HOME=/out/.home -e JOBS="$JOBS" -e HEAP_MB="$HEAP_MB" -e VERSION="$VERSION" \
    "$IMAGE" bash -lc '
set -euo pipefail
mkdir -p /out/.home /out/build/sem_registro_a32
DEPS=${SM3DL_DEPS_DIR:-/opt/sm3dl-deps}
if [ ! -s /out/uam/lib/libuam.a ]; then
  UAM_SOURCE_DIR="$DEPS/uam" bash /repo/tools/sm3dl/uam/fetch-uam.sh /out/uam-src
  bash /repo/tools/sm3dl/uam/build-uam-inside.sh /out/uam-src /out/uam-build /out/uam
fi
if [ ! -f /out/build/build.ninja ]; then
  EXTRA=()
  if [ -d "$DEPS/imgui" ]; then
    PATCH=/repo/runtime/three_ds_recomp/cmake/dependencies/patches/imgui-fixes-and-config.patch
    if [ ! -d /out/deps/imgui ]; then
      mkdir -p /out/deps
      cp -a "$DEPS/imgui" /out/deps/imgui
      git -C /out/deps/imgui init -q && git -C /out/deps/imgui apply "$PATCH" && rm -rf /out/deps/imgui/.git
    fi
    EXTRA+=(
      -DFETCHCONTENT_FULLY_DISCONNECTED=ON
      -DFETCHCONTENT_SOURCE_DIR_IMGUI=/out/deps/imgui
      -DFETCHCONTENT_SOURCE_DIR_THREADPOOL="$DEPS/threadpool"
      -DFETCHCONTENT_SOURCE_DIR_PRISM="$DEPS/prism"
      -DFETCHCONTENT_SOURCE_DIR_MONOCYPHER="$DEPS/monocypher"
      -DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON="$DEPS/nlohmann_json"
      -DFETCHCONTENT_SOURCE_DIR_TINYXML2="$DEPS/tinyxml2"
      -DFETCHCONTENT_SOURCE_DIR_LIBZIP="$DEPS/libzip"
      -DFETCHCONTENT_SOURCE_DIR_SPDLOG="$DEPS/spdlog"
      -DFETCHCONTENT_SOURCE_DIR_ZSTD="$DEPS/zstd"
      -DSM3DL_STB_IMAGE_HEADER="$DEPS/stb/stb_image.h"
    )
  fi
  cmake -S /repo -B /out/build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF -DSM3DL_DIRECT_AOT_PLUGIN=OFF \
    -DSM3DL_REQUIRE_WHOLE_AOT=ON -DSM3DL_REBUILD_WHOLE_AOT=ON -DSM3DL_REGENERATE_WHOLE_AOT=OFF \
    -DSM3DL_WHOLE_AOT_LEAN_STATS=ON -DSM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=OFF \
    -DSM3DL_WHOLE_AOT_PROFILE_MODE=none -DSM3DL_WHOLE_AOT_THINLTO=OFF \
    -DSM3DL_WHOLE_AOT_GENERATED_DIR=/out/aot \
    -DSM3DL_WHOLE_AOT_PROGRAM=/out/aot_program.json \
    -DSM3DL_WHOLE_AOT_SELECTION=/out/functions.json \
    -DSM3DL_WHOLE_AOT_CODE_BIN=/dump/code.bin \
    -DSM3DL_WHOLE_AOT_EXHEADER=/dump/exheader.bin \
    -DSM3DL_A32_AOT_GENERATED_DIR=/out/build/sem_registro_a32 \
    -DSM3DL_UAM_DIR=/out/uam \
    -DSM3DL_SWITCH_HEAP_MB="$HEAP_MB" \
    -DSM3DL_SWITCH_NRO_VERSION="$VERSION" \
    "${EXTRA[@]}"
fi
ninja -C /out/build -j"$JOBS" sm3dl_native_game_nro
'
fi

install -m 0644 "$BUILD_DIR/sm3dl_native_game.nro" "$OUT_DIR/sd/switch/sm3dl/sm3dl.nro"
printf '%s\n' "$VERSION" > "$OUT_DIR/sd/switch/sm3dl/version.txt"
echo "[+$(elapsed)] Ready: $OUT_DIR/sd/switch/sm3dl/sm3dl.nro ($(du -h "$OUT_DIR/sd/switch/sm3dl/sm3dl.nro" | cut -f1))"

if [ -n "${SEND_TO:-}" ]; then
  if [ "$SEND_TO" = "auto" ] || [ "$SEND_TO" = "1" ]; then
    exec bash "$REPO/kit/send.sh" "$OUT_DIR"
  else
    exec bash "$REPO/kit/send.sh" "$OUT_DIR" "$SEND_TO"
  fi
fi
