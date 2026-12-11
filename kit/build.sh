#!/usr/bin/env bash
# kit/build.sh DUMP [OUT_DIR]: builds the Switch port from your own decrypted dump.
#   DUMP     a decrypted .3ds, .cci, .cia or .cxi of the game (see kit/README.md), or a folder
#            with code.bin, exheader.bin, romfs.bin and exefs/
#   OUT_DIR  where the SD card folder goes (default: ./out); copy the folder OUT_DIR/sd/switch/<game>
#            to the switch folder of your SD card
# Needs podman or docker. Everything happens on your computer; nothing is uploaded.
set -euo pipefail
KIT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
REPO=$(dirname "$KIT")
# starboard-recomp (the Rust translator sm3dl-aot-gen and starboard-kit-tools):
# STARBOARD_RECOMP_DIR, or the checkout beside this one (deps/starboard-recomp
# next to deps/starboard-ctr in a game repo).
RECOMP_WS=${STARBOARD_RECOMP_DIR:-}
if [ -z "$RECOMP_WS" ] && [ -f "$REPO/../starboard-recomp/Cargo.toml" ]; then
  RECOMP_WS=$(cd "$REPO/../starboard-recomp" && pwd -P)
fi
STARBOARD_TITLE_NAME=${STARBOARD_TITLE_NAME:-Super Mario 3D Land}
STARBOARD_TITLE_SLUG=${STARBOARD_TITLE_SLUG:-sm3dl}
STARBOARD_SD_DIR=${STARBOARD_SD_DIR:-switch/$STARBOARD_TITLE_SLUG}
STARBOARD_NRO_NAME=${STARBOARD_NRO_NAME:-$STARBOARD_TITLE_SLUG.nro}
STARBOARD_PLUGIN_NAME=${STARBOARD_PLUGIN_NAME:-${STARBOARD_TITLE_SLUG}_title_aot.so}
STARBOARD_MANIFEST_NAME=${STARBOARD_MANIFEST_NAME:-${STARBOARD_TITLE_SLUG}_native_process_manifest.json}
if [ -f "$KIT/ui.sh" ]; then
  # shellcheck source=kit/ui.sh
  . "$KIT/ui.sh"
