#!/usr/bin/env bash
# Compiles and links a generated whole-AOT C++ directory into a dynamic Switch
# AArch64 title plugin (ET_DYN ELF shared object, e.g. sm3dl_title_aot.so)
# loadable by SwitchElfModule (sm3dl_switch_elf_loader.{h,cpp}).
#
# Run inside the sm3dl-kit:2 container (or any host with devkitA64 on PATH or
# DEVKITPRO set).
#
# Usage:
#   port/jitmod/link-title-plugin.sh \
#     --generated-dir <dir> \
#     --out <path/to/sm3dl_title_aot.so> \
#     [--nlohmann-inc <dir>] \
#     [--pgo-use <gcda_dir>] \
#     [--pgo-strict] \
#     [--gcse-memory-kb <KB>] \
#     [--opt-level <O1|O2|O3>] \
#     [--block-entry-hooks | --no-block-entry-hooks] \
#     [--pch | --no-pch] \
#     [--keep-symbols] \
#     [--jobs <N>] \
#     [--work-dir <dir>]
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
D=${DEVKITPRO:-/opt/devkitpro}

GEN_DIR=""
OUT_SO=""
NLOHMANN_INC=${NLOHMANN_INC:-}
PGO_USE=""
PGO_STRICT=0
GCSE_MEMORY_KB=""
OPT_LEVEL="O2"
BLOCK_ENTRY_HOOKS=0
USE_PCH=0
KEEP_SYMBOLS=0
JOBS=$(nproc 2>/dev/null || echo 4)
WORK_DIR=""
KEEP_WORK=0

while [ "$#" -gt 0 ]; do
  case "$1" in
    --generated-dir) GEN_DIR=$2; shift 2 ;;
    --out) OUT_SO=$2; shift 2 ;;
    --nlohmann-inc) NLOHMANN_INC=$2; shift 2 ;;
    --pgo-use) PGO_USE=$2; shift 2 ;;
    --pgo-prefix-path) shift 2 ;; # accepted for compatibility; .gcda names are staged automatically
    --pgo-strict) PGO_STRICT=1; shift ;;
    --gcse-memory-kb) GCSE_MEMORY_KB=$2; shift 2 ;;
    --opt-level) OPT_LEVEL=${2#-}; shift 2 ;;
    --block-entry-hooks) BLOCK_ENTRY_HOOKS=1; shift ;;
    --no-block-entry-hooks) BLOCK_ENTRY_HOOKS=0; shift ;;
    --pch) USE_PCH=1; shift ;;
    --no-pch) USE_PCH=0; shift ;;
    --keep-symbols) KEEP_SYMBOLS=1; shift ;;
    --jobs|-j) JOBS=$2; shift 2 ;;
    --work-dir) WORK_DIR=$2; KEEP_WORK=1; shift 2 ;;
    -h|--help)
      sed -n '2,24p' "$0"
      exit 0
      ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

[ -n "$GEN_DIR" ] || { echo "missing --generated-dir" >&2; exit 2; }
[ -n "$OUT_SO" ] || { echo "missing --out" >&2; exit 2; }
GEN_DIR=$(cd "$GEN_DIR" && pwd)
[ -f "$GEN_DIR/sm3dl_whole_aot_generated.h" ] || {
  echo "missing $GEN_DIR/sm3dl_whole_aot_generated.h" >&2
  exit 1
}

if [ -z "$NLOHMANN_INC" ]; then
  for cand in \
    /opt/sm3dl-deps/nlohmann_json/include \
    /opt/sm3dl-deps/nlohmann_json-src/include \
    "$REPO/../build-switch-sm3dl/_deps/nlohmann_json-src/include" \
    "$REPO/build-switch/_deps/nlohmann_json-src/include" \
    /usr/include; do
    if [ -f "$cand/nlohmann/json.hpp" ]; then
      NLOHMANN_INC=$cand
      break
    fi
  done
fi
[ -n "$NLOHMANN_INC" ] && [ -f "$NLOHMANN_INC/nlohmann/json.hpp" ] || {
  echo "could not locate nlohmann/json.hpp (pass --nlohmann-inc <dir>)" >&2
  exit 1
}

