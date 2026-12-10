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

// Zero-dependency pure-Rust AArch64 ET_DYN Switch title plugin descriptor.
// Emitted directly by `sm3dl-aot-gen --emit-switch-plugin` with zero C++
// runtime dependencies, zero PT_TLS, and compact 12-byte RO dispatch entries
// resolved relative to `PluginBase`.
inline constexpr uint32_t kSm3dlRustAotPluginAbiV1 = 1U;
inline constexpr uint32_t kSm3dlRustAotFlagNativeVfp = 1U << 0U;
inline constexpr uint32_t kSm3dlRustAotFlagSampleProfile = 1U << 1U;

struct Sm3dlRustAotDispatchEntryV1 final {
  uint32_t Pc = 0U;
  uint32_t OwnerEntry = 0U;
  uint32_t ExecuteOffset = 0U; // byte offset from Sm3dlRustAotPluginV1::PluginBase
};
static_assert(sizeof(Sm3dlRustAotDispatchEntryV1) == 12U);
static_assert(offsetof(Sm3dlRustAotDispatchEntryV1, Pc) == 0U);
static_assert(offsetof(Sm3dlRustAotDispatchEntryV1, OwnerEntry) == 4U);
static_assert(offsetof(Sm3dlRustAotDispatchEntryV1, ExecuteOffset) == 8U);

struct Sm3dlRustAotSampleFnV1 final {
  uint32_t Entry = 0U;
  uint32_t NameOffset = 0U;
};
static_assert(sizeof(Sm3dlRustAotSampleFnV1) == 8U);

using Sm3dlRustAotRunLoopFn = Sm3dlWholeAotFlow (*)(
    Sm3dlWholeAotFrame *frame, Sm3dlWholeAotContext *context,
    Sm3dlAotArchitecturalState *state, uint32_t pc, uint32_t stopPc,
    const void *initialEntry);

using Sm3dlRustAotCallOneFn = Sm3dlWholeAotFlow (*)(
    Sm3dlWholeAotFrame *frame, Sm3dlWholeAotContext *context,
    Sm3dlAotArchitecturalState *state, uint32_t pc, const void *entry);

struct Sm3dlRustAotPluginV1 final {
  uint32_t AbiVersion = 0U;
  uint32_t StructSize = 0U;
  uint32_t WholeAotAbiVersion = 0U;
  uint32_t MemoryWriteObservationVersion = 0U;
  uint32_t Flags = 0U;
  uint32_t DispatchPageShift = 0U;
  uint32_t DispatchBasePage = 0U;
  uint32_t DispatchLastPage = 0U;
  const uint8_t *PluginBase = nullptr;
  const uint32_t *EntryPoints = nullptr;
  size_t EntryPointCount = 0U;
  const Sm3dlRustAotDispatchEntryV1 *DispatchEntries = nullptr;
  const uint32_t *DispatchPageOffsets = nullptr;
  size_t DispatchPageOffsetCount = 0U;
  Sm3dlRustAotRunLoopFn RunLoop = nullptr;
  Sm3dlRustAotCallOneFn CallOne = nullptr;
  void *FastEntryCache = nullptr;
  volatile uint32_t *SamplePc = nullptr;
  uint64_t *HelperCounts = nullptr;
  void *FnSlow = nullptr;
  const Sm3dlRustAotSampleFnV1 *SampleFns = nullptr;
  size_t SampleFnCount = 0U;
  const char *SampleFnNames = nullptr;
  size_t SampleFnNamesSize = 0U;
};
static_assert(offsetof(Sm3dlRustAotPluginV1, PluginBase) == 32U);
static_assert(offsetof(Sm3dlRustAotPluginV1, EntryPoints) == 40U);
static_assert(offsetof(Sm3dlRustAotPluginV1, RunLoop) == 80U);
static_assert(offsetof(Sm3dlRustAotPluginV1, FastEntryCache) == 96U);
static_assert(offsetof(Sm3dlRustAotPluginV1, SamplePc) == 104U);
static_assert(sizeof(Sm3dlRustAotPluginV1) == 160U);

extern "C" const Sm3dlRustAotPluginV1 *
sm3dl_title_rust_aot_query(uint32_t requestedAbi) noexcept;

} // namespace Sm3dlNativeGame
