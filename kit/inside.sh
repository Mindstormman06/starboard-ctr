#!/usr/bin/env bash
# kit/inside.sh DUMP OUT: the whole build, inside the kit's container (kit/build.sh starts it).
# Writes OUT/sd/switch/sm3dl/ (copy OUT/sd/switch to the SD card's switch folder) and keeps its
# work in OUT/.work (delete it to start from scratch; a second run reuses what it can).
# Release flags without -g (devkitPro's default has it): debug information for the 326 MB of
# generated code made a large shard take 367 s instead of 145 s and 14.6 MB instead of 1.1 MB;
# GCC's code is the same with and without it, and the symbol names stay for crash reports.
set -euo pipefail
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DUMP=$1; OUT=$2; JOBS=${JOBS:-$(nproc)}
DEPS=${SM3DL_DEPS_DIR:-/opt/sm3dl-deps}
W=$OUT/.work; mkdir -p "$W/home"
A32=$REPO/tools/sm3dl/native_a32_runtime
T0=$(date +%s)
fmt_elapsed() {
  local dt=$(( $(date +%s) - T0 ))
  printf '%dm %02ds' $(( dt / 60 )) $(( dt % 60 ))
}
step() { printf '\n[%s, %s] %s\n' "$(date +%H:%M:%S)" "$(fmt_elapsed)" "$*"; }

step "1/7 Reading your dump"
python3 -I "$REPO/kit/extract_dump.py" "$DUMP" "$W/game"

step "2/7 Finding the game's functions"
python3 -E -s "$A32/discover_functions.py" --code "$W/game/code.bin" --exheader "$W/game/exheader.bin" \
  --output "$W/inventory.csv" --profile title --program-output "$W/aot_program.json" \
  --selection-output "$W/functions.json" > "$W/discover.log"

step "3/7 Translating the game's code to C++ ($JOBS jobs)"
valid_profile_bundle() {
  [ -d "$1/gcda" ] && [ -f "$1/hot-functions.txt" ] && compgen -G "$1/gcda/*.gcda" > /dev/null
}

PGO_URL="" PGO_SHA256="" PGO_GEN_SHA256="" PGO_GCC=""
# The compiler the profile and the prebuilt runtime must have been made with: GCC's counter files
# do not apply across compiler versions, and the toolchain image is brought up to date when built.
GCC_NOW=$(aarch64-none-elf-gcc -dumpfullversion 2>/dev/null || true)
GXX_NOW=$(aarch64-none-elf-g++ --version 2>/dev/null | head -n 1 || true)
if [ -f "$REPO/kit/profile/profile.json" ]; then
  mapfile -t _pgo_meta < <(python3 -I - "$REPO/kit/profile/profile.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
print(d.get("archive_url", ""))
print(d.get("archive_sha256", ""))
print(d.get("generated_sha256", ""))
print(d.get("gcc_version", ""))
PY
  )
  PGO_URL=${_pgo_meta[0]:-}
  PGO_SHA256=${_pgo_meta[1]:-}
  PGO_GEN_SHA256=${_pgo_meta[2]:-}
  PGO_GCC=${_pgo_meta[3]:-}
fi

PROFILE_BUNDLE=""
if [ -n "${PROFILE_DIR:-}" ]; then
  if valid_profile_bundle "$PROFILE_DIR"; then
    PROFILE_BUNDLE="$PROFILE_DIR"
    echo "  Using local PGO profile folder: $PROFILE_BUNDLE"
  else
    echo "  Warning: PROFILE_DIR does not contain gcda/*.gcda and hot-functions.txt: $PROFILE_DIR" >&2
  fi
