#pragma once

#include "recomp/a32_runtime.h"

#include <cstdint>
#include <span>

namespace Sm3dlNativeGame {

struct Sm3dlTrueAotBlockStats {
    uint64_t Calls = 0;
    uint64_t Iterations = 0;
    uint64_t MemoryFaults = 0;
};

std::span<const uint32_t> Sm3dlTrueAotBlockEntryPoints() noexcept;
void ResetSm3dlTrueAotBlockStats() noexcept;
Sm3dlTrueAotBlockStats GetSm3dlTrueAotBlockStats() noexcept;

bool ExecuteSm3dlTrueAotBlock(
    uint32_t pc,
    sm3dl::recomp::a32::GuestState& state,
    sm3dl::recomp::a32::MemoryBus& memory,
    sm3dl::recomp::a32::ExecutionResult* result,
    void* user);

} // namespace Sm3dlNativeGame
