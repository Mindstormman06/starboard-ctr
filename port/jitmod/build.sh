#!/usr/bin/env bash
# Builds a dump-free Switch runtime/title-plugin proof-of-concept:
#   1. Synthesizes a 3-function ARM32 code.bin + ExHeader (arithmetic + BL +
#      memory store + VFP binary32 + SVC).
#   2. Runs Rust sm3dl-aot-gen --emit-cpp (function discovery + whole-AOT C++
#      with native VFP, lean-stack, and interprocedural flags).
#   3. Compiles and links test_title_aot.so (AArch64 ET_DYN, -fPIC
#      -ftls-model=local-exec -fvisibility=hidden -fno-semantic-interposition
#      -nostdlib -shared -Wl,-Bsymbolic -Wl,-z,max-page-size=0x1000).
#   4. Builds jitmod.nro linking sm3dl_switch_elf_loader.cpp + NativeA32Memory
#      + unwind-dw2-nogcs.o (NO generated AOT code statically linked!).
#
#   build.sh REPO BUILD [OUT_DIR]
# Run inside the sm3dl-kit:2 container (devkitA64 + Rust sm3dl-aot-gen).
set -euo pipefail
REPO=$1; BUILD=$2; OUT=${3:-$PWD}
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
D=${DEVKITPRO:-/opt/devkitpro}
NLOHMANN="$BUILD/_deps/nlohmann_json-src/include"
UNWIND_OBJ="$BUILD/unwind-dw2-nogcs.o"
[ -d "$NLOHMANN/nlohmann" ] || { echo "missing $NLOHMANN/nlohmann (run port/cloud-switch-check.sh first)" >&2; exit 1; }
[ -f "$UNWIND_OBJ" ] || { echo "missing $UNWIND_OBJ (run port/cloud-switch-check.sh first)" >&2; exit 1; }

WORK="$OUT/jitmod-work"
rm -rf "$WORK"
mkdir -p "$OUT" "$WORK/gen" "$WORK/obj"

# 1. Generate synthetic 3-function ARM32 code.bin + 2048-byte CTR ExHeader.
python3 - "$WORK/code.bin" "$WORK/exheader.bin" <<'PY'
import struct, sys

code_path, exh_path = sys.argv[1], sys.argv[2]
BASE = 0x00100000

def b_imm(pc, target, cond=0xE, link=True):
    delta = (target - (pc + 8)) >> 2
    assert -0x800000 <= delta <= 0x7FFFFF
    op = 0x0B000000 if link else 0x0A000000
    return (cond << 28) | op | (delta & 0x00FFFFFF)

# Layout:
# 0x00100000 main_fn:
#   push {r4, lr}
#   cmp r3, #0
#   blne svc_fn
#   bl helper_fn
#   add r0, r0, #0x100
#   str r0, [r1]
#   vmov s0, r0
#   vcvt.f32.s32 s0, s0
#   vadd.f32 s0, s0, s0
#   vcvt.s32.f32 s0, s0
#   vmov r2, s0
#   pop {r4, pc}
# 0x00100030 helper_fn:
#   add r0, r0, r0, lsl #1   ; r0 *= 3
#   add r0, r0, #7
#   bx lr
#   nop
# 0x00100040 svc_fn:
#   push {r4, lr}
#   svc #0x21
#   pop {r4, pc}
words = [
    0xE92D4010,                          # 0x00: push {r4, lr}
    0xE3530000,                          # 0x04: cmp r3, #0
    b_imm(BASE + 0x08, BASE + 0x40, 0x1, True),  # 0x08: blne svc_fn
    b_imm(BASE + 0x0C, BASE + 0x30, 0xE, True),  # 0x0C: bl helper_fn
    0xE2800C01,                          # 0x10: add r0, r0, #0x100
    0xE5810000,                          # 0x14: str r0, [r1]
    0xEE000A10,                          # 0x18: vmov s0, r0
    0xEEB80AC0,                          # 0x1C: vcvt.f32.s32 s0, s0
    0xEE300A00,                          # 0x20: vadd.f32 s0, s0, s0
    0xEEBD0AC0,                          # 0x24: vcvt.s32.f32 s0, s0
    0xEE102A10,                          # 0x28: vmov r2, s0
    0xE8BD8010,                          # 0x2C: pop {r4, pc}
    0xE0800080,                          # 0x30: add r0, r0, r0, lsl #1
    0xE2800007,                          # 0x34: add r0, r0, #7
    0xE12FFF1E,                          # 0x38: bx lr
    0xE1A00000,                          # 0x3C: nop
    0xE92D4010,                          # 0x40: push {r4, lr}
    0xEF000021,                          # 0x44: svc #0x21
    0xE8BD8010,                          # 0x48: pop {r4, pc}
    0xE1A00000,                          # 0x4C: nop
]
code = bytearray(0x1000)
for idx, w in enumerate(words):
    struct.pack_into("<I", code, idx * 4, w)
