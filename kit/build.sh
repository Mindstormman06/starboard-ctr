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
IMAGE=sm3dl-kit:1
mkdir -p "$OUT"
echo "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
$C build -q -t "$IMAGE" "$KIT" > /dev/null
DUMP_DIR=$(dirname "$DUMP")
exec $C run --rm $USERNS --security-opt label=disable \
  -v "$REPO:$REPO:ro" -v "$DUMP_DIR:$DUMP_DIR:ro" -v "$OUT:$OUT" -e HOME="$OUT/.work/home" \
  -e JOBS="${JOBS:-}" "$IMAGE" bash "$KIT/inside.sh" "$DUMP" "$OUT"
