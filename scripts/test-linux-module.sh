#!/usr/bin/env bash
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build="${SM3DL_MODULE_BUILD_DIR:-$root/../sm3dl-module-build}"
tests=(
  sm3dl_module_tests sm3dl_tam_metadata_tests
  sm3dl_input_service_tests sm3dl_audio_service_tests
  sm3dl_filesystem_service_tests sm3dl_service_registry_tests
  sm3dl_pica_service_adapter_tests sm3dl_pica_service_client_tests
  sm3dl_pica_scanout_state_tests sm3dl_guest_memory_lease_pool_tests
  sm3dl_service_abi_c_tests
)
cmake -S "$root/runtime/sm3dl_module" -B "$build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="${CC:-clang}" -DCMAKE_CXX_COMPILER="${CXX:-clang++}"
cmake --build "$build" --target "${tests[@]}" sm3dl_native_module_loader_tests \
  --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-3}"
for test in "${tests[@]}"; do
  "$build/$test"
  printf 'PASS %s\n' "$test"
done
"$build/sm3dl_native_module_loader_tests" "$build/sm3dl_mock_module.so"
printf 'PASS sm3dl_native_module_loader_tests\n'