with open(code_path, "wb") as f:
    f.write(code)

# Minimal CTR ExHeader: text at 0x00100000, 1 page (0x1000), ro/data empty.
exh = bytearray(0x800)
exh[0:8] = b"JITMOD00"
struct.pack_into("<III", exh, 0x10, BASE, 1, len(words) * 4)  # text
struct.pack_into("<III", exh, 0x20, BASE + 0x1000, 0, 0)      # ro
struct.pack_into("<III", exh, 0x30, BASE + 0x1000, 0, 0)      # data
with open(exh_path, "wb") as f:
    f.write(exh)
PY

# 2. Discover functions and generate whole-AOT C++ shards using Rust sm3dl-aot-gen --emit-cpp.
AOT_BIN="${SM3DL_AOT_GEN:-}"
if [ -z "$AOT_BIN" ]; then
  for cand in \
    /opt/sm3dl-aot/sm3dl-aot-gen \
    "$REPO/tools/sm3dl/native_a32_runtime/rust_aot/target/x86_64-unknown-linux-musl/release/sm3dl-aot-gen" \
    "$REPO/tools/sm3dl/native_a32_runtime/rust_aot/target/aarch64-unknown-linux-musl/release/sm3dl-aot-gen" \
    "$REPO/tools/sm3dl/native_a32_runtime/rust_aot/target/release/sm3dl-aot-gen"; do
    if [ -x "$cand" ] && "$cand" --help >/dev/null 2>&1; then
      AOT_BIN="$cand"
      break
    fi
  done
fi
[ -n "$AOT_BIN" ] || { echo "missing sm3dl-aot-gen (run bash kit/build-rust-aot.sh first)" >&2; exit 1; }
"$AOT_BIN" \
  --emit-cpp \
  --code "$WORK/code.bin" \
  --exheader "$WORK/exheader.bin" \
  --write-program-dir "$WORK" \
  --out-dir "$WORK/gen" \
  --shards 2 \
  --native-vfp-aarch64 \
  --vfp-zero-aware \
  --no-sm3dl-defaults

# 3. Compile and link test_title_aot.so (AArch64 ET_DYN with isolated TLS + .eh_frame terminator).
CXX="$D/devkitA64/bin/aarch64-none-elf-g++"
CC="$D/devkitA64/bin/aarch64-none-elf-gcc"
READELF="$D/devkitA64/bin/aarch64-none-elf-readelf"

COMMON_INC=(
  -I"$WORK/gen"
  -I"$NLOHMANN"
  -I"$REPO/tools/sm3dl/native_game_runtime"
  -I"$REPO/tools/sm3dl/native_a32_runtime"
  -I"$REPO/tools/sm3dl/native_a32_runtime/upstream"
  -I"$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp"
  -I"$REPO/tools/sm3dl/native_a32_runtime/mass_cpp"
)

PLUGIN_FLAGS=(
  -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft
  -O2 -std=gnu++20 -Wall -D__SWITCH__
  -fPIC -ftls-model=local-exec -fvisibility=hidden -fno-semantic-interposition
  -ffunction-sections -fdata-sections
  -DSM3DL_WHOLE_AOT_LEAN_STATS
)

