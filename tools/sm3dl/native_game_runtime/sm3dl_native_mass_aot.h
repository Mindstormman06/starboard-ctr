#pragma once

#include "recomp/a32_runtime.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Sm3dlNativeGame {

class NativeA32Memory;

struct Sm3dlMassAotStats {
    uint64_t Calls = 0;
    uint64_t Blocks = 0;
    uint64_t RegionExits = 0;
    uint64_t SvcExits = 0;
    uint64_t BlockLimitExits = 0;
    uint64_t MemoryFaults = 0;
    uint64_t MissingBlocks = 0;
    uint64_t FallbackExits = 0;
    uint64_t UnsupportedExits = 0;
};

struct Sm3dlMassAotPcFilter {
    uint32_t BasePc = 0;
    size_t SlotCount = 0;
    std::vector<uint64_t> Words;
    bool MatchAll = false;
};

bool Sm3dlMassAotAvailable() noexcept;
std::span<const uint32_t> Sm3dlMassAotBlockEntryPoints() noexcept;
size_t Sm3dlMassAotExcludedBoundaryCount() noexcept;
Sm3dlMassAotPcFilter BuildSm3dlMassAotPcFilter(
    std::span<const uint32_t> pcs, bool matchAllWhenEmpty);
void ResetSm3dlMassAotStats() noexcept;
Sm3dlMassAotStats GetSm3dlMassAotStats() noexcept;

bool ExecuteSm3dlMassAot(
    uint32_t pc,
    sm3dl::recomp::a32::GuestState& state,
    NativeA32Memory& memory,
    sm3dl::recomp::a32::ExecutionResult* result,
    uint32_t blockBudget,
    uint32_t* blocksConsumed,
    sm3dl::recomp::a32::BlockEntryCallback blockEntry,
    void* blockEntryUser,
    const Sm3dlMassAotPcFilter& blockEntryFilter,
    const Sm3dlMassAotPcFilter& observableExitFilter,
    bool skipFirstBlockEntry);

} // namespace Sm3dlNativeGame
