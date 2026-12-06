#!/usr/bin/env bash
# kit/build.sh DUMP [OUT_DIR]: builds the Switch port from your own decrypted dump.
#   DUMP     a decrypted .3ds, .cci, .cia or .cxi of the game (see kit/README.md), or a folder
#            with code.bin, exheader.bin, romfs.bin and exefs/
#   OUT_DIR  where the SD card folder goes (default: ./out); copy OUT_DIR/sd/switch to your card
# Needs podman or docker. Everything happens on your computer; nothing is uploaded.
set -euo pipefail
KIT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(dirname "$KIT")
DUMP=$(realpath "${1:?usage: kit/build.sh DUMP [OUT_DIR]}")
OUT=$(realpath -m "${2:-$PWD/out}")
[ -e "$DUMP" ] || { echo "no such file or folder: $DUMP" >&2; exit 2; }
if command -v podman > /dev/null; then C=podman; USERNS="--userns=keep-id"
elif command -v docker > /dev/null; then C=docker; USERNS="--user $(id -u):$(id -g)"
else echo "the kit needs podman or docker (see kit/README.md)" >&2; exit 2; fi
IMAGE=${IMAGE:-sm3dl-kit:2}
mkdir -p "$OUT"
echo "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
$C build -q -t "$IMAGE" "$KIT" > /dev/null
DUMP_DIR=$(dirname "$DUMP")
EXTRA_ARGS=()
if [ -n "${PREBUILT_DIR:-}" ]; then
  PREBUILT_ABS=$(realpath "$PREBUILT_DIR")
  [ -d "$PREBUILT_ABS" ] || { echo "no such prebuilt runtime folder: $PREBUILT_DIR" >&2; exit 2; }
  EXTRA_ARGS+=(-v "$PREBUILT_ABS:/prebuilt:ro" -e PREBUILT_DIR=/prebuilt)
fi
if [ -n "${PROFILE_DIR:-}" ]; then
  PROFILE_ABS=$(realpath "$PROFILE_DIR")
  [ -d "$PROFILE_ABS" ] || { echo "no such PGO profile folder: $PROFILE_DIR" >&2; exit 2; }
  EXTRA_ARGS+=(-v "$PROFILE_ABS:/pgo-profile:ro" -e PROFILE_DIR=/pgo-profile)
fi
if [ -n "${PROFILE_ARCHIVE:-}" ]; then
  PROFILE_ARCH_ABS=$(realpath "$PROFILE_ARCHIVE")
  [ -f "$PROFILE_ARCH_ABS" ] || { echo "no such PGO profile archive: $PROFILE_ARCHIVE" >&2; exit 2; }
  EXTRA_ARGS+=(-v "$PROFILE_ARCH_ABS:/pgo-profile.tar.zst:ro" -e PROFILE_ARCHIVE=/pgo-profile.tar.zst)
fi
exec $C run --rm $USERNS --security-opt label=disable \
  -v "$REPO:$REPO:ro" -v "$DUMP_DIR:$DUMP_DIR:ro" -v "$OUT:$OUT" -e HOME="$OUT/.work/home" \
  -e JOBS="${JOBS:-}" \
  -e NO_PREBUILT="${NO_PREBUILT:-}" \
  -e PREBUILT_URL="${PREBUILT_URL:-}" \
  -e PREBUILT_SHA256="${PREBUILT_SHA256:-}" \
  -e PREBUILT_IGNORE_FINGERPRINT="${PREBUILT_IGNORE_FINGERPRINT:-}" \
  -e PROFILE_URL="${PROFILE_URL:-}" \
  -e PROFILE_SHA256="${PROFILE_SHA256:-}" \
  -e KIT_ALLOW_NO_PROFILE="${KIT_ALLOW_NO_PROFILE:-}" \
  -e WHOLE_AOT_EXTRA_FLAGS="${WHOLE_AOT_EXTRA_FLAGS:-}" \
  -e WHOLE_AOT_PCH="${WHOLE_AOT_PCH:-}" \
  "${EXTRA_ARGS[@]}" \
  "$IMAGE" bash "$KIT/inside.sh" "$DUMP" "$OUT"