elif [ -n "${PROFILE_ARCHIVE:-}" ] && [ -f "$PROFILE_ARCHIVE" ]; then
  ARCH_SHA=$(sha256sum "$PROFILE_ARCHIVE" | awk '{print $1}')
  if valid_profile_bundle "$W/pgo-profile" && [ "$(cat "$W/pgo-profile/.archive-sha256" 2>/dev/null || true)" = "$ARCH_SHA" ]; then
    PROFILE_BUNDLE="$W/pgo-profile"
    echo "  Reusing unpacked local PGO profile archive."
  else
    rm -rf "$W/pgo-profile.tmp"; mkdir -p "$W/pgo-profile.tmp"
    if zstd -d -c "$PROFILE_ARCHIVE" | tar -C "$W/pgo-profile.tmp" -xf - && valid_profile_bundle "$W/pgo-profile.tmp"; then
      printf '%s\n' "$ARCH_SHA" > "$W/pgo-profile.tmp/.archive-sha256"
      rm -rf "$W/pgo-profile"; mv "$W/pgo-profile.tmp" "$W/pgo-profile"
      PROFILE_BUNDLE="$W/pgo-profile"
      echo "  Unpacked local PGO profile archive."
    else
      rm -rf "$W/pgo-profile.tmp"
      echo "  Warning: failed to unpack PROFILE_ARCHIVE: $PROFILE_ARCHIVE" >&2
    fi
  fi
elif valid_profile_bundle "$REPO/kit/profile"; then
  PROFILE_BUNDLE="$REPO/kit/profile"
elif [ -z "${PROFILE_URL:-}" ] && valid_profile_bundle "$W/pgo-profile" && \
     { [ -z "$PGO_SHA256" ] || [ "$(cat "$W/pgo-profile/.archive-sha256" 2>/dev/null || true)" = "$PGO_SHA256" ]; }; then
  PROFILE_BUNDLE="$W/pgo-profile"
  echo "  Reusing cached PGO profile."
else
  DL_PGO_URL="" DL_PGO_SHA256=""
  if [ -n "${PROFILE_URL:-}" ]; then
    DL_PGO_URL="$PROFILE_URL"
    DL_PGO_SHA256="${PROFILE_SHA256:-}"
  elif [ -n "$PGO_URL" ] && [ -n "$PGO_SHA256" ]; then
    DL_PGO_URL="$PGO_URL"
    DL_PGO_SHA256="$PGO_SHA256"
  fi
  if [ -n "$DL_PGO_URL" ]; then
    echo "  Fetching verified PGO profile archive..."
    PGO_FETCH_OK=1
    if [ -f "$W/pgo-profile.tar.zst" ] && [ -n "$DL_PGO_SHA256" ] && \
       printf '%s  %s\n' "$DL_PGO_SHA256" "$W/pgo-profile.tar.zst" | sha256sum -c --status -; then
      echo "  Using cached PGO profile archive."
    else
      rm -f "$W/pgo-profile.tar.zst.part"
      if curl -fsSL --retry 3 --connect-timeout 15 -o "$W/pgo-profile.tar.zst.part" "$DL_PGO_URL"; then
        if [ -n "$DL_PGO_SHA256" ]; then
          if printf '%s  %s\n' "$DL_PGO_SHA256" "$W/pgo-profile.tar.zst.part" | sha256sum -c --status -; then
            mv "$W/pgo-profile.tar.zst.part" "$W/pgo-profile.tar.zst"
          else
            echo "  PGO profile archive checksum mismatch." >&2
            rm -f "$W/pgo-profile.tar.zst.part"
            PGO_FETCH_OK=0
          fi
        else
          mv "$W/pgo-profile.tar.zst.part" "$W/pgo-profile.tar.zst"
        fi
      else
        echo "  Could not download PGO profile archive." >&2
        rm -f "$W/pgo-profile.tar.zst.part"
        PGO_FETCH_OK=0
      fi
    fi
    if [ "$PGO_FETCH_OK" = "1" ]; then
      rm -rf "$W/pgo-profile.tmp"; mkdir -p "$W/pgo-profile.tmp"
      if zstd -d -c "$W/pgo-profile.tar.zst" | tar -C "$W/pgo-profile.tmp" -xf - && \
         valid_profile_bundle "$W/pgo-profile.tmp"; then
        sha256sum "$W/pgo-profile.tar.zst" | awk '{print $1}' > "$W/pgo-profile.tmp/.archive-sha256"
        rm -rf "$W/pgo-profile"; mv "$W/pgo-profile.tmp" "$W/pgo-profile"
        PROFILE_BUNDLE="$W/pgo-profile"
        echo "  Verified PGO profile archive."
      else
        rm -rf "$W/pgo-profile.tmp"
      fi
    fi
  fi
