#!/usr/bin/env bash
# kit/send.sh [OPTIONS] [OUT_DIR] [SWITCH_IP]
# Send the built sm3dl.nro to a Switch over Wi-Fi via the Homebrew Menu's NetLoader (press Y).
# Uses devkitPro's nxlink inside the kit container (nothing extra to install on the host).
#
# Options:
#   --path <relpath>   SD path under sdmc:/switch/ (default: sm3dl/sm3dl.nro)
#   --retries <N>      nxlink discovery/connect retries (default: 10)
#   -h, --help         show this message
#
# Note: nx-hbmenu joins --path to sdmc:/switch/ without creating folders, overwrites the target
# file in place, and deletes it if the transfer fails mid-way (saves, settings, and compiled
# shaders stay intact). Untested on console hardware yet.
set -euo pipefail

usage() {
  cat <<'EOF'
usage: kit/send.sh [--path sm3dl/sm3dl.nro] [--retries N] [OUT_DIR] [SWITCH_IP]

Send OUT_DIR/sd/switch/sm3dl/sm3dl.nro (or a direct .nro path) over Wi-Fi to the
Switch Homebrew Menu's network loader (open Homebrew Menu, then press Y).

  OUT_DIR      build output folder from kit/build.sh (default: ./out) or a .nro file
  SWITCH_IP    Switch IPv4 address shown by NetLoader; omit on Linux for UDP discovery
  --path       destination path under sdmc:/switch/ (default: sm3dl/sm3dl.nro)
  --retries    number of nxlink ping retries (default: 10)

Tip: to keep your previous sm3dl.nro safe during an update, send to a second name first:
  kit/send.sh --path sm3dl/sm3dl-new.nro out 192.168.1.50
EOF
}

