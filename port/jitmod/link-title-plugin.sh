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
#     [--cold-opt-level <Og|O1|Os|O0|none>] \
#     [--cold-shard-start <N|auto>] \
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
OPT_LEVEL="O3"
COLD_OPT_LEVEL="none"
COLD_SHARD_START="auto"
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
    --cold-opt-level) COLD_OPT_LEVEL=${2#-}; shift 2 ;;
    --cold-shard-start) COLD_SHARD_START=$2; shift 2 ;;
    --block-entry-hooks) BLOCK_ENTRY_HOOKS=1; shift ;;
    --no-block-entry-hooks) BLOCK_ENTRY_HOOKS=0; shift ;;
    --pch) USE_PCH=1; shift ;;
    --no-pch) USE_PCH=0; shift ;;
    --keep-symbols) KEEP_SYMBOLS=1; shift ;;
    --jobs|-j) JOBS=$2; shift 2 ;;
    --work-dir) WORK_DIR=$2; KEEP_WORK=1; shift 2 ;;
    -h|--help)
      sed -n '2,26p' "$0"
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

if [ -z "$COLD_OPT_LEVEL" ]; then
  COLD_OPT_LEVEL="none"
fi
case "$COLD_OPT_LEVEL" in
  none|Og|O1|Os|O0) ;;
  *) echo "unsupported --cold-opt-level: $COLD_OPT_LEVEL (expected none, Og, O1, Os, or O0)" >&2; exit 2 ;;