fi

if [ -z "$PROFILE_BUNDLE" ] && [ "${KIT_ALLOW_NO_PROFILE:-0}" != "1" ]; then
  echo "profile: PGO profile archive is not available." >&2
  echo "The game code would be about twice as slow without it. Configure archive_url in" >&2
  echo "kit/profile/profile.json, pass PROFILE_ARCHIVE=/path/to/sm3dl-pgo-profile.tar.zst" >&2
  echo "(or PROFILE_DIR=...), or set KIT_ALLOW_NO_PROFILE=1 to build without it." >&2
  exit 1
fi

# The options of the training build the profile was made with (kit/profile/profile.json).
mapfile -t GEN_OPTIONS < <(python3 -I - "$REPO/kit/profile/profile.json" "$PROFILE_BUNDLE" <<'PY'
import json, sys
opts = json.load(open(sys.argv[1], encoding="utf-8"))["generator_options"]
bundle = sys.argv[2]
out = []
i = 0
while i < len(opts):
    opt = opts[i]
    if not bundle and opt in ("--hot-functions", "--hot-shards"):
        i += 2
        continue
    if bundle and opt == "kit/profile/hot-functions.txt":
        out.append(f"{bundle}/hot-functions.txt")
    else:
        out.append(opt)
    i += 1
print("\n".join(out))
PY
)
rm -rf "$W/cpp.tmp"; mkdir -p "$W/cpp.tmp"
python3 -E -s "$A32/generate_whole_aot_cpp.py" --program "$W/aot_program.json" --selection "$W/functions.json" \
  --code "$W/game/code.bin" "${GEN_OPTIONS[@]}" --jobs "$JOBS" --output "$W/cpp.tmp" > "$W/generate.log"
# Only the files whose content changed are replaced (new time stamps), so a second run recompiles
# only the pieces that changed (an unchanged run recompiles nothing).
if [ -d "$W/cpp" ]; then
  for f in "$W/cpp.tmp"/*; do b=${f##*/}; cmp -s "$f" "$W/cpp/$b" || cp "$f" "$W/cpp/$b"; done
  for f in "$W/cpp"/*; do [ -e "$W/cpp.tmp/${f##*/}" ] || rm -f "$f"; done
  rm -rf "$W/cpp.tmp"
else
  mv "$W/cpp.tmp" "$W/cpp"
fi