PLUGIN_SRCS=(
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_title_whole_aot_plugin.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory_bus_defaults.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_binary64.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_native_a32_vfp_ops.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_transport.cpp"
)
for shard in "$WORK/gen"/*.cpp; do
  PLUGIN_SRCS+=("$shard")
done

PLUGIN_OBJS=()
idx=0
for src in "${PLUGIN_SRCS[@]}"; do
  obj="$WORK/obj/plug_${idx}_$(basename "$src" .cpp).o"
  EXTRA_FP=()
  case "$src" in
    *vfp*) EXTRA_FP=(-fno-fast-math -ffp-contract=off) ;;
  esac
  "$CXX" "${PLUGIN_FLAGS[@]}" "${EXTRA_FP[@]}" "${COMMON_INC[@]}" -c "$src" -o "$obj"
  PLUGIN_OBJS+=("$obj")
  idx=$((idx + 1))
done

# 4-byte zero terminator at the end of .eh_frame so __register_frame_info stops cleanly.
cat > "$WORK/eh_end.S" <<'ASM'
.section .eh_frame,"a",@progbits
.align 2
.4byte 0
ASM
"$CC" -march=armv8-a+crc+crypto -fPIC -c "$WORK/eh_end.S" -o "$WORK/obj/eh_end.o"

"$CXX" -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -O2 -fPIC \
  -nostdlib -shared -Wl,-Bsymbolic -Wl,--gc-sections \
  -Wl,-z,max-page-size=0x1000 -Wl,-z,separate-code \
  "${PLUGIN_OBJS[@]}" "$WORK/obj/eh_end.o" \
  -o "$OUT/test_title_aot.so"

echo "=== test_title_aot.so headers & relocs ==="
ls -lh "$OUT/test_title_aot.so"
"$READELF" -l "$OUT/test_title_aot.so"
"$READELF" -r "$OUT/test_title_aot.so" | grep -E "R_AARCH64_" | awk '{print $3}' | sort | uniq -c
echo "=== test_title_aot.so undefined symbols ==="
"$READELF" --dyn-syms -W "$OUT/test_title_aot.so" | awk '$7=="UND" && $8!="" {print "  " $8}'

# 4. Build jitmod.nro (host loader + NativeA32Memory + unwind-dw2-nogcs.o, NO AOT code linked).
HOST_A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
HOST_CXXFLAGS="$HOST_A -O2 -std=gnu++20 -Wall -D__SWITCH__"

"$CXX" $HOST_CXXFLAGS -I"$D/libnx/include" "${COMMON_INC[@]}" \
  -c "$REPO/tools/sm3dl/native_game_runtime/sm3dl_switch_elf_loader.cpp" \
  -o "$WORK/obj/host_loader.o"

"$CXX" $HOST_CXXFLAGS -I"$D/libnx/include" "${COMMON_INC[@]}" \
  -c "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.cpp" \
  -o "$WORK/obj/host_mem.o"

"$CXX" $HOST_CXXFLAGS -I"$D/libnx/include" "${COMMON_INC[@]}" \
  -c "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory_bus_defaults.cpp" \
  -o "$WORK/obj/host_mem_bus.o"

"$CXX" $HOST_CXXFLAGS -I"$D/libnx/include" "${COMMON_INC[@]}" \
  -c "$HERE/main.cpp" \
  -o "$WORK/obj/host_main.o"

"$CXX" -specs="$D/libnx/switch.specs" $HOST_A \
  "$WORK/obj/host_main.o" "$WORK/obj/host_loader.o" \
  "$WORK/obj/host_mem.o" "$WORK/obj/host_mem_bus.o" \
  "$UNWIND_OBJ" \
  -L"$D/libnx/lib" -lnx -o "$OUT/jitmod.elf"

"$D/tools/bin/nacptool" --create "jitmod" "sm3dl port" "1.0" "$OUT/jitmod.nacp" > /dev/null
"$D/tools/bin/elf2nro" "$OUT/jitmod.elf" "$OUT/jitmod.nro" --nacp="$OUT/jitmod.nacp" > /dev/null
ls -lh "$OUT/jitmod.nro"
