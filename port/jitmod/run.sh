#!/usr/bin/env bash
# Cloud container: builds test_title_aot.so + jitmod.nro and runs jitmod.nro in
# Ryujinx, verifying dynamic Switch code-memory loading, AArch64 relocations,
# isolated plugin TLS, native VFP, NativeA32Memory writes, and C++ exception
# unwinding (ObservableExit) across the dynamic plugin boundary.
#   BUILD="$HOME/build-switch-sm3dl" port/jitmod/run.sh
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
BUILD=${BUILD:-$HOME/build-switch-sm3dl}
OUT=${OUT:-$HOME/cloud-emu/nro}
IMAGE=${IMAGE:-sm3dl-kit:2}
SECS=${SECS:-60}
SD=$("$REPO/port/cloud-ryujinx.sh" --sd)/switch/sm3dl
mkdir -p "$OUT" "$SD/logs"

docker run --rm -u "$(id -u):$(id -g)" \
  -v "$REPO:$REPO:ro" -v "$BUILD:$BUILD:ro" -v "$OUT:$OUT" -w "$OUT" \
  "$IMAGE" "$REPO/port/jitmod/build.sh" "$REPO" "$BUILD" "$OUT"

cp "$OUT/test_title_aot.so" "$SD/test_title_aot.so"
rm -f "$SD/logs/jitmod.txt"
"$REPO/port/cloud-ryujinx.sh" "$OUT/jitmod.nro" "$SECS" | tail -5
if [ ! -f "$SD/logs/jitmod.txt" ]; then
  echo "FAIL: logs/jitmod.txt was not written"
  exit 1
fi
cat "$SD/logs/jitmod.txt"
if ! grep -q "^OK: switch elf title plugin passed" "$SD/logs/jitmod.txt"; then
  echo "FAIL: missing OK verdict"
  exit 1
fi
echo "  ok    jitmod (dynamic Switch title AOT plugin)"
