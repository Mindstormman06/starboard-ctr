#pragma once

#include "sm3dl_native_a32_dsp_hle.h"

#include <vector>

namespace Sm3dlNativeGame {

struct NativeA32ProcessImageManifest;

std::vector<NativeA32DspPhysicalRegion>
BuildNativeA32DspPhysicalRegions(const NativeA32ProcessImageManifest &manifest);

} // namespace Sm3dlNativeGame
