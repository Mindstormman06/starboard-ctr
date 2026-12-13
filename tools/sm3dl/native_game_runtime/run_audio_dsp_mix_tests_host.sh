#!/usr/bin/env bash
# Build sm3dl_native_audio_dsp_mix_tests for x86-64 with GCC and the reference flags of the audio
# sources (-O3 -ffast-math), then run it. The digests must equal the host column of kExpected (the
# original audio_core); the CMake host builds use other flags and only print their digests.
# Usage: run_audio_dsp_mix_tests_host.sh [output-directory] [source-root]
#   source-root: a checkout whose tools/sm3dl/{third_party/azahar_audio,native_game_runtime}
#   provide the DSP sources (default: this checkout).
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
out="${1:-${TMPDIR:-/tmp}/sm3dl-audio-dsp-mix-host}"
root="${2:-$repo}"
cxx="${CXX:-g++}"
json="${NLOHMANN_JSON_INCLUDE:-}"
if [[ -z "$json" ]]; then
    for candidate in "$repo"/build*/_deps/nlohmann_json-src/include /usr/include \
                     /usr/local/include; do
        if [[ -f "$candidate/nlohmann/json.hpp" ]]; then json="$candidate"; break; fi
    done
fi
if [[ -z "$json" ]]; then
    # An empty -I would take the next argument (-c) as its directory.
    echo "nlohmann/json.hpp not found: set NLOHMANN_JSON_INCLUDE to the folder that contains nlohmann/" >&2
    exit 2
fi
mkdir -p "$out"

audio="$root/tools/sm3dl/third_party/azahar_audio"
flags=(
    -std=gnu++20 -O3 -ffast-math -DNDEBUG -w -DSM3DL_DSP_MIX_HOST_REFERENCE
    -I"$root/tools/sm3dl/native_game_runtime" -I"$audio" -I"$json"
)
objects=()
for source in "$audio/audio_core/codec.cpp" "$audio/audio_core/interpolate.cpp" \
              "$audio/audio_core/hle/filter.cpp" "$audio/audio_core/hle/mixers.cpp" \
              "$audio/audio_core/hle/source.cpp" \
              "$root/tools/sm3dl/native_game_runtime/sm3dl_native_a32_dsp_hle.cpp" \
              "$here/sm3dl_native_audio_dsp_mix_tests.cpp"; do
    object="$out/$(basename "$source" .cpp).o"
    "$cxx" "${flags[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
"$cxx" -O2 "${objects[@]}" -o "$out/sm3dl_native_audio_dsp_mix_tests"
"$out/sm3dl_native_audio_dsp_mix_tests"
