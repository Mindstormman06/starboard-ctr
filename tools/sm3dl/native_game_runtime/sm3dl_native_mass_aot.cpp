#include "sm3dl_native_mass_aot.h"

#include "sm3dl_native_a32_memory.h"
#include "sm3dl_typed_gameplay_bridge.h"

#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
#include "sm3dl_mass_function_boundaries.h"
#include "sm3dl_mass_generated.h"
#include "recomp/a32_direct_runtime.h"
#endif
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
#include "sm3dl_a32_generated.h"
#endif

#include <algorithm>
#include <iterator>
#include <vector>

namespace Sm3dlNativeGame {
namespace {

Sm3dlMassAotStats gStats;

#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
struct MassAotEntryCatalog {
    std::vector<uint32_t> Safe;
    std::vector<uint32_t> ExcludedBoundaries;
    Sm3dlMassAotPcFilter ExcludedFilter;
};

Sm3dlMassAotPcFilter MakePcFilter(
    std::span<const uint32_t> pcs, bool matchAllWhenEmpty) {
    Sm3dlMassAotPcFilter result;
    if (pcs.empty()) {
        result.MatchAll = matchAllWhenEmpty;
        return result;
    }
    const auto [minimum, maximum] =
        std::minmax_element(pcs.begin(), pcs.end());
    result.BasePc = *minimum & ~3U;
    result.SlotCount =
        (static_cast<size_t>(*maximum - result.BasePc) >> 2U) + 1U;
    result.Words.assign((result.SlotCount + 63U) >> 6U, 0U);
    for (const uint32_t pc : pcs) {
        if (pc < result.BasePc || ((pc - result.BasePc) & 3U) != 0U) {
            continue;
        }
        const size_t slot = (pc - result.BasePc) >> 2U;
        result.Words[slot >> 6U] |= 1ULL << (slot & 63U);
    }
    return result;
}

sm3dl::recomp::a32::direct::PcFilterView ToView(
    const Sm3dlMassAotPcFilter& filter) noexcept {
    return {
        filter.BasePc,
        filter.SlotCount,
        filter.Words.data(),
        filter.MatchAll,
    };
}

const sm3dl::recomp::mass_metadata::FunctionBoundary*
FindSemanticFunctionBoundary(uint32_t pc) {
    const auto& functions =
        sm3dl::recomp::mass_metadata::kFunctionBoundaries;
    auto candidate = std::upper_bound(
        functions.begin(), functions.end(), pc,
        [](uint32_t value, const auto& function) {
            return value < function.entry;
        });
    while (candidate != functions.begin()) {
        --candidate;
        if (pc >= candidate->entry && pc < candidate->end) {
            return &*candidate;
        }
    }
    return nullptr;
}

const MassAotEntryCatalog& GetMassAotEntryCatalog() {
    static const MassAotEntryCatalog catalog = [] {
        MassAotEntryCatalog result;
        const auto& massRegistry = sm3dl::recomp::GetA32MassDirectRegistry();
        size_t count = 0U;
        for (uint32_t index = 0U; index < massRegistry.shard_count; ++index) {
            count += massRegistry.shards[index].block_count;
        }
        std::vector<uint32_t> allEntries;
        allEntries.reserve(count);
        for (uint32_t shardIndex = 0U;
             shardIndex < massRegistry.shard_count; ++shardIndex) {
            const auto& shard = massRegistry.shards[shardIndex];
            for (uint32_t blockIndex = 0U;
                 blockIndex < shard.block_count; ++blockIndex) {
                allEntries.push_back(shard.blocks[blockIndex].pc);
            }
        }
        std::sort(allEntries.begin(), allEntries.end());
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
        const auto& packedRegistry = sm3dl::recomp::GetA32GeneratedRegistry();
        for (uint32_t shardIndex = 0U;
             shardIndex < packedRegistry.shard_count; ++shardIndex) {
            const auto& shard = packedRegistry.shards[shardIndex];
            for (uint32_t blockIndex = 0U;
                 blockIndex < shard.block_count; ++blockIndex) {
                const auto& packedBlock = shard.blocks[blockIndex];
                const auto* semanticFunction =
                    FindSemanticFunctionBoundary(packedBlock.pc);
                if (semanticFunction == nullptr ||
                    static_cast<uint64_t>(packedBlock.pc) +
                            static_cast<uint64_t>(packedBlock.op_count) * 4U <=
                        semanticFunction->end) {
                    continue;
                }
                const auto candidate =
                    std::upper_bound(allEntries.begin(), allEntries.end(),
                                     packedBlock.pc);
                if (candidate != allEntries.begin()) {
                    const uint32_t containingMassBlock = *(candidate - 1);
                    if (containingMassBlock >= semanticFunction->entry &&
                        containingMassBlock < semanticFunction->end) {
                        result.ExcludedBoundaries.push_back(
                            containingMassBlock);
                    }
                }
            }
        }
#endif
        std::sort(result.ExcludedBoundaries.begin(),
                  result.ExcludedBoundaries.end());
        result.ExcludedBoundaries.erase(
            std::unique(result.ExcludedBoundaries.begin(),
                        result.ExcludedBoundaries.end()),
            result.ExcludedBoundaries.end());
        const auto typedGameplayEntries =
            Sm3dlTypedGameplayEntryPoints();
        result.ExcludedBoundaries.insert(
            result.ExcludedBoundaries.end(), typedGameplayEntries.begin(),
            typedGameplayEntries.end());
        std::sort(result.ExcludedBoundaries.begin(),
                  result.ExcludedBoundaries.end());
        result.ExcludedBoundaries.erase(
            std::unique(result.ExcludedBoundaries.begin(),
                        result.ExcludedBoundaries.end()),
            result.ExcludedBoundaries.end());
        result.Safe.reserve(allEntries.size());
        std::set_difference(
            allEntries.begin(), allEntries.end(),
            result.ExcludedBoundaries.begin(),
            result.ExcludedBoundaries.end(),
            std::back_inserter(result.Safe));
        result.ExcludedFilter =
            MakePcFilter(result.ExcludedBoundaries, false);
        return result;
    }();
    return catalog;
}
#endif

} // namespace

bool Sm3dlMassAotAvailable() noexcept {
#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
    return true;
#else
    return false;
#endif
}

std::span<const uint32_t> Sm3dlMassAotBlockEntryPoints() noexcept {
#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
    return GetMassAotEntryCatalog().Safe;
#else
    return {};
#endif
}

size_t Sm3dlMassAotExcludedBoundaryCount() noexcept {
#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
    return GetMassAotEntryCatalog().ExcludedBoundaries.size();
#else
    return 0U;
#endif
}

Sm3dlMassAotPcFilter BuildSm3dlMassAotPcFilter(
    std::span<const uint32_t> pcs, bool matchAllWhenEmpty) {
#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
    return MakePcFilter(pcs, matchAllWhenEmpty);
#else
    static_cast<void>(pcs);
    Sm3dlMassAotPcFilter result;
    result.MatchAll = matchAllWhenEmpty;
    return result;
#endif
}

void ResetSm3dlMassAotStats() noexcept {
    gStats = {};
}

Sm3dlMassAotStats GetSm3dlMassAotStats() noexcept {
    return gStats;
}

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
    bool skipFirstBlockEntry) {
#if defined(SM3DL_NATIVE_GENERATED_MASS_AOT)
    if (result == nullptr || blockBudget == 0U) {
        return false;
    }
    const auto& registry = sm3dl::recomp::GetA32MassDirectRegistry();
    if (sm3dl::recomp::a32::direct::FindBlock(registry, pc) == nullptr) {
        return false;
    }
    const auto& catalog = GetMassAotEntryCatalog();
    if (std::binary_search(catalog.ExcludedBoundaries.begin(),
                           catalog.ExcludedBoundaries.end(), pc)) {
        return false;
    }
    uint32_t consumed = 0U;
    *result = sm3dl::recomp::a32::direct::DispatchObserved(
        registry, pc, state, memory, nullptr, nullptr, blockBudget,
        &consumed, blockEntry, blockEntryUser, ToView(blockEntryFilter),
        skipFirstBlockEntry, ToView(catalog.ExcludedFilter),
        ToView(observableExitFilter));
    if (blocksConsumed != nullptr) {
        *blocksConsumed = std::max(1U, consumed);
    }
    ++gStats.Calls;
    gStats.Blocks += consumed;
    switch (result->kind) {
    case sm3dl::recomp::a32::ExitKind::Branch:
        ++gStats.RegionExits;
        break;
    case sm3dl::recomp::a32::ExitKind::Svc:
        ++gStats.SvcExits;
        break;
    case sm3dl::recomp::a32::ExitKind::BlockLimit:
        ++gStats.BlockLimitExits;
        break;
    case sm3dl::recomp::a32::ExitKind::MemoryFault:
        ++gStats.MemoryFaults;
        break;
    case sm3dl::recomp::a32::ExitKind::MissingBlock:
        ++gStats.MissingBlocks;
        break;
    case sm3dl::recomp::a32::ExitKind::Fallback:
        ++gStats.FallbackExits;
        break;
    case sm3dl::recomp::a32::ExitKind::Unsupported:
        ++gStats.UnsupportedExits;
        break;
    default:
        break;
    }
    return true;
#else
    static_cast<void>(pc);
    static_cast<void>(state);
    static_cast<void>(memory);
    static_cast<void>(result);
    static_cast<void>(blockBudget);
    static_cast<void>(blocksConsumed);
    static_cast<void>(blockEntry);
    static_cast<void>(blockEntryUser);
    static_cast<void>(blockEntryFilter);
    static_cast<void>(observableExitFilter);
    static_cast<void>(skipFirstBlockEntry);
    return false;
#endif
}

} // namespace Sm3dlNativeGame
