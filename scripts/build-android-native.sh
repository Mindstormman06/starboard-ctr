#!/usr/bin/env bash
set -euo pipefail

# Publisher/developer build only. This does not create a playable APK.
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
ndk="${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the extracted Android NDK}"
build="${SM3DL_BUILD_DIR:-$root/../sm3dl-android-build}"
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-3}"
test -f "$ndk/build/cmake/android.toolchain.cmake"
args=(
  -S "$root/ports/android/native" -B "$build" -G Ninja
  "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake"
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29
  -DANDROID_STL=c++_shared -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
  "-DSM3DL_TRANSLATED_TITLE_DIR=${SM3DL_TRANSLATED_TITLE_DIR:-}"
)
targets=(
  sm3dl_module native_presentation_policy_tests
  sm3dl_android_abi_probe sm3dl_android_nri_probe
  sm3dl_native_direct_aot_tests sm3dl_probe_empty_title
  sm3dl_runtime_layout_tests sm3dl_input_service_tests
  sm3dl_audio_service_tests sm3dl_filesystem_service_tests
  sm3dl_native_module_loader_tests
)
if [[ "${SM3DL_BUILD_TITLE:-0}" == 1 ]]; then
  : "${SM3DL_TRANSLATED_TITLE_DIR:?Title builds require verified translated sources}"
  targets+=(sm3dl_android_title)
fi
cmake "${args[@]}" "$@"
cmake --build "$build" --parallel "$jobs" --target "${targets[@]}"
printf 'Android ARM64 native build completed: %s\nNot an APK or an on-device gameplay qualification.\n' "$build"
