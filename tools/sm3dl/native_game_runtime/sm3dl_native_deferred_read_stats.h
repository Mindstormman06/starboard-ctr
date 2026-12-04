#pragma once

// Diagnostics of guest memory's deferred writes (the destinations of raw
// texture copies done on the GPU): how often a read had to fetch a deferred
// range from the renderer (NativeA32Memory::ResolveDeferredRead calling the
// write's reader). Kept out of oot3d_native_a32_memory.h, which the
// generated game code includes.

#include <cstdint>

namespace Oot3dNativeGame {

[[nodiscard]] uint64_t NativeA32DeferredReadResolves() noexcept;

} // namespace Oot3dNativeGame