# The profile: only for generated C++ identical to the training build's.
PROFILE_ARGS=(-DSM3DL_WHOLE_AOT_PROFILE_MODE=none)
actual=$(python3 -I "$REPO/kit/generated_digest.py" "$W/cpp")
PGO_GCC_OK=1
[ -n "$PGO_GCC" ] && [ "$PGO_GCC" != "$GCC_NOW" ] && PGO_GCC_OK=0
if [ -n "$PROFILE_BUNDLE" ] && [ "$PGO_GEN_SHA256" = "$actual" ] && [ "$PGO_GCC_OK" = 1 ]; then
  # GCC names each .gcda after its object's path in the build folder ('/' -> '#').
  rm -rf "$W/profile"; mkdir -p "$W/profile"
  prefix="CMakeFiles#sm3dl_native_whole_aot.dir#$(printf '%s' "${W#/}/cpp" | tr '/' '#')#"
  for f in "$PROFILE_BUNDLE/gcda/"*.gcda; do
    b=$(basename "$f")
    case "$b" in CMakeFiles#*) cp "$f" "$W/profile/$b" ;; *) cp "$f" "$W/profile/$prefix$b" ;; esac
  done
  PROFILE_ARGS=(-DSM3DL_WHOLE_AOT_PROFILE_MODE=use -DSM3DL_WHOLE_AOT_PROFILE_FILE="$W/profile")
  # The build does not see the counter files as inputs: when the profile changed since the last
  # build (a newer repository with the same translation), every game piece is compiled again.
  profile_sum=$(cat "$REPO/kit/profile/profile.json" "$PROFILE_BUNDLE/gcda/"*.gcda | sha256sum | cut -c1-64)
  if [ -f "$W/profile.sha256" ] && [ "$(cat "$W/profile.sha256")" != "$profile_sum" ]; then
    touch "$W/cpp/"*
  fi
  echo "$profile_sum" > "$W/profile.sha256"
  echo "  profile: matches this game version and generator ($(ls "$W/profile" | wc -l) files)"
elif [ "${KIT_ALLOW_NO_PROFILE:-0}" = "1" ]; then
  if [ -f "$W/profile.sha256" ] && [ "$(cat "$W/profile.sha256")" != "none" ]; then
    touch "$W/cpp/"*
  fi
  echo "none" > "$W/profile.sha256"
  echo "  profile: not applied (generated $actual); building without PGO (slower game code)"
elif [ "$PGO_GCC_OK" = 0 ]; then
  echo "profile: made with GCC $PGO_GCC, but this toolchain has GCC $GCC_NOW (devkitPro updated it)." >&2
  echo "The profile does not apply to another compiler version, and the game code would be about" >&2
  echo "twice as slow without it. Use a newer version of this repository (with a profile for this" >&2
  echo "compiler), or set KIT_ALLOW_NO_PROFILE=1 to build without it." >&2
  exit 1
else
  echo "profile: does NOT match this translation (expected $PGO_GEN_SHA256, got $actual)." >&2
  echo "The game code would be about twice as slow without it. Use the supported game version and" >&2
  echo "the repository's own generator, or set KIT_ALLOW_NO_PROFILE=1 to build without it." >&2
  exit 1
fi

step "4/7 Preparing the Switch runtime"
EXPECTED_FP=$(python3 -I "$REPO/kit/runtime-fingerprint.py" "$REPO")
verify_prebuilt_dir() {
  python3 -I - "$1" "$EXPECTED_FP" "${PREBUILT_IGNORE_FINGERPRINT:-0}" "$GXX_NOW" <<'PY'
import json, sys
from pathlib import Path

root, expected_fp, ignore_fp = Path(sys.argv[1]), sys.argv[2], sys.argv[3] == "1"
compiler_now = sys.argv[4]
manifest_path = root / "manifest.json"
if not manifest_path.is_file():
    raise SystemExit(1)
try:
    m = json.loads(manifest_path.read_text(encoding="utf-8"))
except Exception:
    raise SystemExit(1)
if m.get("format") != "sm3dl_switch_prebuilt_runtime_v1":
    raise SystemExit(1)
if not ignore_fp and m.get("runtime_fingerprint") != expected_fp:
    raise SystemExit(1)
# Made with another compiler version (the toolchain image is brought up to date when built):
# build the runtime from source instead of linking objects of two compilers.
if m.get("compiler_version") and compiler_now and m["compiler_version"] != compiler_now:
    raise SystemExit(1)
if not (root / m.get("unwind_obj", "")).is_file():
    raise SystemExit(1)
libs = m.get("libraries", [])
if not libs:
    raise SystemExit(1)
for rel in libs:
    if not (root / rel).is_file():
        raise SystemExit(1)
PY
}

PREBUILT=""
if [ "${NO_PREBUILT:-0}" = "1" ]; then
  echo "  Prebuilt runtime disabled (NO_PREBUILT=1); building runtime from source."
elif [ -n "${PREBUILT_DIR:-}" ]; then
  if verify_prebuilt_dir "$PREBUILT_DIR"; then
    PREBUILT="$PREBUILT_DIR"
    echo "  Using local prebuilt Switch runtime: $PREBUILT"
  else
    echo "  Local PREBUILT_DIR does not match this runtime revision or compiler; building from source."
  fi
else
  if verify_prebuilt_dir "$W/prebuilt"; then
    PREBUILT="$W/prebuilt"
    echo "  Reusing cached prebuilt Switch runtime."
  else
    CFG_URL="" CFG_SHA256="" CFG_FP=""
    if [ -f "$REPO/kit/prebuilt.json" ]; then
      mapfile -t _cfg_meta < <(python3 -I - "$REPO/kit/prebuilt.json" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    d = {}
print(d.get("url", ""))
print(d.get("sha256", ""))
print(d.get("runtime_fingerprint", ""))
PY
      )
      CFG_URL=${_cfg_meta[0]:-}
      CFG_SHA256=${_cfg_meta[1]:-}
      CFG_FP=${_cfg_meta[2]:-}
    fi
    DL_URL="" DL_SHA256=""
    if [ -n "${PREBUILT_URL:-}" ]; then
      DL_URL="$PREBUILT_URL"
      DL_SHA256="${PREBUILT_SHA256:-}"
    elif [ -n "$CFG_URL" ] && [ -n "$CFG_SHA256" ]; then
      if [ "${PREBUILT_IGNORE_FINGERPRINT:-0}" = "1" ] || [ "$CFG_FP" = "$EXPECTED_FP" ]; then
        DL_URL="$CFG_URL"
        DL_SHA256="$CFG_SHA256"
      else
        echo "  Configured prebuilt runtime matches an older source revision; building from source."
      fi
    fi

    if [ -n "$DL_URL" ]; then
      echo "  Fetching prebuilt Switch runtime archive..."
      FETCH_OK=1
      if [ -f "$W/prebuilt.tar.zst" ] && [ -n "$DL_SHA256" ] && \
         printf '%s  %s\n' "$DL_SHA256" "$W/prebuilt.tar.zst" | sha256sum -c --status -; then
        echo "  Using cached prebuilt archive."
      else
        rm -f "$W/prebuilt.tar.zst.part"
        if curl -fsSL --retry 3 --connect-timeout 15 -o "$W/prebuilt.tar.zst.part" "$DL_URL"; then
          if [ -n "$DL_SHA256" ]; then
            if printf '%s  %s\n' "$DL_SHA256" "$W/prebuilt.tar.zst.part" | sha256sum -c --status -; then
              mv "$W/prebuilt.tar.zst.part" "$W/prebuilt.tar.zst"
            else
              echo "  Prebuilt archive checksum mismatch; falling back to building from source."
              rm -f "$W/prebuilt.tar.zst.part"
              FETCH_OK=0
            fi
          else
            mv "$W/prebuilt.tar.zst.part" "$W/prebuilt.tar.zst"
          fi
        else
          echo "  Could not download prebuilt runtime; falling back to building from source."
          rm -f "$W/prebuilt.tar.zst.part"
          FETCH_OK=0
        fi
      fi
      if [ "$FETCH_OK" = "1" ]; then
        rm -rf "$W/prebuilt.tmp"; mkdir -p "$W/prebuilt.tmp"
        if zstd -d -c "$W/prebuilt.tar.zst" | tar -C "$W/prebuilt.tmp" -xf - && \
           verify_prebuilt_dir "$W/prebuilt.tmp"; then
          rm -rf "$W/prebuilt"; mv "$W/prebuilt.tmp" "$W/prebuilt"
          PREBUILT="$W/prebuilt"
          echo "  Verified prebuilt Switch runtime."
        else
          echo "  Prebuilt runtime archive failed verification; falling back to building from source."
          rm -rf "$W/prebuilt.tmp"
        fi
      fi
    elif [ -z "$CFG_URL" ]; then
      echo "  No prebuilt runtime configured yet; building runtime from source."
    fi
  fi
fi

if [ -z "$PREBUILT" ]; then
  if [ ! -s "$W/uam/lib/libuam.a" ]; then
    echo "  Building the console's shader compiler (UAM)..."
    UAM_SOURCE_DIR="${DEPS}/uam" "$REPO/tools/sm3dl/uam/fetch-uam.sh" "$W/uam-src"
    "$REPO/tools/sm3dl/uam/build-uam-inside.sh" "$W/uam-src" "$W/uam-build" "$W/uam"
  fi
fi

step "5/7 Configuring"
BUILD_MODE=$([ -n "$PREBUILT" ] && echo prebuilt || echo source)
if [ -d "$W/build" ] && [ "$(cat "$W/build/.sm3dl-build-mode" 2>/dev/null || true)" != "$BUILD_MODE" ]; then
  rm -rf "$W/build"
fi
mkdir -p "$W/build/sem_registro_a32"
printf '%s\n' "$BUILD_MODE" > "$W/build/.sm3dl-build-mode"

# The homebrew menu shows this version: the source commit names the code a tester built.
# The source commit: from git, or (a ZIP downloaded from GitHub has no .git) from kit/source-commit,
# which git archive fills in through export-subst (.gitattributes).
COMMIT=$(git -c safe.directory='*' -C "$REPO" rev-parse --short=7 HEAD 2>/dev/null || true)
if [ -z "$COMMIT" ]; then
  # Filled in only in an archive made by git; otherwise it still reads $Format:%h$.
  SOURCE_COMMIT=$(head -n 1 "$REPO/kit/source-commit" 2>/dev/null || true)
  case "$SOURCE_COMMIT" in
    *Format*) ;;
    *) COMMIT=$(printf '%s' "$SOURCE_COMMIT" | tr -cd '0-9a-f' | cut -c1-7) ;;
  esac
