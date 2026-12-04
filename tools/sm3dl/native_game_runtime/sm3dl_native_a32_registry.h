#pragma once

#include "recomp/a32_runtime.h"

#include <cstdint>
#include <span>

namespace Sm3dlNativeGame {

// The packed registry is a compatibility input, not the authority for a
// whole-AOT product. A registry-less native backend is dispatched through the
// NativeBlockCallback path in the pinned runtime.
const sm3dl::recomp::a32::Registry& Sm3dlNativeA32Registry() noexcept;
void ConfigureSm3dlNativeA32Candidates(
    std::span<const uint32_t> entryPoints) noexcept;

} // namespace Sm3dlNativeGame