esac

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
AS="$D/devkitA64/bin/aarch64-none-elf-as"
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
COMMON_ARCH_FLAGS=(
  -march=armv8-a+crc+crypto
  -mtune=cortex-a57
  -mtp=soft
  -DNDEBUG
  -pipe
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
  COMMON_ARCH_FLAGS+=(-DSM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
fi

BASE_FLAGS=(
  "${COMMON_ARCH_FLAGS[@]}"
  "-${OPT_LEVEL}"
  -finline-functions
)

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

RESOLVED_COLD_START=0
if [ "$COLD_OPT_LEVEL" != "none" ]; then
  if [ "$COLD_SHARD_START" = "auto" ]; then
    RESOLVED_COLD_START=$(python3 - "$GEN_DIR" <<'PY'
import json, sys
from pathlib import Path
mf = Path(sys.argv[1]) / "whole_aot_cpp_manifest.json"
if not mf.is_file():
    print(0)
    raise SystemExit(0)
try:
    d = json.loads(mf.read_text(encoding="utf-8"))
except Exception:
    print(0)
    raise SystemExit(0)
hs = int(d.get("hot_shards", 0) or 0)
entries = d.get("hot_shard_entries")
if isinstance(entries, list) and 0 < len(entries) < hs:
    hs = len(entries)
print(max(0, hs))
PY
    )
  else
    case "$COLD_SHARD_START" in
      ''|*[!0-9]*) echo "invalid --cold-shard-start: $COLD_SHARD_START" >&2; exit 2 ;;
    esac
    RESOLVED_COLD_START=$COLD_SHARD_START
  fi
fi

# Partition generated shards into hot .cpp (< RESOLVED_COLD_START), cold .cpp
# (>= RESOLVED_COLD_START), direct AArch64 assembly .S shards, and pre-emitted
# ELF64 .o shards (from sm3dl-aot-gen), ordering hot largest-first ahead of cold
# and asm so workers finish evenly.
SHARD_LIST="$WORK_DIR/shards.txt"
HOT_SHARD_LIST="$WORK_DIR/shards_hot.txt"
COLD_SHARD_LIST="$WORK_DIR/shards_cold.txt"
ASM_SHARD_LIST="$WORK_DIR/shards_asm.txt"
OBJ_SHARD_LIST="$WORK_DIR/shards_obj.txt"
python3 - "$GEN_DIR" "$RESOLVED_COLD_START" "$SHARD_LIST" "$HOT_SHARD_LIST" "$COLD_SHARD_LIST" "$ASM_SHARD_LIST" "$OBJ_SHARD_LIST" <<'PY'
import re, sys
from pathlib import Path
gen_dir = Path(sys.argv[1])
cold_start = int(sys.argv[2])
all_out, hot_out, cold_out, asm_out, obj_out = (Path(sys.argv[i]) for i in range(3, 8))
pat = re.compile(r"^sm3dl_whole_aot_shard_([0-9]+)\.cpp$")
hot, cold, asm, objs = [], [], [], []
for p in gen_dir.glob("sm3dl_whole_aot_shard_*.o"):
    objs.append(p)
obj_stems = {p.stem for p in objs}
for p in gen_dir.glob("*.cpp"):
    if p.stem in obj_stems:
        continue
    m = pat.match(p.name)
    if cold_start > 0 and m and int(m.group(1)) >= cold_start:
        cold.append(p)
    else:
        hot.append(p)
for p in gen_dir.glob("sm3dl_whole_aot_shard_*.S"):
    if p.stem in obj_stems:
        continue
    asm.append(p)
hot.sort(key=lambda p: (-p.stat().st_size, p.name))
cold.sort(key=lambda p: (-p.stat().st_size, p.name))
asm.sort(key=lambda p: (-p.stat().st_size, p.name))
objs.sort(key=lambda p: p.name)
hot_out.write_text("\n".join(str(p) for p in hot) + ("\n" if hot else ""), encoding="utf-8")
cold_out.write_text("\n".join(str(p) for p in cold) + ("\n" if cold else ""), encoding="utf-8")
asm_out.write_text("\n".join(str(p) for p in asm) + ("\n" if asm else ""), encoding="utf-8")
obj_out.write_text("\n".join(str(p) for p in objs) + ("\n" if objs else ""), encoding="utf-8")
all_items = [("hot", p) for p in hot] + [("cold", p) for p in cold] + [("asm", p) for p in asm]
all_out.write_text("\n".join(f"{tier}|{p}" for tier, p in all_items) + ("\n" if all_items else ""), encoding="utf-8")
PY
HOT_COUNT=$(wc -l < "$HOT_SHARD_LIST")
COLD_COUNT=$(wc -l < "$COLD_SHARD_LIST")
ASM_COUNT=$(wc -l < "$ASM_SHARD_LIST")
OBJ_COUNT=$(wc -l < "$OBJ_SHARD_LIST")
SHARD_COUNT=$((HOT_COUNT + COLD_COUNT + ASM_COUNT + OBJ_COUNT))
[ "$SHARD_COUNT" -gt 0 ] || { echo "no generated .cpp, .S, or .o files in $GEN_DIR" >&2; exit 1; }

PGO_FLAGS=()
if [ -n "$PGO_USE" ] && [ "$HOT_COUNT" -gt 0 ]; then
  [ -d "$PGO_USE" ] || { echo "missing PGO profile dir: $PGO_USE" >&2; exit 1; }
  PGO_USE=$(cd "$PGO_USE" && pwd)
  PGO_STAGE="$WORK_DIR/pgo"
  rm -rf "$PGO_STAGE"
  mkdir -p "$PGO_STAGE"
  # GCC resolves -fprofile-use=<dir> with -fprofile-prefix-path=$WORK_DIR/obj
  # and relative -o "${base}.o" (run from $WORK_DIR/obj) to <dir>/${base}.gcda.
  # Normalise flat, CMakeFiles#...#, and .cpp.gcda inputs into ${base}.gcda.
  matched=$(python3 - "$PGO_USE" "$PGO_STAGE" "$HOT_SHARD_LIST" <<'PY'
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
  echo "PGO staged: $matched/$HOT_COUNT hot generated unit(s) matched in $PGO_USE"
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

# 1. Compute build-key digest so repeated --work-dir invocations safely reuse
# up-to-date .o files while invalidating immediately on any flag, PGO, or header edit.
SUPPORT_SRCS=(
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_title_whole_aot_plugin.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.cpp"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory_bus_defaults.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_binary64.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_native_a32_vfp_ops.cpp"
  "$REPO/tools/sm3dl/native_a32_runtime/upstream/recomp/a32_vfp_transport.cpp"
)
if [ "$ASM_COUNT" -gt 0 ] || [ "$OBJ_COUNT" -gt 0 ]; then
  SUPPORT_SRCS+=("$REPO/tools/sm3dl/native_game_runtime/sm3dl_whole_aot_asm_helpers.cpp")
fi

SHARD_WARN_FLAGS=(-w)
if [ "$PGO_STRICT" -eq 1 ]; then
  # GCC -w suppresses -Werror=missing-profile / -Werror=coverage-mismatch too!
  SHARD_WARN_FLAGS=(-Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-label)
fi

COLD_FLAGS=(
  "${COMMON_ARCH_FLAGS[@]}"
  "-${COLD_OPT_LEVEL}"
  -fno-inline-functions
  -DSM3DL_AOT_HOT=inline
  -DSM3DL_AOT_COLD=
)

ASM_FLAGS=(
  -pipe
  -march=armv8-a+crc+crypto
  -fPIC
  -D__SWITCH__
  -DSM3DL_WHOLE_AOT_LEAN_STATS=1
)
if [ "$BLOCK_ENTRY_HOOKS" -eq 0 ]; then
  ASM_FLAGS+=(-DSM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
fi

KEY_FILES=(
  "$GEN_DIR/sm3dl_whole_aot_generated.h"
  "$GEN_DIR/sm3dl_whole_aot_generated_internal.h"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_title_whole_aot_abi.h"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.h"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_native_whole_aot_runtime.h"
  "$REPO/tools/sm3dl/native_game_runtime/sm3dl_whole_aot_asm_helpers.h"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_native_a32_vfp_aarch64.h"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_native_a32_vfp_ops.h"
  "$REPO/tools/sm3dl/native_a32_runtime/sm3dl_aot_architectural_state.h"
)
BUILD_KEY=$(
  {
    "$CXX" --version | head -n 1
    printf '%s\n' "${BASE_FLAGS[@]}" "${SHARD_EXTRA_FLAGS[@]}" "${COLD_FLAGS[@]}" "${ASM_FLAGS[@]}" "${PGO_FLAGS[@]}" "$RESOLVED_COLD_START" "$USE_PCH" "$HOT_COUNT" "$COLD_COUNT" "$ASM_COUNT" "$OBJ_COUNT"
    for kf in "${KEY_FILES[@]}"; do
      [ -f "$kf" ] && sha256sum "$kf"
    done
    if [ -n "$PGO_USE" ] && [ -d "$PGO_USE" ]; then
      for gf in "$PGO_USE"/*.gcda; do
        [ -f "$gf" ] && sha256sum "$gf"
      done
    fi
  } | sha256sum | awk '{print $1}'
)
KEY_VALID=0
if [ -f "$WORK_DIR/obj/.build-key" ] && [ "$(cat "$WORK_DIR/obj/.build-key" 2>/dev/null || true)" = "$BUILD_KEY" ]; then
  KEY_VALID=1
else
  rm -rf "$WORK_DIR/obj" "$WORK_DIR/pch"
  mkdir -p "$WORK_DIR/obj"
  printf '%s\n' "$BUILD_KEY" > "$WORK_DIR/obj/.build-key"
fi

# Compile TitleSupport + plugin entry point in parallel (no PGO flags).
SUPPORT_LIST="$WORK_DIR/support.txt"
: > "$SUPPORT_LIST"
SUPPORT_OBJS=()
idx=0
for src in "${SUPPORT_SRCS[@]}"; do
  obj="$WORK_DIR/obj/support_${idx}_$(basename "$src" .cpp).o"
  SUPPORT_OBJS+=("$obj")
  if [ "$KEY_VALID" -ne 1 ] || [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
    printf '%s|%s\n' "$src" "$obj" >> "$SUPPORT_LIST"
  fi
  idx=$((idx + 1))
done
if [ -s "$SUPPORT_LIST" ]; then
  COMPILE_SUP="$WORK_DIR/compile_support.sh"
  {
    cat <<'SH_SUP'
#!/usr/bin/env bash
set -euo pipefail
entry=$1
src=${entry%%|*}
obj=${entry#*|}
SH_SUP
    printf 'exec %q' "$CXX"
    for f in "${BASE_FLAGS[@]}" -Wall -Wno-reorder "${COMMON_INC[@]}"; do
      printf ' %q' "$f"
    done
    printf ' -c "$src" -o "$obj"\n'
  } > "$COMPILE_SUP"
  tr '\n' '\0' < "$SUPPORT_LIST" | xargs -0 -P "$JOBS" -n 1 bash "$COMPILE_SUP"
fi

# 2. Optional PCH (separate hot and cold PCHs so GCC flags match cleanly),
# then compile/assemble shards largest-first. Skip hot PCH when only the
# registry .cpp is present (all-ASM builds).
PCH_INC=()
COLD_PCH_INC=()
if [ "$USE_PCH" -eq 1 ] && [ -f "$GEN_DIR/sm3dl_whole_aot_generated_internal.h" ]; then
  mkdir -p "$WORK_DIR/pch"
  if [ "$KEY_VALID" -ne 1 ] || [ ! -f "$WORK_DIR/pch/shard_pch.hpp" ]; then
    cat > "$WORK_DIR/pch/shard_pch.hpp" <<'HPP'
#pragma once
#include "sm3dl_whole_aot_generated_internal.h"
#include "sm3dl_native_a32_memory.h"
#include <atomic>
HPP
  fi
  if [ "$HOT_COUNT" -gt 1 ]; then
    if [ "$KEY_VALID" -ne 1 ] || [ ! -f "$WORK_DIR/pch/shard_pch.hpp.gch" ]; then
      PCH_PGO_FLAGS=()
      if [ "${#PGO_FLAGS[@]}" -gt 0 ]; then
        # PCH itself has no .gcda; match the shard PGO mode while silencing missing-profile.
        PCH_PGO_FLAGS=("${PGO_FLAGS[@]}" -Wno-missing-profile)
      fi
      "$CXX" "${BASE_FLAGS[@]}" "${SHARD_EXTRA_FLAGS[@]}" -w "${PCH_PGO_FLAGS[@]}" "${COMMON_INC[@]}" \
        -x c++-header "$WORK_DIR/pch/shard_pch.hpp" \
        -o "$WORK_DIR/pch/shard_pch.hpp.gch"
    fi
    PCH_INC=(-include "$WORK_DIR/pch/shard_pch.hpp")
  fi
  if [ "$COLD_COUNT" -gt 0 ]; then
    if [ "$KEY_VALID" -ne 1 ] || [ ! -f "$WORK_DIR/pch/cold_pch.hpp.gch" ]; then
      cp "$WORK_DIR/pch/shard_pch.hpp" "$WORK_DIR/pch/cold_pch.hpp"
      "$CXX" "${COLD_FLAGS[@]}" -w "${COMMON_INC[@]}" \
        -x c++-header "$WORK_DIR/pch/cold_pch.hpp" \
        -o "$WORK_DIR/pch/cold_pch.hpp.gch"
    fi
    COLD_PCH_INC=(-include "$WORK_DIR/pch/cold_pch.hpp")
  fi
fi

COMPILE_ONE="$WORK_DIR/compile_shard.sh"
{
  cat <<'SH_HEAD'
#!/usr/bin/env bash
set -euo pipefail
entry=$1
tier=${entry%%|*}
src=${entry#*|}
base=$(basename "$src")
base=${base%.cpp}
base=${base%.S}
SH_HEAD
  printf 'cd %q\n' "$WORK_DIR/obj"
  printf 'if [ %q = "1" ] && [ -f "${base}.o" ] && [ "${base}.o" -nt "$src" ]; then exit 0; fi\n' "$KEY_VALID"
  printf 'if [ "$tier" = "asm" ]; then\n'
  printf '  IFS= read -r first_line < "$src" || first_line=""\n'
  printf '  if [ "$first_line" = "// whole-aot-asm: pure" ]; then\n'
  if [ "$BLOCK_ENTRY_HOOKS" -eq 1 ]; then
    printf '    echo "error: --block-entry-hooks requested, but $src was generated with --asm-no-block-entry-hooks" >&2\n'
    printf '    exit 2\n'
  elif [ -x "$AS" ]; then
    printf '    if ! LC_ALL=C grep -qE '\''^[[:space:]]*#'\'' "$src"; then\n'
    printf '      exec %q -EL -march=armv8-a+crc+crypto -mabi=lp64 -o "${base}.o" "$src"\n' "$AS"
    printf '    fi\n'
  fi
  printf '  fi\n  exec %q' "$CC"
  for f in "${ASM_FLAGS[@]}"; do
    printf ' %q' "$f"
  done
  printf ' -c "$src" -o "${base}.o"\nelif [ "$tier" = "cold" ]; then\n  exec %q' "$CXX"
  for f in "${COLD_FLAGS[@]}" -w "${COLD_PCH_INC[@]}" "${COMMON_INC[@]}"; do
    printf ' %q' "$f"
  done
  printf ' -c "$src" -o "${base}.o"\nelse\n  exec %q' "$CXX"
  for f in "${BASE_FLAGS[@]}" "${SHARD_EXTRA_FLAGS[@]}" "${SHARD_WARN_FLAGS[@]}" "${PGO_FLAGS[@]}" "${PCH_INC[@]}" "${COMMON_INC[@]}"; do
    printf ' %q' "$f"
  done
  printf ' -c "$src" -o "${base}.o"\nfi\n'
} > "$COMPILE_ONE"

if [ "$OBJ_COUNT" -gt 0 ] || [ "$ASM_COUNT" -gt 0 ] || [ "$COLD_COUNT" -gt 0 ]; then
  echo "Building $SHARD_COUNT generated unit(s) ($HOT_COUNT hot -${OPT_LEVEL}, $COLD_COUNT cold -${COLD_OPT_LEVEL}, $ASM_COUNT asm .S, $OBJ_COUNT pre-emitted .o, pch=$USE_PCH) with $JOBS worker(s)..."
else
  echo "Compiling $SHARD_COUNT generated C++ unit(s) (largest-first, pch=$USE_PCH) with $JOBS worker(s)..."
fi
if [ -s "$SHARD_LIST" ]; then
  tr '\n' '\0' < "$SHARD_LIST" | xargs -0 -P "$JOBS" -n 1 bash "$COMPILE_ONE"
fi

GEN_OBJS=()
while IFS= read -r entry; do
  [ -n "$entry" ] || continue
  src=${entry#*|}
  base=$(basename "$src")
  base=${base%.cpp}
  base=${base%.S}
  GEN_OBJS+=("$WORK_DIR/obj/${base}.o")
done < "$SHARD_LIST"
while IFS= read -r obj; do
  [ -n "$obj" ] || continue
  GEN_OBJS+=("$obj")
done < "$OBJ_SHARD_LIST"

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
