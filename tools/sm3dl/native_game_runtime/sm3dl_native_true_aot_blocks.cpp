#include "sm3dl_native_true_aot_blocks.h"

#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
#include "sm3dl_a32_true_aot_generated.h"
#endif

#include <array>

namespace Sm3dlNativeGame {
namespace {

#if !defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
constexpr uint32_t kBgCheckLineTestClearBlock = 0x003247B0U;
constexpr std::array kEntryPoints{kBgCheckLineTestClearBlock};
#endif
Sm3dlTrueAotBlockStats gStats;

#if !defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
void UpdateSubtractFlags(sm3dl::recomp::a32::GuestState& state,
                         uint32_t left, uint32_t right) noexcept {
    const uint32_t value = left - right;
    const bool carry = left >= right;
    const bool overflow =
        (((left ^ right) & (left ^ value)) &
         sm3dl::recomp::a32::kFlagN) != 0U;
    state.cpsr &= ~(sm3dl::recomp::a32::kFlagN |
                    sm3dl::recomp::a32::kFlagZ |
                    sm3dl::recomp::a32::kFlagC |
                    sm3dl::recomp::a32::kFlagV);
    if ((value & sm3dl::recomp::a32::kFlagN) != 0U) {
        state.cpsr |= sm3dl::recomp::a32::kFlagN;
    }
    if (value == 0U) {
        state.cpsr |= sm3dl::recomp::a32::kFlagZ;
    }
    if (carry) {
        state.cpsr |= sm3dl::recomp::a32::kFlagC;
    }
    if (overflow) {
        state.cpsr |= sm3dl::recomp::a32::kFlagV;
    }
}

bool ExecuteBgCheckLineTestClearBlock(
    sm3dl::recomp::a32::GuestState& state,
    sm3dl::recomp::a32::MemoryBus& memory,
    sm3dl::recomp::a32::ExecutionResult* result) {
    // Direct translation of 0x003247B0..0x003247C0. The self back-edge stays
    // in host code, as it would in a compiled function; no opcode decoder or
    // per-iteration dispatcher is entered.
    for (;;) {
        ++gStats.Iterations;
        const uint32_t writeAddress = state.r[0];
        if (!memory.Write8(writeAddress, static_cast<uint8_t>(state.r[5]))) {
            state.r[15] = 0x003247B0U;
            *result = {sm3dl::recomp::a32::ExitKind::MemoryFault,
                       state.r[15],
                       sm3dl::recomp::a32::FallbackReason::None,
                       writeAddress};
            ++gStats.MemoryFaults;
            return true;
        }
        state.r[0] = writeAddress + 1U;

        const uint32_t readAddress = state.r[8] + 0x4CU;
        if (!memory.Read32(readAddress, &state.r[2])) {
            state.r[15] = 0x003247B4U;
            *result = {sm3dl::recomp::a32::ExitKind::MemoryFault,
                       state.r[15],
                       sm3dl::recomp::a32::FallbackReason::None,
                       readAddress};
            ++gStats.MemoryFaults;
            return true;
        }
        state.r[2] += state.r[1];
        UpdateSubtractFlags(state, state.r[2], state.r[0]);
        const bool branch =
            (state.cpsr & sm3dl::recomp::a32::kFlagC) != 0U &&
            (state.cpsr & sm3dl::recomp::a32::kFlagZ) == 0U;
        if (!branch) {
            state.r[15] = 0x003247C4U;
            *result = {sm3dl::recomp::a32::ExitKind::Fallthrough,
                       state.r[15],
                       sm3dl::recomp::a32::FallbackReason::None, 0U};
            return true;
        }
    }
}
#endif

} // namespace

std::span<const uint32_t> Sm3dlTrueAotBlockEntryPoints() noexcept {
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
    return sm3dl::recomp::GetA32GeneratedTrueAotEntryPoints();
#else
    return kEntryPoints;
#endif
}

void ResetSm3dlTrueAotBlockStats() noexcept {
    gStats = {};
}

Sm3dlTrueAotBlockStats GetSm3dlTrueAotBlockStats() noexcept {
    return gStats;
}

bool ExecuteSm3dlTrueAotBlock(
    uint32_t pc,
    sm3dl::recomp::a32::GuestState& state,
    sm3dl::recomp::a32::MemoryBus& memory,
    sm3dl::recomp::a32::ExecutionResult* result,
    void*) {
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
    sm3dl::recomp::GeneratedTrueAotRunStats runStats{};
    if (!sm3dl::recomp::ExecuteA32GeneratedTrueAotBlock(
            pc, state, memory, result, &runStats)) {
        return false;
    }
    ++gStats.Calls;
    gStats.Iterations += runStats.Iterations;
    gStats.MemoryFaults += runStats.MemoryFaults;
    return true;
#else
    if (result == nullptr || pc != kBgCheckLineTestClearBlock) {
        return false;
    }
    ++gStats.Calls;
    return ExecuteBgCheckLineTestClearBlock(state, memory, result);
#endif
}

} // namespace Sm3dlNativeGame
