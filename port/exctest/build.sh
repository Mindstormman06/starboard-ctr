#!/usr/bin/env bash
# Build dump-free B46 exception-unwinding test NROs (unpatched vs patched
# libgcc unwind-dw2.o) using the devkitA64 Docker container.
#
#   port/exctest/build.sh [OUT_DIR]
#
# Output:
#   OUT_DIR/exctest_unpatched.nro  (reproduces Ryujinx SIGABRT on first throw)
#   OUT_DIR/exctest_patched.nro    (passes main + worker thread throw/rethrow)
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
OUT=${1:-${HOME}/cloud-emu/nro/exctest-check}
IMAGE=${IMAGE:-docker.io/devkitpro/devkita64:latest}
mkdir -p "$OUT"

docker run --rm -u "$(id -u):$(id -g)" \
  -v "$REPO:/src:ro" \
  -v "$OUT:/out" \
  "$IMAGE" bash -c '
set -euo pipefail
export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:$PATH
CFLAGS="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -ftls-model=local-exec -ffunction-sections -fdata-sections -D__SWITCH__ -O3 -ffast-math -DNDEBUG -std=gnu++20 -fPIE"
LFLAGS="-L/opt/devkitpro/libnx/lib -fPIE -specs=/opt/devkitpro/libnx/switch.specs -fno-fast-math"

aarch64-none-elf-g++ $CFLAGS -isystem /opt/devkitpro/libnx/include \
  -c /src/port/exctest/main.cpp -o /out/exctest.o

python3 /src/port/patch-switch-libgcc-unwind.py \
  --compiler aarch64-none-elf-g++ \
  --ar aarch64-none-elf-gcc-ar \
  --output /out/unwind-dw2-nogcs.o \
  -- -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

nacptool --create "exctest" "sm3dl port" "0.1.0" /out/exctest.nacp

aarch64-none-elf-g++ $CFLAGS $LFLAGS /out/exctest.o -lnx -lm -o /out/exctest_unpatched.elf
elf2nro /out/exctest_unpatched.elf /out/exctest_unpatched.nro --nacp=/out/exctest.nacp

aarch64-none-elf-g++ $CFLAGS $LFLAGS /out/exctest.o /out/unwind-dw2-nogcs.o -lnx -lm -o /out/exctest_patched.elf
elf2nro /out/exctest_patched.elf /out/exctest_patched.nro --nacp=/out/exctest.nacp

python3 /src/port/patch-switch-libgcc-unwind.py --check-elf /out/exctest_patched.elf
'
echo "built: $OUT/exctest_unpatched.nro and $OUT/exctest_patched.nro"