fi
VERSION="0.1.0-${COMMIT:-local}"
COMMON_CMAKE=(
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake"
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG"
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG"
  -DSM3DL_WHOLE_AOT_LEAN_STATS=ON
  -DSM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=OFF
  "${PROFILE_ARGS[@]}"
  -DSM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES="$JOBS"
  -DSM3DL_WHOLE_AOT_GENERATED_DIR="$W/cpp"
  -DSM3DL_WHOLE_AOT_PCH="${WHOLE_AOT_PCH:-ON}"
  -DSM3DL_WHOLE_AOT_EXTRA_FLAGS="${WHOLE_AOT_EXTRA_FLAGS:-}"
  -DSM3DL_SWITCH_HEAP_MB=0
  -DSM3DL_SWITCH_NRO_NAME="$(cat "$W/game/title.txt")"
  -DSM3DL_SWITCH_NRO_AUTHOR="built with the sm3dl kit"
  -DSM3DL_SWITCH_NRO_ICON="$W/game/icon.jpg"
  -DSM3DL_SWITCH_NRO_VERSION="$VERSION"
)

if [ -n "$PREBUILT" ]; then
  cmake -S "$REPO" -B "$W/build" -G Ninja \
    "${COMMON_CMAKE[@]}" \
    -DSM3DL_PREBUILT_RUNTIME_DIR="$PREBUILT" \
    > "$W/configure.log" 2>&1 \
    || { tail -30 "$W/configure.log"; exit 1; }
