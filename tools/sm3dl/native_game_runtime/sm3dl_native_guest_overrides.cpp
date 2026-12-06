// Empty guest override table: no title-specific hand-decompiled overrides are
// shipped in the repository.

#include "sm3dl_native_guest_overrides.h"

namespace Sm3dlNativeGame {

bool gSm3dlGuestOverridesEnabled = false;
Sm3dlGuestOverrideProfileHook gSm3dlGuestOverrideProfileHook{};

void SetSm3dlGuestOverridesEnabled(bool enabled) noexcept {
    gSm3dlGuestOverridesEnabled = enabled;
}

size_t Sm3dlGuestOverrideCount() noexcept {
    return 0U;
}

const Sm3dlGuestOverrideInfo* Sm3dlGuestOverrideTable() noexcept {
    return nullptr;
}

} // namespace Sm3dlNativeGame
