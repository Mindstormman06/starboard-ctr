#!/usr/bin/env bash
set -euo pipefail

# Developer build only. Forge installations must consume precompiled modules.
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build="${SM3DL_BUILD_DIR:-$root/../sm3dl-linux-build}"
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-3}"
args=(
  -S "$root" -B "$build" -G Ninja
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  # No C++ modules are used; minimal Clang SDKs omit clang-scan-deps.
  -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
  -DSM3DL_WHOLE_AOT_PRODUCT_MODE=ON -DSM3DL_DIRECT_AOT_PLUGIN=ON
  -DSM3DL_ENABLE_VULKAN_RENDERER=ON
)
if [[ -n "${SM3DL_FFX_SHADER_BUNDLE:-}" ]]; then
  args+=( -DTHREE_DS_RECOMP_ENABLE_SSSR=ON
    "-DTHREE_DS_RECOMP_FFX_SHADER_BUNDLE=$SM3DL_FFX_SHADER_BUNDLE" )
else
  args+=( -DTHREE_DS_RECOMP_ENABLE_SSSR=OFF )
fi
if [[ -n "${SM3DL_DEPS_PREFIX:-}" ]]; then
  args+=("-DCMAKE_PREFIX_PATH=$SM3DL_DEPS_PREFIX")
fi
if [[ -n "${SM3DL_VULKAN_INCLUDE:-}" ]]; then
  args+=("-DVulkan_INCLUDE_DIR=$SM3DL_VULKAN_INCLUDE")
fi
cmake "${args[@]}"
cmake --build "$build" --target sm3dl_public_runtime sm3dl_game_module --parallel "$jobs"
