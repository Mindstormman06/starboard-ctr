#pragma once

#include "sm3dl_native_pica_frontend.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sm3dl::recomp::a32 {
class MemoryBus;
struct GuestState;
} // namespace sm3dl::recomp::a32

namespace Sm3dlNativeGame {

std::span<const uint32_t> Sm3dlNativePicaCompositionHookPcs() noexcept;

struct Sm3dlNativePicaCompositionStats {
    uint64_t UiScopeEntries = 0;
    uint64_t UiScopeExits = 0;
    uint64_t UiCommandSpans = 0;
    uint64_t CmbOpaquePassEntries = 0;
    uint64_t CmbTransparentPassEntries = 0;
    uint64_t CmbPassExits = 0;
    uint64_t InvalidCmbPassEntries = 0;
    uint64_t InvalidCmbReturnAddresses = 0;
    uint64_t AtmosphereScopeEntries = 0;
    uint64_t AtmosphereScopeExits = 0;
    uint64_t AtmospherePacketSpans = 0;
    uint64_t DirectAtmosphereSpans = 0;
    uint64_t DirectAtmosphereBytes = 0;
    uint64_t NestedAtmosphereScopeEntries = 0;
    uint64_t InvalidAtmosphereCommandRanges = 0;
    uint64_t RecoveredAtmospherePacketSpans = 0;
    uint64_t InvalidAtmosphereReturnAddresses = 0;
    uint64_t IgnoredUnrelatedCommandListExecutions = 0;
    uint64_t AtmosphereSelectorReadFailures = 0;
    uint64_t PrimitivePacketEntries = 0;
    uint64_t PrimitivePacketExits = 0;
    uint64_t PrimitivePacketSpans = 0;
    uint64_t PrimitivePacketBytes = 0;
    uint64_t NestedPrimitivePacketEntries = 0;
    uint64_t InvalidPrimitivePacketReturnAddresses = 0;
    uint64_t InvalidPrimitivePacketRanges = 0;
    uint64_t UnmatchedPrimitivePacketExits = 0;
    uint64_t MeshPacketEntries = 0;
    uint64_t RecordedPacketSpans = 0;
    uint64_t CoalescedPacketSpans = 0;
    uint64_t UnattributedPacketSpans = 0;
    uint64_t InvalidPacketSpans = 0;
    uint64_t OverlappingPacketSpans = 0;
    uint64_t ConsumedPacketSpans = 0;
    uint64_t PartiallyOverlappingSubmissions = 0;
    uint64_t EvictedPacketSpans = 0;
    uint64_t ReadFailures = 0;
};

class Sm3dlNativePicaCompositionTracker final
    : public Sm3dlPicaCommandListCompositionProvider {
  public:
    void ObserveBlockEntry(uint32_t pc,
                           const sm3dl::recomp::a32::GuestState& state,
                           sm3dl::recomp::a32::MemoryBus& memory);

    bool TakeCommandListCompositionSpans(
        uint32_t commandListAddress, uint32_t commandListSize,
        std::vector<Sm3dlPicaCommandListCompositionSpan>& spans,
        std::string* error = nullptr) override;

    void Reset() noexcept;
    void SetRoomShadowShellsEnabled(bool enabled) noexcept {
        static_cast<void>(enabled);
    }
    [[nodiscard]] const Sm3dlNativePicaCompositionStats& Stats() const
        noexcept;

  private:
    Sm3dlNativePicaCompositionStats mStats;
};

} // namespace Sm3dlNativeGame