else
  EXTRA_CMAKE=()
  if [ -d "$DEPS/imgui" ]; then
    PATCH="$REPO/runtime/three_ds_recomp/cmake/dependencies/patches/imgui-fixes-and-config.patch"
    PATCH_HASH=$(sha256sum "$PATCH" | awk '{print $1}')
    if [ ! -f "$W/deps/imgui/.patch-sha256" ] || [ "$(cat "$W/deps/imgui/.patch-sha256")" != "$PATCH_HASH" ]; then
      rm -rf "$W/deps/imgui"
      mkdir -p "$W/deps"
      cp -a "$DEPS/imgui" "$W/deps/imgui"
      git -C "$W/deps/imgui" init -q
      git -C "$W/deps/imgui" apply "$PATCH"
      rm -rf "$W/deps/imgui/.git"
      printf '%s\n' "$PATCH_HASH" > "$W/deps/imgui/.patch-sha256"
    fi
    EXTRA_CMAKE+=(
      -DFETCHCONTENT_FULLY_DISCONNECTED=ON
      -DFETCHCONTENT_SOURCE_DIR_IMGUI="$W/deps/imgui"
      -DFETCHCONTENT_SOURCE_DIR_THREADPOOL="$DEPS/threadpool"
      -DFETCHCONTENT_SOURCE_DIR_PRISM="$DEPS/prism"
      -DFETCHCONTENT_SOURCE_DIR_MONOCYPHER="$DEPS/monocypher"
      -DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON="$DEPS/nlohmann_json"
      -DFETCHCONTENT_SOURCE_DIR_TINYXML2="$DEPS/tinyxml2"
      -DFETCHCONTENT_SOURCE_DIR_LIBZIP="$DEPS/libzip"
      -DFETCHCONTENT_SOURCE_DIR_SPDLOG="$DEPS/spdlog"
      -DFETCHCONTENT_SOURCE_DIR_ZSTD="$DEPS/zstd"
      -DSM3DL_STB_IMAGE_HEADER="$DEPS/stb/stb_image.h"
    )
  fi
  cmake -S "$REPO" -B "$W/build" -G Ninja \
    "${COMMON_CMAKE[@]}" \
    -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF -DSM3DL_DIRECT_AOT_PLUGIN=OFF \
    -DSM3DL_REQUIRE_WHOLE_AOT=ON -DSM3DL_REBUILD_WHOLE_AOT=ON -DSM3DL_REGENERATE_WHOLE_AOT=OFF \
    -DSM3DL_WHOLE_AOT_THINLTO=OFF \
    -DSM3DL_WHOLE_AOT_PROGRAM="$W/aot_program.json" -DSM3DL_WHOLE_AOT_SELECTION="$W/functions.json" \
    -DSM3DL_WHOLE_AOT_CODE_BIN="$W/game/code.bin" -DSM3DL_WHOLE_AOT_EXHEADER="$W/game/exheader.bin" \
    -DSM3DL_A32_AOT_GENERATED_DIR="$W/build/sem_registro_a32" -DSM3DL_UAM_DIR="$W/uam" \
    "${EXTRA_CMAKE[@]}" \
    > "$W/configure.log" 2>&1 \
    || { tail -30 "$W/configure.log"; exit 1; }
