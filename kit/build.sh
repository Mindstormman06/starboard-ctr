#!/usr/bin/env bash
# kit/build.sh DUMP [OUT_DIR]: builds the Switch port from your own decrypted dump.
#   DUMP     a decrypted .3ds, .cci, .cia or .cxi of the game (see kit/README.md), or a folder
#            with code.bin, exheader.bin, romfs.bin and exefs/
#   OUT_DIR  where the SD card folder goes (default: ./out); copy OUT_DIR/sd/switch to your card
# Needs podman or docker. Everything happens on your computer; nothing is uploaded.
set -euo pipefail
KIT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(dirname "$KIT")
DUMP=${1:?usage: kit/build.sh DUMP [OUT_DIR]}
[ -e "$DUMP" ] || { echo "no such file or folder: $DUMP" >&2; exit 2; }
# Absolute paths without GNU realpath (macOS has none with -m).
DUMP=$(cd "$(dirname "$DUMP")" && pwd -P)/$(basename "$DUMP")
OUT=${2:-$PWD/out}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd -P)
if command -v podman > /dev/null; then C=podman; USERNS="--userns=keep-id"
elif command -v docker > /dev/null; then C=docker; USERNS="--user $(id -u):$(id -g)"
else echo "the kit needs podman or docker (see kit/README.md)" >&2; exit 2; fi
IMAGE=sm3dl-kit:1
# Disk: the image (about 3 GB), the game files (about 0.6 GB) and the build (about 3 GB).
free_gb=$(df -Pk "$OUT" | awk 'NR==2{print int($4/1048576)}')
if [ "${free_gb:-0}" -lt 8 ]; then
  echo "only ${free_gb} GB free where the output goes ($OUT); the kit needs about 8 GB" >&2; exit 2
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
    if [ -n "$vm" ]; then mem_mb=$(( ${vm%% *} / 1048576 )); threads=${vm##* }
    else mem_mb=$(( $(sysctl -n hw.memsize 2>/dev/null || echo 8589934592) / 1048576 )); fi
  fi
  by_mem=$(( mem_mb / 1536 )); [ "$by_mem" -lt 1 ] && by_mem=1
  [ "${threads:-0}" -lt 1 ] && threads=1
  JOBS=$(( threads < by_mem ? threads : by_mem ))
  echo "Using $JOBS parallel jobs ($threads threads, $((mem_mb / 1024)) GB memory available; JOBS=N to change)."
fi
echo "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
$C build -q -t "$IMAGE" "$KIT" > /dev/null
DUMP_DIR=$(dirname "$DUMP")
exec $C run --rm $USERNS --security-opt label=disable \
  -v "$REPO:$REPO:ro" -v "$DUMP_DIR:$DUMP_DIR:ro" -v "$OUT:$OUT" -e HOME="$OUT/.work/home" \
  -e JOBS="$JOBS" "$IMAGE" bash "$KIT/inside.sh" "$DUMP" "$OUT"
