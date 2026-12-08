#pragma once

#include "sm3dl_native_whole_aot_runtime.h"

#include <cstdint>
#include <span>

namespace Sm3dlNativeGame {

std::span<const uint32_t> Sm3dlWholeAotEntryPoints() noexcept;
bool ExecuteSm3dlWholeAotFunction(
    uint32_t pc,
    sm3dl::recomp::a32::GuestState& state,
    NativeA32Memory& memory,
    sm3dl::recomp::a32::ExecutionResult* result,
    Sm3dlWholeAotStats* stats,
    Sm3dlWholeAotExternalCall externalCall,
    uint32_t blockBudget,
    uint32_t* blocksConsumed,
    sm3dl::recomp::a32::BlockEntryCallback blockEntry,
    void* blockEntryUser,
    const uint32_t* blockEntryPcs,
    size_t blockEntryPcCount,
    const Sm3dlAotBlockEntryFilter* blockEntryFilter,
    bool skipFirstBlockEntry,
    uint32_t stopPc);

} // namespace Sm3dlNativeGame
