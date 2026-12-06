#include "sm3dl_native_pica_composition.h"

namespace Sm3dlNativeGame {

std::span<const uint32_t> Sm3dlNativePicaCompositionHookPcs() noexcept {
    return {};
}

void Sm3dlNativePicaCompositionTracker::ObserveBlockEntry(
    uint32_t pc, const sm3dl::recomp::a32::GuestState& state,
    sm3dl::recomp::a32::MemoryBus& memory) {
    static_cast<void>(pc);
    static_cast<void>(state);
    static_cast<void>(memory);
}

bool Sm3dlNativePicaCompositionTracker::TakeCommandListCompositionSpans(
    uint32_t commandListAddress, uint32_t commandListSize,
    std::vector<Sm3dlPicaCommandListCompositionSpan>& spans,
    std::string* error) {
    static_cast<void>(commandListAddress);
    static_cast<void>(commandListSize);
    static_cast<void>(error);
    spans.clear();
    return true;
}

void Sm3dlNativePicaCompositionTracker::Reset() noexcept {
    mStats = {};
}

const Sm3dlNativePicaCompositionStats&
Sm3dlNativePicaCompositionTracker::Stats() const noexcept {
    return mStats;
}

} // namespace Sm3dlNativeGame