STARBOARD_TITLE_NAME=${STARBOARD_TITLE_NAME:-Super Mario 3D Land}
STARBOARD_TITLE_SLUG=${STARBOARD_TITLE_SLUG:-sm3dl}
STARBOARD_SD_DIR=${STARBOARD_SD_DIR:-switch/$STARBOARD_TITLE_SLUG}
STARBOARD_NRO_NAME=${STARBOARD_NRO_NAME:-$STARBOARD_TITLE_SLUG.nro}
STARBOARD_SD_SUBDIR=${STARBOARD_SD_DIR#switch/}

REMOTE_PATH=${SEND_PATH:-$STARBOARD_SD_SUBDIR/$STARBOARD_NRO_NAME}
RETRIES=${NXLINK_RETRIES:-10}
POSITIONAL=()

while [ $# -gt 0 ]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --path)
      [ $# -ge 2 ] || { echo "--path requires an argument" >&2; exit 64; }
      REMOTE_PATH=$2
      shift 2
      ;;
    --path=*)
      REMOTE_PATH=${1#--path=}
      shift
      ;;
    --retries)
      [ $# -ge 2 ] || { echo "--retries requires an argument" >&2; exit 64; }
      RETRIES=$2
      shift 2
      ;;
    --retries=*)
      RETRIES=${1#--retries=}
      shift
      ;;
    --)
      shift
      while [ $# -gt 0 ]; do
        POSITIONAL+=("$1")
        shift
      done
      ;;
    -*)
      echo "unknown option: $1" >&2
      usage >&2
      exit 64
      ;;
    *)
      POSITIONAL+=("$1")
      shift
      ;;
  esac
done

if [ ${#POSITIONAL[@]} -gt 2 ]; then
  echo "too many arguments" >&2
  usage >&2
  exit 64
fi

REMOTE_PATH=${REMOTE_PATH#/}
if [ -z "$REMOTE_PATH" ]; then
  echo "--path must not be empty" >&2
  exit 64
fi
case "/$REMOTE_PATH/" in
  */../*)
    echo "--path must stay under sdmc:/switch/ (cannot contain '..'): $REMOTE_PATH" >&2
    exit 64
    ;;
esac
case "$RETRIES" in
  ''|*[!0-9]*)
    echo "--retries must be a non-negative integer: $RETRIES" >&2
    exit 64
    ;;
esac

OUT_ARG=""
SWITCH_IP=""
if [ ${#POSITIONAL[@]} -eq 0 ]; then
  OUT_ARG="$PWD/out"
elif [ ${#POSITIONAL[@]} -eq 1 ]; then
  arg1=${POSITIONAL[0]}
  # Convenience: allow `kit/send.sh 192.168.1.50` or `kit/send.sh auto` with the default ./out folder.
  if [ ! -e "$arg1" ] && { [ "$arg1" = "auto" ] || [[ "$arg1" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; }; then
    OUT_ARG="$PWD/out"
    SWITCH_IP="$arg1"
  else
    OUT_ARG="$arg1"
  fi
else
  OUT_ARG=${POSITIONAL[0]}
  SWITCH_IP=${POSITIONAL[1]}
fi

if [ "$SWITCH_IP" = "auto" ]; then
  SWITCH_IP=""
fi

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

if [ -f "$OUT_ARG" ]; then
  NRO_PATH=$(abs_existing "$OUT_ARG")
elif [ -d "$OUT_ARG" ]; then
  OUT_ABS=$(abs_existing "$OUT_ARG")
  NRO_PATH="$OUT_ABS/sd/$STARBOARD_SD_DIR/$STARBOARD_NRO_NAME"
else
  echo "no such build output folder or .nro file: $OUT_ARG" >&2
  echo "run kit/build.sh first, or pass the output folder containing sd/$STARBOARD_SD_DIR/$STARBOARD_NRO_NAME" >&2
  exit 2
fi

if [ ! -f "$NRO_PATH" ]; then
  echo "built program not found: $NRO_PATH" >&2
  echo "run kit/build.sh first so sd/$STARBOARD_SD_DIR/$STARBOARD_NRO_NAME exists" >&2
  exit 2
fi

KIT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
if [ -f "$KIT/ui.sh" ]; then
  # shellcheck source=kit/ui.sh
  . "$KIT/ui.sh"
fi

NRO_DIR=$(dirname "$NRO_PATH")
NRO_NAME=$(basename "$NRO_PATH")
NXLINK_ARGS=(-p "$REMOTE_PATH" -r "$RETRIES")
if [ -n "$SWITCH_IP" ]; then
  NXLINK_ARGS=(-a "$SWITCH_IP" "${NXLINK_ARGS[@]}")
fi

# Prefer native host nxlink if devkitPro is installed locally (zero container startup,
# and UDP auto-discovery works natively on macOS/Linux without VM NAT issues).
NATIVE_NXLINK=""
if [ "${USE_CONTAINER:-0}" != "1" ]; then
  for cand in \
    "${DEVKITPRO:+${DEVKITPRO}/tools/bin/nxlink}" \
    /opt/devkitpro/tools/bin/nxlink \
    "$(command -v nxlink 2>/dev/null || true)"; do
    if [ -n "$cand" ] && [ -x "$cand" ]; then
      NATIVE_NXLINK="$cand"
      break
    fi
  done
fi

if [ -n "$NATIVE_NXLINK" ]; then
  if type sb_banner >/dev/null 2>&1; then
    sb_banner "$STARBOARD_TITLE_NAME" "Wi-Fi Switch Transfer (native nxlink)"
    sb_kv_accent "Source" "$NRO_PATH"
    sb_kv_accent "Target" "sdmc:/switch/$REMOTE_PATH"
    sb_kv "Tool" "$NATIVE_NXLINK"
    sb_info "Make sure Homebrew Menu NetLoader (press Y) is open on your Switch."
    sb_info "Note: sdmc:/$STARBOARD_SD_DIR/ must already exist on the SD card from an initial copy."
    sb_warn "nx-hbmenu overwrites the target file in place and deletes it if Wi-Fi drops (saves, settings, and compiled shaders stay safe; re-send or copy via SD card if interrupted)."
  else
    echo "Sending $NRO_PATH -> sdmc:/switch/$REMOTE_PATH (via native $NATIVE_NXLINK)"
    echo "  Make sure Homebrew Menu NetLoader (press Y) is open on your Switch."
    echo "  Note: sdmc:/$STARBOARD_SD_DIR/ must already exist on the SD card from an initial copy."
    echo "  Warning: nx-hbmenu overwrites the target file in place and deletes it if Wi-Fi drops"
    echo "           (saves, settings, and compiled shaders stay safe; re-send or copy via SD card if interrupted)."
  fi
  exec "$NATIVE_NXLINK" "${NXLINK_ARGS[@]}" "$NRO_PATH"
fi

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
    echo "CONTAINER_ENGINE=$CONTAINER_ENGINE is not installed" >&2
    exit 2
  fi
  if ! pick_engine "$CONTAINER_ENGINE"; then
    echo "$CONTAINER_ENGINE is installed, but its daemon/machine is not running; start it first (see kit/README.md)" >&2
    exit 2
  fi
else
  if ! pick_engine podman && ! pick_engine docker; then
    if command -v podman > /dev/null 2>&1; then
      echo "podman is installed, but its daemon/machine is not running; start it first (see kit/README.md)" >&2
      exit 2
    elif command -v docker > /dev/null 2>&1; then
      echo "docker is installed, but its daemon/machine is not running; start it first (see kit/README.md)" >&2
      exit 2
    else
      echo "the kit needs podman or docker (see kit/README.md)" >&2
      exit 2
    fi
  fi
fi

if command -v sha256sum > /dev/null; then
  KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | sha256sum | cut -c1-12)
else
  KIT_HASH=$(cat "$KIT/Containerfile" "$KIT/fetch-deps.sh" | shasum -a 256 | cut -c1-12)
fi

HOST_ARCH=$(uname -m 2>/dev/null || echo x86_64)
PLAT_ARGS=()
if [ -n "${IMAGE:-}" ]; then
  case "$HOST_ARCH" in
    x86_64|amd64) ;;
    *)
      case "$IMAGE" in
        *-arm64) ;;
        *) PLAT_ARGS=(--platform linux/amd64) ;;
      esac
      ;;
  esac
elif { [ "$HOST_ARCH" = "arm64" ] || [ "$HOST_ARCH" = "aarch64" ]; } && \
     [ "${KIT_NATIVE_ARM64:-1}" = "1" ] && \
     "$C" image inspect "sm3dl-kit:2-$KIT_HASH-arm64" > /dev/null 2>&1; then
  IMAGE="sm3dl-kit:2-$KIT_HASH-arm64"
else
  IMAGE="sm3dl-kit:2-$KIT_HASH"
  case "$HOST_ARCH" in
    x86_64|amd64) ;;
    *) PLAT_ARGS=(--platform linux/amd64) ;;
  esac
fi

if ! "$C" image inspect "$IMAGE" > /dev/null 2>&1; then
  echo "the kit container image ($IMAGE) is not built yet; run kit/build.sh first" >&2
  exit 2
fi

if [ -z "$SWITCH_IP" ] && [ "$(uname -s 2>/dev/null || echo Linux)" != "Linux" ]; then
  if type sb_note >/dev/null 2>&1; then
    sb_note "UDP auto-discovery often cannot cross Docker/Podman's VM on macOS/Windows; pass your Switch's IP from NetLoader if discovery times out (e.g. kit/send.sh out 192.168.1.50)."
  else
    echo "Note: UDP auto-discovery often cannot cross Docker/Podman's VM on macOS/Windows;" >&2
    echo "      pass your Switch's IP from NetLoader if discovery times out (e.g. kit/send.sh out 192.168.1.50)." >&2
  fi
fi

if type sb_banner >/dev/null 2>&1; then
  sb_banner "$STARBOARD_TITLE_NAME" "Wi-Fi Switch Transfer (nxlink)"
  sb_kv_accent "Source" "$NRO_PATH"
  sb_kv_accent "Target" "sdmc:/switch/$REMOTE_PATH"
  sb_info "Make sure Homebrew Menu NetLoader (press Y) is open on your Switch."
  sb_info "Note: sdmc:/$STARBOARD_SD_DIR/ must already exist on the SD card from an initial copy."
  sb_warn "nx-hbmenu overwrites the target file in place and deletes it if Wi-Fi drops (saves, settings, and compiled shaders stay safe; re-send or copy via SD card if interrupted)."
else
  echo "Sending $NRO_PATH -> sdmc:/switch/$REMOTE_PATH"
  echo "  Make sure Homebrew Menu NetLoader (press Y) is open on your Switch."
  echo "  Note: sdmc:/$STARBOARD_SD_DIR/ must already exist on the SD card from an initial copy."
  echo "  Warning: nx-hbmenu overwrites the target file in place and deletes it if Wi-Fi drops"
  echo "           (saves, settings, and compiled shaders stay safe; re-send or copy via SD card if interrupted)."
fi

exec "$C" run --rm ${PLAT_ARGS[@]+"${PLAT_ARGS[@]}"} $USERNS --security-opt label=disable \
  --network host \
  -v "$NRO_DIR:/send:ro" \
  "$IMAGE" \
  /opt/devkitpro/tools/bin/nxlink "${NXLINK_ARGS[@]}" "/send/$NRO_NAME"