fi

step "6/7 Compiling with $JOBS jobs (the longest step)"
ninja -C "$W/build" -j"$JOBS" sm3dl_native_game_nro > "$W/build.log" 2>&1 \
  || { grep -m5 -B2 -A10 "error" "$W/build.log" || tail -30 "$W/build.log"; exit 1; }

step "7/7 Making the SD card folder"
D=$OUT/sd/switch/sm3dl
mkdir -p "$D/game/exefs" "$D/config" "$D/savedata" "$D/logs" "$D/shadercache"
install -m 0644 "$W/build/sm3dl_native_game.nro" "$D/sm3dl.nro"
# The version (also in the Homebrew Menu); the game writes it into boot-status.txt, which bug reports carry.
printf '%s\n' "$VERSION" > "$D/version.txt"
for f in code.bin exheader.bin romfs.bin; do
  cmp -s "$W/game/$f" "$D/game/$f" || install -m 0644 "$W/game/$f" "$D/game/$f"
done
cp -f "$W/game/exefs/"* "$D/game/exefs/"
( cd "$D/game" && python3 -E -s "$A32/build_process_manifest.py" --exheader exheader.bin --code-bin code.bin \
    --romfs-image romfs.bin --exefs-dir exefs --output sm3dl_native_process_manifest.json > /dev/null )
python3 -I - "$D/game/sm3dl_native_process_manifest.json" <<'PY'
import json, sys
path = sys.argv[1]
m = json.load(open(path)); s = m["source"]
s["code_bin_path"] = "code.bin"; s["exheader_path"] = "exheader.bin"; s["romfs_image_path"] = "romfs.bin"
if "exefs_directory" in s: s["exefs_directory"] = "exefs"
json.dump(m, open(path, "w"), indent=1)
PY
R=$(mktemp -d); mkdir -p "$R/shaders/opengl"
install -m 0644 "$REPO/runtime/three_ds_recomp/src/fast/shaders/opengl/default.shader.glsl" "$R/shaders/opengl/"
( cd "$R" && cmake -E tar cf resources.o2r --format=zip shaders ) && install -m 0644 "$R/resources.o2r" "$D/resources.o2r"
rm -rf "$R"
# Default settings, only where the card has none (a second build keeps the player's choices).
for f in "$REPO/kit/config-defaults/"*; do
  [ -e "$D/config/$(basename "$f")" ] || install -m 0644 "$f" "$D/config/"
done
OUT_DISPLAY=${HOST_OUT_DISPLAY:-$OUT}
step "Done in $(fmt_elapsed): copy $OUT_DISPLAY/sd/switch to your SD card's switch folder"
