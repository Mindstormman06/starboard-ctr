#!/usr/bin/env bash
# Compile check of the Switch-only sources without the game dump (cloud sessions).
#
#   port/cloud-switch-check.sh                 the deko3d backend's objects
#   port/cloud-switch-check.sh TARGET...       other ninja targets of the Switch build
#   BUILD=/path port/cloud-switch-check.sh     build directory (default ~/build-switch)
#
# The game itself (sm3dl_native_game, the NRO) needs the C++ generated from the
# dump and cannot be built here. What this does: configures the Switch build
# with devkitA64 (official image docker.io/devkitpro/devkita64, which carries
# libnx, deko3d and the portlibs) with SM3DL_REQUIRE_WHOLE_AOT=OFF and compiles
# the objects named below with the real cross compiler, so code under
# `#if defined(__SWITCH__)` is at least known to compile. It says nothing about
# how the code behaves on a console or in an emulator.
#
# Written 2026-12-01 in a cloud container: no container daemon was running
# (`dockerd` started by hand), and the container reaches the session's HTTPS
# proxy through the host network. The first configure can stop while fetching
# dependencies; running the script again continues.
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BUILD=${BUILD:-$HOME/build-switch}
IMAGE=${IMAGE:-docker.io/devkitpro/devkita64:latest}
JOBS=${JOBS:-$(nproc)}
mkdir -p "$BUILD" "$HOME/.dkp-home"

OBJ=three_ds_recomp_runtime/src/CMakeFiles/three_ds_recomp_runtime.dir/fast/backends
TARGETS=("$@")
if [ ${#TARGETS[@]} -eq 0 ]; then
  TARGETS=(
    "$OBJ/gfx_deko3d.o" "$OBJ/gfx_deko3d_device.o" "$OBJ/gfx_deko3d_pica_draw.o"
    "$OBJ/gfx_deko3d_pica_resources.o" "$OBJ/gfx_deko3d_pica_targets.o"
    "$OBJ/gfx_deko3d_shaders.o" "$OBJ/gfx_deko3d_ui.o" "$OBJ/gfx_deko3d_grass.o"
    "$OBJ/gfx_deko3d_selection.o"
  )
fi

# The runtime's CMake downloads stb_image.h from github.com/<repo>/raw/..., which
# the cloud proxy refuses (an empty file is left behind and azahar_texture_pack.cpp
# then fails on stbi_*); the same pinned file comes from raw.githubusercontent.com
# (as in port/host-tests.sh).
STB="$BUILD/_deps/stb/stb_image.h"
STB_SHA256=c54b15a689e6a1f32c75e2ec23afa442e3e0e37e894b73c1974d08679b20dd5c
if ! echo "$STB_SHA256  $STB" | sha256sum -c --quiet - 2>/dev/null; then
  mkdir -p "$(dirname "$STB")"
  if curl -fsS -o "$STB.part" \
      "https://raw.githubusercontent.com/nothings/stb/0bc88af4de5fb022db643c2d8e549a0927749354/stb_image.h" &&
     echo "$STB_SHA256  $STB.part" | sha256sum -c --quiet -; then
    mv "$STB.part" "$STB"
  else
    rm -f "$STB.part"
  fi
fi

PROXY_ARGS=()
if [ -n "${HTTPS_PROXY:-}" ]; then
  PROXY_ARGS+=(-e "HTTPS_PROXY=$HTTPS_PROXY" -e "https_proxy=$HTTPS_PROXY")
fi
CA=${SSL_CERT_FILE:-}
if [ -n "$CA" ] && [ -f "$CA" ]; then
  PROXY_ARGS+=(-v "$(dirname "$CA"):$(dirname "$CA"):ro" -e "SSL_CERT_FILE=$CA" -e "CURL_CA_BUNDLE=$CA"
               -e "GIT_SSL_CAINFO=$CA")
fi

docker run --rm --network host \
  -v "$REPO:$REPO" -v "$BUILD:$BUILD" -v "$HOME/.dkp-home:/dkp-home" -e HOME=/dkp-home \
  "${PROXY_ARGS[@]}" "$IMAGE" bash -c '
    set -euo pipefail
    export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:/opt/devkitpro/portlibs/switch/bin:$PATH
    repo=$1; build=$2; jobs=$3; shift 3
    if [ ! -f "$build/build.ninja" ]; then
      cmake -S "$repo" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DSM3DL_WHOLE_AOT_PRODUCT_MODE=OFF \
        -DSM3DL_DIRECT_AOT_PLUGIN=OFF -DSM3DL_REQUIRE_WHOLE_AOT=OFF \
        > "$build/configure.log" 2>&1 || { tail -30 "$build/configure.log"; exit 1; }
    fi
    ninja -C "$build" -j "$jobs" "$@" > "$build/build.log" 2>&1 ||
      { grep -vE "^\[" "$build/build.log" | tail -80; exit 1; }
    echo "  ok    compiled for the Switch: $# target(s)"
  ' _ "$REPO" "$BUILD" "$JOBS" "${TARGETS[@]}"
