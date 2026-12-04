#pragma once

#include "sm3dl_native_whole_aot_runtime.h"

#include <cstddef>
#include <cstdint>

namespace Sm3dlNativeGame {

class NativeA32Memory;

inline constexpr uint32_t kSm3dlWholeAotPluginAbiV2 = 2U;

using Sm3dlWholeAotExecuteFunctionV2 = bool (*)(
    uint32_t pc, sm3dl::recomp::a32::GuestState &state,
    NativeA32Memory &memory, sm3dl::recomp::a32::ExecutionResult *result,
    Sm3dlWholeAotStats *stats, Sm3dlWholeAotExternalCall externalCall,
    uint32_t blockBudget, uint32_t *blocksConsumed,
    sm3dl::recomp::a32::BlockEntryCallback blockEntry, void *blockEntryUser,
    const uint32_t *blockEntryPcs, size_t blockEntryPcCount,
    const Sm3dlAotBlockEntryFilter *blockEntryFilter, bool skipFirstBlockEntry,
    uint32_t stopPc);

using Sm3dlWholeAotExecutionActiveV2 = bool (*)() noexcept;
using Sm3dlWholeAotObservableExitV2 = void (*)(
    uint32_t pc, const sm3dl::recomp::a32::GuestState *state);

struct Sm3dlWholeAotProgramV2 final {
  uint32_t AbiVersion = 0U;
  uint32_t StructSize = 0U;
  const uint32_t *EntryPoints = nullptr;
  size_t EntryPointCount = 0U;
  Sm3dlWholeAotExecuteFunctionV2 Execute = nullptr;
  Sm3dlWholeAotExecutionActiveV2 ExecutionActive = nullptr;
  Sm3dlWholeAotObservableExitV2 ObservableExit = nullptr;
  // Optional tail, gated by StructSize. Generated code uses checked memory
  // helpers from its own support library, not the host executable's helpers.
  // Version 3 includes native per-page write generations and a new fast-page
  // stride. Recompile every shard and its support library; older modules are
  // rejected rather than allowed to bypass cache invalidation.
  uint32_t MemoryWriteObservationVersion = 0U;
};

static_assert(offsetof(Sm3dlWholeAotProgramV2, MemoryWriteObservationVersion) == 48U);
static_assert(sizeof(Sm3dlWholeAotProgramV2) == 56U);

extern "C" const Sm3dlWholeAotProgramV2 *
sm3dl_title_whole_aot_query(uint32_t requestedAbi) noexcept;

} // namespace Sm3dlNativeGame