CXX="$D/devkitA64/bin/aarch64-none-elf-g++"
CC="$D/devkitA64/bin/aarch64-none-elf-gcc"
READELF="$D/devkitA64/bin/aarch64-none-elf-readelf"
[ -x "$CXX" ] || { echo "missing devkitA64 compiler: $CXX" >&2; exit 1; }

T0=$(date +%s)
if [ -z "$WORK_DIR" ]; then
  WORK_DIR=$(mktemp -d)
  trap 'rm -rf "$WORK_DIR"' EXIT
else
  mkdir -p "$WORK_DIR"
  WORK_DIR=$(cd "$WORK_DIR" && pwd)
fi
mkdir -p "$WORK_DIR/obj" "$(dirname "$OUT_SO")"

# Required PIC / local-exec TLS / hidden-visibility ABI flags:
# devkitA64 GCC with -mtp=soft miscompiles default global-dynamic TLS, whereas
# -ftls-model=local-exec emits exact Variant I offsets resolved against the
# isolated per-thread TLS block via SwitchPluginReadTpThunk.
BASE_FLAGS=(
  -march=armv8-a+crc+crypto
  -mtune=cortex-a57
  -mtp=soft
  "-${OPT_LEVEL}"
  -DNDEBUG
  -pipe
  -finline-functions
  -std=gnu++20
  -D__SWITCH__
  -fPIC
  -ftls-model=local-exec
  -fvisibility=hidden
  -fno-semantic-interposition
  -ffunction-sections
  -fdata-sections
  -fno-fast-math
  -ffp-contract=off
  -DSM3DL_NATIVE_GENERATED_WHOLE_AOT=1
  -DSM3DL_WHOLE_AOT_LEAN_STATS=1
)
if [ "$BLOCK_ENTRY_HOOKS" -eq 0 ]; then
  BASE_FLAGS+=(-DSM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
fi

SHARD_EXTRA_FLAGS=()
if [ -n "$GCSE_MEMORY_KB" ]; then
  SHARD_EXTRA_FLAGS+=("--param=max-gcse-memory=${GCSE_MEMORY_KB}")
fi

COMMON_INC=(
  -I"$GEN_DIR"
  -I"$NLOHMANN_INC"
  -I"$REPO/tools/sm3dl/native_game_runtime"
  -I"$REPO/tools/sm3dl/native_a32_runtime"
  -I"$REPO/tools/sm3dl/native_a32_runtime/upstream"
  -I"$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp"
  -I"$REPO/tools/sm3dl/native_a32_runtime/mass_cpp"
)

SHARD_LIST="$WORK_DIR/shards.txt"
python3 - "$GEN_DIR" "$SHARD_LIST" <<'PY'
import sys
from pathlib import Path
gen_dir, out_list = Path(sys.argv[1]), Path(sys.argv[2])
files = sorted(gen_dir.glob("*.cpp"), key=lambda p: (-p.stat().st_size, p.name))
out_list.write_text("\n".join(str(p) for p in files) + ("\n" if files else ""), encoding="utf-8")
PY
SHARD_COUNT=$(wc -l < "$SHARD_LIST")
[ "$SHARD_COUNT" -gt 0 ] || { echo "no generated .cpp files in $GEN_DIR" >&2; exit 1; }

PGO_FLAGS=()
if [ -n "$PGO_USE" ]; then
  [ -d "$PGO_USE" ] || { echo "missing PGO profile dir: $PGO_USE" >&2; exit 1; }
  PGO_USE=$(cd "$PGO_USE" && pwd)
  PGO_STAGE="$WORK_DIR/pgo"
  rm -rf "$PGO_STAGE"
  mkdir -p "$PGO_STAGE"
  # GCC resolves -fprofile-use=<dir> with -fprofile-prefix-path=$WORK_DIR/obj
  # and relative -o "${base}.o" (run from $WORK_DIR/obj) to <dir>/${base}.gcda.
  # Normalise flat, CMakeFiles#...#, and .cpp.gcda inputs into ${base}.gcda.
  matched=$(python3 - "$PGO_USE" "$PGO_STAGE" "$SHARD_LIST" <<'PY'
import os, sys
from pathlib import Path

pgo_src, pgo_stage, shard_list = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
bases = {Path(line.strip()).stem for line in shard_list.read_text(encoding="utf-8").splitlines() if line.strip()}
staged = 0
for gcda in sorted(pgo_src.glob("*.gcda")):
    name = gcda.name
    if "#" in name:
        name = name.rsplit("#", 1)[1]
    if name.endswith(".cpp.gcda"):
        stem = name[:-9]
    elif name.endswith(".gcda"):
        stem = name[:-5]
    else:
        continue
    dst = pgo_stage / f"{stem}.gcda"
    if dst.exists() or dst.is_symlink():
        dst.unlink()
    os.symlink(gcda, dst)
    if stem in bases:
        staged += 1
print(staged)
PY
  )
  echo "PGO staged: $matched/$SHARD_COUNT generated unit(s) matched in $PGO_USE"
  if [ "$matched" -eq 0 ]; then
    echo "error: no .gcda files in $PGO_USE matched generated shards in $GEN_DIR" >&2
    exit 1
  fi
  PGO_FLAGS+=(
    "-fprofile-use=$PGO_STAGE"
    "-fprofile-prefix-path=$WORK_DIR/obj"
    -fprofile-partial-training
  )
  if [ "$PGO_STRICT" -eq 1 ]; then
    PGO_FLAGS+=(-Werror=missing-profile -Werror=coverage-mismatch)
  else
    PGO_FLAGS+=(-Wno-missing-profile -Wno-error=coverage-mismatch)
  fi
fi

# 1. Compile TitleSupport + plugin entry point (no PGO flags).
SUPPORT_SRCS=(
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_title_whole_aot_plugin.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory_bus_defaults.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_binary64.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_native_a32_vfp_ops.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_transport.cpp"
)

SUPPORT_OBJS=()
idx=0
for src in "${SUPPORT_SRCS[@]}"; do
  obj="$WORK_DIR/obj/support_${idx}_$(basename "$src" .cpp).o"
  "$CXX" "${BASE_FLAGS[@]}" -Wall -Wno-reorder "${COMMON_INC[@]}" -c "$src" -o "$obj"
  SUPPORT_OBJS+=("$obj")
  idx=$((idx + 1))
done

SHARD_WARN_FLAGS=(-w)
if [ "$PGO_STRICT" -eq 1 ]; then
  # GCC -w suppresses -Werror=missing-profile / -Werror=coverage-mismatch too!
  SHARD_WARN_FLAGS=(-Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-label)
fi

# 2. Optional PCH (precompiled via -include so GCC loads it before #include
# "sm3dl_whole_aot_generated_internal.h"), then compile shards largest-first.
PCH_INC=()
if [ "$USE_PCH" -eq 1 ] && [ -f "$GEN_DIR/sm3dl_whole_aot_generated_internal.h" ]; then
  mkdir -p "$WORK_DIR/pch"
  cat > "$WORK_DIR/pch/shard_pch.hpp" <<'HPP'
#pragma once
#include "sm3dl_whole_aot_generated_internal.h"
#include "sm3dl_native_a32_memory.h"
#include <atomic>
HPP
  PCH_PGO_FLAGS=()
  if [ "${#PGO_FLAGS[@]}" -gt 0 ]; then
    # PCH itself has no .gcda; match the shard PGO mode while silencing missing-profile.
    PCH_PGO_FLAGS=("${PGO_FLAGS[@]}" -Wno-missing-profile)
  fi
  "$CXX" "${BASE_FLAGS[@]}" "${SHARD_EXTRA_FLAGS[@]}" -w "${PCH_PGO_FLAGS[@]}" "${COMMON_INC[@]}" \
    -x c++-header "$WORK_DIR/pch/shard_pch.hpp" \
    -o "$WORK_DIR/pch/shard_pch.hpp.gch"
  PCH_INC=(-include "$WORK_DIR/pch/shard_pch.hpp")
fi

COMPILE_ONE="$WORK_DIR/compile_shard.sh"
{
  printf '#!/usr/bin/env bash\nset -euo pipefail\nsrc=$1\nbase=$(basename "$src" .cpp)\ncd %q\n' "$WORK_DIR/obj"
  printf 'exec %q' "$CXX"
  for f in "${BASE_FLAGS[@]}" "${SHARD_EXTRA_FLAGS[@]}" "${SHARD_WARN_FLAGS[@]}" "${PGO_FLAGS[@]}" "${PCH_INC[@]}" "${COMMON_INC[@]}"; do
    printf ' %q' "$f"
  done
  printf ' -c "$src" -o "${base}.o"\n'
} > "$COMPILE_ONE"
chmod +x "$COMPILE_ONE"

echo "Compiling $SHARD_COUNT generated C++ unit(s) (largest-first, pch=$USE_PCH) with $JOBS worker(s)..."
tr '\n' '\0' < "$SHARD_LIST" | xargs -0 -P "$JOBS" -n 1 "$COMPILE_ONE"

GEN_OBJS=()
while IFS= read -r src; do
  base=$(basename "$src" .cpp)
  GEN_OBJS+=("$WORK_DIR/obj/${base}.o")
done < "$SHARD_LIST"

# 3. 4-byte zero terminator at end of .eh_frame for __register_frame_info.
cat > "$WORK_DIR/eh_end.S" <<'ASM'
.section .eh_frame,"a",@progbits
.align 2
.4byte 0
ASM
"$CC" -march=armv8-a+crc+crypto -fPIC -c "$WORK_DIR/eh_end.S" -o "$WORK_DIR/obj/eh_end.o"

# 4. Link ET_DYN shared object with 4 KiB page separation, GC sections, and
# stripped non-allocated .symtab/.strtab (SwitchElfModule uses .dynsym/.dynstr).
LINK_STRIP_FLAGS=()
if [ "$KEEP_SYMBOLS" -eq 0 ]; then
  LINK_STRIP_FLAGS+=(-Wl,-s)
fi
echo "Linking $OUT_SO..."
"$CXX" -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft "-${OPT_LEVEL}" -fPIC \
  -nostdlib -shared -Wl,-Bsymbolic -Wl,--gc-sections \
  -Wl,-z,max-page-size=0x1000 -Wl,-z,separate-code \
  "${LINK_STRIP_FLAGS[@]}" \
  "${SUPPORT_OBJS[@]}" "${GEN_OBJS[@]}" "$WORK_DIR/obj/eh_end.o" \
  -o "$OUT_SO"

# 5. Inspect headers, relocations, and verify undefined symbols against the
# host import table in sm3dl_switch_elf_loader.cpp.
echo "=== $OUT_SO summary ==="
ls -lh "$OUT_SO"
"$READELF" -l "$OUT_SO" | grep -E "Type|LOAD|DYNAMIC|TLS" || true
echo "=== relocation histogram ==="
"$READELF" -r "$OUT_SO" | grep -E "R_AARCH64_" | awk '{print $3}' | sort | uniq -c || true

UND_SYMS=$("$READELF" --dyn-syms -W "$OUT_SO" | awk '$7=="UND" && $8!="" {print $8}' | sort -u)
echo "=== undefined symbols ($(printf '%s\n' "$UND_SYMS" | grep -c . || true)) ==="
if [ -n "$UND_SYMS" ]; then
  printf '  %s\n' $UND_SYMS
fi

LOADER_SRC="$REPO/tools/sm3dl/native_game_runtime/sm3dl_switch_elf_loader.cpp"
MISSING=()
if [ -f "$LOADER_SRC" ]; then
  for sym in $UND_SYMS; do
    if ! grep -Fq "\"$sym\"" "$LOADER_SRC"; then
      MISSING+=("$sym")
    fi
  done
  if [ "${#MISSING[@]}" -gt 0 ]; then
    echo "WARNING: symbols not yet in DefaultSwitchElfHostImports():" >&2
    printf '  %s\n' "${MISSING[@]}" >&2
    exit 3
  fi
  echo "OK: every undefined symbol is registered in DefaultSwitchElfHostImports()."
fi
echo "Elapsed: $(( $(date +%s) - T0 ))s"