fi
# Portable absolute path helper (works on Linux, macOS BSD, and WSL2 without GNU realpath -m).
abs_existing() {
  local target=$1
  while [ -L "$target" ]; do
    local dir link
    dir=$(cd -P "$(dirname "$target")" && pwd -P)
    link=$(readlink "$target")
    case "$link" in
      /*) target=$link ;;
      *)  target=$dir/$link ;;
    esac
  done
  if [ -d "$target" ]; then
    (cd -P "$target" && pwd -P)
  else
    printf '%s/%s\n' "$(cd -P "$(dirname "$target")" && pwd -P)" "$(basename "$target")"
  fi
}

if [ $# -ge 1 ]; then
  DUMP_ARG=$1
elif [ -t 0 ]; then
  if type sb_banner >/dev/null 2>&1; then
    sb_banner "$STARBOARD_TITLE_NAME" "Switch Build Kit (runs locally; nothing is uploaded)"
  fi
  printf '\n  Drop your decrypted dump (.3ds, .cci, .cia, .cxi, or folder) here and press Enter: '
  IFS= read -r DUMP_ARG || exit 2
  # Trim surrounding whitespace and quotes/escapes added by terminal drag-and-drop.
  DUMP_ARG=$(printf '%s' "$DUMP_ARG" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//')
  case "$DUMP_ARG" in
    \"*\") DUMP_ARG=${DUMP_ARG#\"}; DUMP_ARG=${DUMP_ARG%\"} ;;
    \'*\') DUMP_ARG=${DUMP_ARG#\'}; DUMP_ARG=${DUMP_ARG%\'} ;;
  esac
  case "$DUMP_ARG" in
    "~/"*) DUMP_ARG="$HOME/${DUMP_ARG#"~/"}" ;;
  esac
  if [ ! -e "$DUMP_ARG" ]; then
    _unesc=$(printf '%s' "$DUMP_ARG" | sed 's/\\\(.\)/\1/g')
    [ -e "$_unesc" ] && DUMP_ARG=$_unesc
  fi
  [ -n "$DUMP_ARG" ] || { echo "usage: kit/build.sh DUMP [OUT_DIR]" >&2; exit 2; }
else
  echo "usage: kit/build.sh DUMP [OUT_DIR]" >&2
  exit 2
fi
[ -e "$DUMP_ARG" ] || { sb_err "no such file or folder: $DUMP_ARG"; exit 2; }
DUMP=$(abs_existing "$DUMP_ARG")
if [ $# -ge 1 ] && type sb_banner >/dev/null 2>&1; then
  sb_banner "$STARBOARD_TITLE_NAME" "Switch Build Kit (runs locally; nothing is uploaded)"
fi

# Quick host-side pre-flight check before downloading/building the 1 GB container image.
if [ -f "$DUMP" ]; then
  case "$DUMP" in
    *.[zZ][iI][pP]|*.7[zZ]|*.[rR][aA][rR]|*.[gG][zZ]|*.[tT][aA][rR]|*.[xX][zZ])
      sb_err "$(basename "$DUMP") is a compressed archive; extract it first (the kit needs a decrypted .3ds, .cci, .cia, .cxi, or folder)"
      exit 2 ;;
  esac
elif [ -d "$DUMP" ]; then
  for _req in code.bin exheader.bin romfs.bin; do
    if [ ! -f "$DUMP/$_req" ]; then
      sb_err "$DUMP has no $_req"
      exit 2
    fi
  done
  if [ ! -d "$DUMP/exefs" ]; then
    sb_err "$DUMP has no exefs/ folder"
    exit 2
  fi
fi
if [ "${SKIP_PREFLIGHT:-0}" != "1" ]; then
  _host_kit_tools=""
  if [ "${KIT_RUST_TOOLS:-1}" != "0" ]; then
    for _cand in \
      "${HOST_STARBOARD_KIT_TOOLS:-}" \
      "${RECOMP_WS:+$RECOMP_WS/target/release/starboard-kit-tools}"; do
      if [ -n "$_cand" ] && [ -x "$_cand" ] && "$_cand" --help >/dev/null 2>&1; then
        _host_kit_tools="$_cand"
        break
      fi
    done
  fi
  if [ -n "$_host_kit_tools" ]; then
    "$_host_kit_tools" extract-dump --check-only --supported "${STARBOARD_SUPPORTED_JSON:-$KIT/supported.json}" "$DUMP" || exit 2
  elif command -v python3 > /dev/null 2>&1 && \
     python3 -I -c 'import sys; sys.exit(0 if sys.version_info >= (3, 9) else 1)' > /dev/null 2>&1; then
    python3 -I "$KIT/extract_dump.py" --check-only "$DUMP" || exit 2
  fi
fi

OUT_ARG=${2:-$PWD/out}
mkdir -p "$OUT_ARG"
OUT=$(cd "$OUT_ARG" && pwd -P)

C=""
USERNS=""
pick_engine() {
  local cand=$1
  command -v "$cand" > /dev/null 2>&1 || return 1
  "$cand" info > /dev/null 2>&1 || return 1
  C=$cand
  if [ "$cand" = "podman" ]; then
    USERNS="--userns=keep-id"
  else
    USERNS="--user $(id -u):$(id -g)"
  fi
  return 0
}
if [ -n "${CONTAINER_ENGINE:-}" ]; then
  if ! command -v "$CONTAINER_ENGINE" > /dev/null 2>&1; then
    sb_err "CONTAINER_ENGINE=$CONTAINER_ENGINE is not installed"
    exit 2
  fi
  if ! pick_engine "$CONTAINER_ENGINE"; then
    sb_err "$CONTAINER_ENGINE is installed, but its daemon/machine is not running; start it first (see kit/README.md)"
    exit 2
  fi
else
  if ! pick_engine podman && ! pick_engine docker; then
    if command -v podman > /dev/null 2>&1; then
      sb_err "podman is installed, but its daemon/machine is not running; start it first (see kit/README.md)"
      exit 2
    elif command -v docker > /dev/null 2>&1; then
      sb_err "docker is installed, but its daemon/machine is not running; start it first (see kit/README.md)"
      exit 2
    else
      sb_err "the kit needs podman or docker (see kit/README.md)"
      exit 2
    fi
  fi
fi

if command -v sha256sum > /dev/null; then
  KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | sha256sum | cut -c1-12)
else
  KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | shasum -a 256 | cut -c1-12)
fi
IMAGE=${IMAGE:-sm3dl-kit:2-$KIT_HASH}
# Disk: the image (about 3 GB), the game files (about 0.6 GB) and the build (about 3 GB).
MIN_FREE_GB=${KIT_MIN_FREE_GB:-8}
free_gb=$(df -Pk "$OUT" | awk 'NR==2{for(i=1;i<=NF;i++)if($i~/%$/){print int($(i-1)/1048576);exit}}')
if [ "${free_gb:-0}" -lt "$MIN_FREE_GB" ]; then
  sb_err "only ${free_gb} GB free where the output goes ($OUT); the kit needs about ${MIN_FREE_GB} GB"; exit 2
fi
# Parallel jobs: one per thread, but at most one per 1.5 GB of available memory (the largest
# translated pieces need about that much to compile).
if [ -z "${JOBS:-}" ]; then
  threads=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
  if [ -r /proc/meminfo ]; then mem_mb=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)
  else
    # macOS: the build runs in podman's or Docker's virtual machine; count its memory and threads.
    vm=$($C info --format '{{.Host.MemTotal}} {{.Host.CPUs}}' 2>/dev/null \
      || $C info --format '{{.MemTotal}} {{.NCPU}}' 2>/dev/null || true)
    case "$vm" in
      [0-9]*' '[0-9]*) mem_mb=$(( ${vm%% *} / 1048576 )); threads=${vm##* } ;;
      *) mem_mb=$(( $(sysctl -n hw.memsize 2>/dev/null || echo 8589934592) / 1048576 )) ;;
    esac
  fi
  by_mem=$(( mem_mb / 1536 )); [ "$by_mem" -lt 1 ] && by_mem=1
  [ "${threads:-0}" -lt 1 ] && threads=1
  JOBS=$(( threads < by_mem ? threads : by_mem ))
  sb_info "Using $JOBS parallel jobs ($threads threads, $((mem_mb / 1024)) GB memory available; JOBS=N to change)."
  if [ "${mem_mb:-0}" -lt 3584 ]; then
    sb_warn "only $((mem_mb / 1024)) GB of memory available; compiling the largest game pieces can run out of memory."
    sb_warn "Raise your Docker/Podman VM memory to at least 6-8 GB if the build is killed (see kit/README.md)."
  fi
fi
PLAT_ARGS=()
IMAGE_BUILD_ARGS=()
case "$(uname -m 2>/dev/null || echo x86_64)" in
  x86_64|amd64) ;;
  *)
    if [ "${KIT_NATIVE_ARM64:-1}" = "1" ]; then
      # The default on ARM hosts (native is quicker): devkitPro's ARM64 image of the same pinned tag
      # (devkita64 20260219), so the compilers run without emulation; its own image name.
      # KIT_NATIVE_ARM64=0 runs the AMD64 image emulated. The prebuilt runtime's x86-64 tools do not run in
      # it: the host-native translator step or the Python fallbacks are used. build-info.txt names the container.
      IMAGE_BUILD_ARGS=(--build-arg "BASE_IMAGE=docker.io/devkitpro/devkita64@sha256:645416b7ca52cbeccec64423d8a536e7f856521eceb964d4e7feeff54c5001f4")
      IMAGE="$IMAGE-arm64"
    else
      PLAT_ARGS=(--platform linux/amd64)
    fi
    ;;
esac
if [ "${REBUILD_IMAGE:-0}" = "1" ] || ! "$C" image inspect "$IMAGE" > /dev/null 2>&1; then
  sb_info "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
  if [ "${KIT_QUIET_BUILD:-0}" = "1" ]; then
    $C build ${PLAT_ARGS[@]+"${PLAT_ARGS[@]}"} ${IMAGE_BUILD_ARGS[@]+"${IMAGE_BUILD_ARGS[@]}"} -q -f "$KIT/Containerfile" -t "$IMAGE" "$KIT" > /dev/null
  else
    $C build ${PLAT_ARGS[@]+"${PLAT_ARGS[@]}"} ${IMAGE_BUILD_ARGS[@]+"${IMAGE_BUILD_ARGS[@]}"} -f "$KIT/Containerfile" -t "$IMAGE" "$KIT"
  fi
fi

EXTRA_ARGS=()
if [ -d "$DUMP" ]; then
  EXTRA_ARGS+=(-v "$DUMP:/dump:ro")
  CONTAINER_DUMP="/dump"
else
  DUMP_DIR=$(dirname "$DUMP")
  EXTRA_ARGS+=(-v "$DUMP_DIR:/dump:ro")
  CONTAINER_DUMP="/dump/$(basename "$DUMP")"
fi
if [ -n "${PREBUILT_DIR:-}" ]; then
  [ -d "$PREBUILT_DIR" ] || { echo "no such prebuilt runtime folder: $PREBUILT_DIR" >&2; exit 2; }
  PREBUILT_ABS=$(abs_existing "$PREBUILT_DIR")
  EXTRA_ARGS+=(-v "$PREBUILT_ABS:/prebuilt:ro" -e PREBUILT_DIR=/prebuilt)
fi
if [ -n "${PROFILE_DIR:-}" ]; then
  [ -d "$PROFILE_DIR" ] || { echo "no such PGO profile folder: $PROFILE_DIR" >&2; exit 2; }
  PROFILE_ABS=$(abs_existing "$PROFILE_DIR")
  EXTRA_ARGS+=(-v "$PROFILE_ABS:/pgo-profile:ro" -e PROFILE_DIR=/pgo-profile)
fi
if [ -n "${PROFILE_ARCHIVE:-}" ]; then
  [ -f "$PROFILE_ARCHIVE" ] || { echo "no such PGO profile archive: $PROFILE_ARCHIVE" >&2; exit 2; }
  PROFILE_ARCH_ABS=$(abs_existing "$PROFILE_ARCHIVE")
  EXTRA_ARGS+=(-v "$PROFILE_ARCH_ABS:/pgo-profile.tar.zst:ro" -e PROFILE_ARCHIVE=/pgo-profile.tar.zst)
fi
if [ -n "${SWITCH_NRO:-}" ]; then
  [ -f "$SWITCH_NRO" ] || { echo "no such Switch runtime NRO: $SWITCH_NRO" >&2; exit 2; }
  SWITCH_NRO_ABS=$(abs_existing "$SWITCH_NRO")
  EXTRA_ARGS+=(-v "$SWITCH_NRO_ABS:/switch-runtime.nro:ro" -e SWITCH_NRO=/switch-runtime.nro)
fi
if [ -n "${SWITCH_RELEASE_MANIFEST:-}" ]; then
  [ -f "$SWITCH_RELEASE_MANIFEST" ] || { echo "no such Switch release manifest: $SWITCH_RELEASE_MANIFEST" >&2; exit 2; }
  SWITCH_MAN_ABS=$(abs_existing "$SWITCH_RELEASE_MANIFEST")
  EXTRA_ARGS+=(-v "$SWITCH_MAN_ABS:/switch-release.json:ro" -e SWITCH_RELEASE_MANIFEST=/switch-release.json)
fi
HOST_GAME_CONFIG=""
if [ -n "${STARBOARD_GAME_CONFIG:-}" ]; then
  [ -f "$STARBOARD_GAME_CONFIG" ] || { sb_err "no such game config file: $STARBOARD_GAME_CONFIG"; exit 2; }
  HOST_GAME_CONFIG=$(abs_existing "$STARBOARD_GAME_CONFIG")
  EXTRA_ARGS+=(-v "$HOST_GAME_CONFIG:/game-config.json:ro" -e STARBOARD_GAME_CONFIG=/game-config.json)
fi
HOST_SUPPORTED_JSON="$KIT/supported.json"
if [ -n "${STARBOARD_SUPPORTED_JSON:-}" ]; then
  [ -f "$STARBOARD_SUPPORTED_JSON" ] || { sb_err "no such supported.json file: $STARBOARD_SUPPORTED_JSON"; exit 2; }
  HOST_SUPPORTED_JSON=$(abs_existing "$STARBOARD_SUPPORTED_JSON")
  EXTRA_ARGS+=(-v "$HOST_SUPPORTED_JSON:/supported.json:ro" -e STARBOARD_SUPPORTED_JSON=/supported.json)
fi
if [ -n "${STARBOARD_CONFIG_DEFAULTS_DIR:-}" ]; then
  [ -d "$STARBOARD_CONFIG_DEFAULTS_DIR" ] || { sb_err "no such config-defaults folder: $STARBOARD_CONFIG_DEFAULTS_DIR"; exit 2; }
  HOST_CFG_DEFAULTS=$(abs_existing "$STARBOARD_CONFIG_DEFAULTS_DIR")
  EXTRA_ARGS+=(-v "$HOST_CFG_DEFAULTS:/config-defaults:ro" -e STARBOARD_CONFIG_DEFAULTS_DIR=/config-defaults)
fi
if [ "$STARBOARD_TITLE_NAME" != "Super Mario 3D Land" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_TITLE_NAME=$STARBOARD_TITLE_NAME")
fi
if [ "$STARBOARD_TITLE_SLUG" != "sm3dl" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_TITLE_SLUG=$STARBOARD_TITLE_SLUG")
fi
if [ "$STARBOARD_SD_DIR" != "switch/sm3dl" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_SD_DIR=$STARBOARD_SD_DIR")
fi
if [ "$STARBOARD_NRO_NAME" != "sm3dl.nro" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_NRO_NAME=$STARBOARD_NRO_NAME")
fi
if [ "$STARBOARD_PLUGIN_NAME" != "sm3dl_title_aot.so" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_PLUGIN_NAME=$STARBOARD_PLUGIN_NAME")
fi
if [ "$STARBOARD_MANIFEST_NAME" != "sm3dl_native_process_manifest.json" ]; then
  EXTRA_ARGS+=(-e "STARBOARD_MANIFEST_NAME=$STARBOARD_MANIFEST_NAME")
fi
# Host-native Rust translation (Apple Silicon or x86-64 Linux/macOS):
# when a runnable native sm3dl-aot-gen is on the host (or cargo is installed to
# build it once from starboard-recomp), the game code is translated on the host's
# own cores (no emulation on Apple Silicon) into $OUT/.work/cpp before the container runs.
# Set HOST_RUST_AOT=0 to disable.
HOST_AOT_CODE_SHA256=""
HOST_AOT_GEN_SHA256=""
_want_sample_profile=0
case "${SM3DL_AOT_SAMPLE_PROFILE:-}" in
  1|true|TRUE|yes|YES|on|ON) _want_sample_profile=1 ;;
esac
if [ "${HOST_RUST_AOT:-1}" != "0" ] && \
   { [ -z "${WHOLE_AOT_ASM_MODE:-}" ] || [ "${WHOLE_AOT_ASM_MODE}" = "all" ]; }; then
  _host_aot_bin=""
  _rust_ws="$RECOMP_WS"
  for _cand in \
    "${HOST_SM3DL_AOT_GEN:-}" \
    "$_rust_ws/target/release/sm3dl-aot-gen"; do
    if [ -n "$_cand" ] && [ -x "$_cand" ] && _cand_help=$("$_cand" --help 2>&1); then
      if [ "$_want_sample_profile" = "1" ] && ! printf '%s\n' "$_cand_help" | grep -Fq -- '--aot-sample-profile'; then
        continue
      fi
      _host_aot_bin="$_cand"
      break
    fi
  done
  if [ -z "$_host_aot_bin" ] && [ -n "$_rust_ws" ] && [ -f "$_rust_ws/Cargo.toml" ] && command -v cargo >/dev/null 2>&1; then
    sb_info "Building native Rust AOT compiler once on host (cargo build --release)..."
    if cargo build --release --quiet --manifest-path "$_rust_ws/Cargo.toml" \
         --bin sm3dl-aot-gen --bin starboard-kit-tools; then
      [ -x "$_rust_ws/target/release/sm3dl-aot-gen" ] && _host_aot_bin="$_rust_ws/target/release/sm3dl-aot-gen"
      [ -z "${_host_kit_tools:-}" ] && [ -x "$_rust_ws/target/release/starboard-kit-tools" ] && \
        _host_kit_tools="$_rust_ws/target/release/starboard-kit-tools"
    fi
  fi
  _host_code=""
  _host_exh=""
  if [ -n "$_host_aot_bin" ]; then
    if [ -d "$DUMP" ] && [ -f "$DUMP/code.bin" ] && [ -f "$DUMP/exheader.bin" ]; then
      _host_code="$DUMP/code.bin"
      _host_exh="$DUMP/exheader.bin"
    elif [ -f "$OUT/.work/game/code.bin" ] && [ -f "$OUT/.work/game/exheader.bin" ]; then
      _host_code="$OUT/.work/game/code.bin"
      _host_exh="$OUT/.work/game/exheader.bin"
    elif [ -n "${_host_kit_tools:-}" ] && [ -f "$DUMP" ]; then
      mkdir -p "$OUT/.work/game"
      sb_info "Extracting dump natively on host via starboard-kit-tools..."
      if "$_host_kit_tools" extract-dump --supported "$HOST_SUPPORTED_JSON" "$DUMP" "$OUT/.work/game"; then
        if [ -f "$OUT/.work/game/code.bin" ] && [ -f "$OUT/.work/game/exheader.bin" ]; then
          _host_code="$OUT/.work/game/code.bin"
          _host_exh="$OUT/.work/game/exheader.bin"
        fi
      fi
    fi
  fi
  if [ -n "$_host_aot_bin" ] && [ -n "$_host_code" ]; then
    _host_jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo "$JOBS")
    _host_aot_extra=()
    [ "$_want_sample_profile" = "1" ] && _host_aot_extra+=(--aot-sample-profile)
    [ -n "$HOST_GAME_CONFIG" ] && _host_aot_extra+=(--game-config "$HOST_GAME_CONFIG")
    mkdir -p "$OUT/.work/cpp"
    sb_info "Running host-native Rust AOT compiler ($_host_jobs native threads)..."
    if "$_host_aot_bin" --code "$_host_code" --exheader "$_host_exh" \
         --profile title --write-program-dir "$OUT/.work" \
         --shards "${WHOLE_AOT_SHARDS:-16}" --jobs "$_host_jobs" \
         ${_host_aot_extra[@]+"${_host_aot_extra[@]}"} \
         --out-dir "$OUT/.work/cpp" > "$OUT/.work/generate.log" 2>&1; then
      cp "$OUT/.work/generate.log" "$OUT/.work/discover.log"
      cat "$OUT/.work/generate.log"
      if command -v sha256sum >/dev/null 2>&1; then
        HOST_AOT_CODE_SHA256=$(sha256sum "$_host_code" | awk '{print $1}')
      else
        HOST_AOT_CODE_SHA256=$(shasum -a 256 "$_host_code" | awk '{print $1}')
      fi
      # which translator binary made these shards, for logs/build-info.txt
      HOST_AOT_GEN_SHA256=$( { sha256sum "$_host_aot_bin" 2>/dev/null || shasum -a 256 "$_host_aot_bin"; } | awk '{print $1}')
    else
      sb_note "host-native Rust AOT pre-pass failed; falling back to container step."
    fi
  fi
fi

COLOR_ARGS=(-e STARBOARD_BANNER_SHOWN=1)
if [ -n "${NO_COLOR:-}" ]; then
  COLOR_ARGS+=(-e "NO_COLOR=${NO_COLOR}")
elif type sb_color_enabled_stdout >/dev/null 2>&1 && sb_color_enabled_stdout; then
  COLOR_ARGS+=(-e FORCE_COLOR=1)
  if [ -n "${COLORTERM:-}" ]; then COLOR_ARGS+=(-e "COLORTERM=${COLORTERM}"); fi
  if [ -n "${TERM_PROGRAM:-}" ]; then COLOR_ARGS+=(-e "TERM_PROGRAM=${TERM_PROGRAM}"); fi
  if [ -n "${LANG:-}" ]; then COLOR_ARGS+=(-e "LANG=${LANG}"); fi
fi

RUN_CMD=(
  "$C" run --rm ${PLAT_ARGS[@]+"${PLAT_ARGS[@]}"} $USERNS --security-opt label=disable
  -v "$REPO:/repo:ro" -v "$OUT:/out"
  "${COLOR_ARGS[@]}"
  -e HOME="/out/.work/home"
  -e HOST_OUT_DISPLAY="$OUT"
  -e JOBS="$JOBS"
  -e NO_PREBUILT="${NO_PREBUILT:-}"
  -e PREBUILT_URL="${PREBUILT_URL:-}"
  -e PREBUILT_SHA256="${PREBUILT_SHA256:-}"
  -e PREBUILT_IGNORE_FINGERPRINT="${PREBUILT_IGNORE_FINGERPRINT:-}"
  -e PROFILE_URL="${PROFILE_URL:-}"
  -e PROFILE_SHA256="${PROFILE_SHA256:-}"
  -e KIT_ALLOW_NO_PROFILE="${KIT_ALLOW_NO_PROFILE:-}"
  -e WHOLE_AOT_EXTRA_FLAGS="${WHOLE_AOT_EXTRA_FLAGS:-}"
  -e WHOLE_AOT_PCH="${WHOLE_AOT_PCH:-}"
  -e WHOLE_AOT_GCSE_MEMORY_KB="${WHOLE_AOT_GCSE_MEMORY_KB:-}"
  -e WHOLE_AOT_COLD_OPT_LEVEL="${WHOLE_AOT_COLD_OPT_LEVEL:-}"
  -e WHOLE_AOT_COLD_SHARD_START="${WHOLE_AOT_COLD_SHARD_START:-}"
  -e WHOLE_AOT_ASM_MODE="${WHOLE_AOT_ASM_MODE:-}"
  -e WHOLE_AOT_RUST="${WHOLE_AOT_RUST:-}"
  -e KIT_RUST_TOOLS="${KIT_RUST_TOOLS:-}"
  -e WHOLE_AOT_SHARDS="${WHOLE_AOT_SHARDS:-}"
  -e SM3DL_HOST_AOT_CODE_SHA256="${HOST_AOT_CODE_SHA256}"
  -e SM3DL_HOST_AOT_GEN_SHA256="${HOST_AOT_GEN_SHA256}"
  -e ASM_DEBUG="${ASM_DEBUG:-}"
  -e WHOLE_AOT_HOT_SHARDS="${WHOLE_AOT_HOT_SHARDS:-}"
  -e WHOLE_AOT_MAX_HOT_FUNCTIONS="${WHOLE_AOT_MAX_HOT_FUNCTIONS:-}"
  -e SM3DL_AOT_SAMPLE_PROFILE="${SM3DL_AOT_SAMPLE_PROFILE:-}"
  -e SM3DL_AOT_NO_WCACHE="${SM3DL_AOT_NO_WCACHE:-}"
  -e SM3DL_AOT_ZA_OUTLINE="${SM3DL_AOT_ZA_OUTLINE:-}"
  -e SM3DL_AOT_NO_ZA_OUTLINE="${SM3DL_AOT_NO_ZA_OUTLINE:-}"
  -e PLUGIN_MODE="${PLUGIN_MODE:-}"
  -e SWITCH_RELEASE_MANIFEST_URL="${SWITCH_RELEASE_MANIFEST_URL:-}"
  -e SWITCH_NRO_SHA256="${SWITCH_NRO_SHA256:-}"
  ${EXTRA_ARGS[@]+"${EXTRA_ARGS[@]}"}
  "$IMAGE" bash /repo/kit/inside.sh "$CONTAINER_DUMP" /out
)
if [ -n "${SEND_TO:-}" ]; then
  "${RUN_CMD[@]}"
  if [ "${PLUGIN_MODE:-0}" = "1" ]; then
    sb_note "SEND_TO transfers $STARBOARD_NRO_NAME only. For a first-time PLUGIN_MODE=1 install, also copy $OUT/sd/$STARBOARD_SD_DIR/game/$STARBOARD_PLUGIN_NAME to sdmc:/$STARBOARD_SD_DIR/game/ on your SD card."
  fi
  if [ "$SEND_TO" = "auto" ] || [ "$SEND_TO" = "1" ]; then
    exec bash "$KIT/send.sh" "$OUT"
  else
    exec bash "$KIT/send.sh" "$OUT" "$SEND_TO"
  fi
fi
exec "${RUN_CMD[@]}"
