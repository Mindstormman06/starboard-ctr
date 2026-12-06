#pragma once

// Optional hand-written native overrides for translated guest functions.
// No title-specific overrides are shipped in this repository.

#include "sm3dl_native_whole_aot_runtime.h"
#include "sm3dl_aot_architectural_state.h"

#include <cstddef>
#include <cstdint>

namespace Sm3dlNativeGame {

extern bool gSm3dlGuestOverridesEnabled;

inline bool Sm3dlGuestOverridesEnabled() noexcept {
    return gSm3dlGuestOverridesEnabled;
}

void SetSm3dlGuestOverridesEnabled(bool enabled) noexcept;

struct Sm3dlGuestOverrideProfileHook {
    sm3dl::recomp::a32::BlockEntryCallback Callback = nullptr;
    bool (*Forwards)(const void* user, uint32_t first, uint32_t last) noexcept = nullptr;
    void (*Mark)(void* user, uint32_t pc) noexcept = nullptr;
};

extern Sm3dlGuestOverrideProfileHook gSm3dlGuestOverrideProfileHook;

struct Sm3dlGuestOverrideInfo {
    uint32_t Entry = 0;
    const char* Name = "";
    uint64_t Calls = 0;
    uint64_t Declined = 0;
};

size_t Sm3dlGuestOverrideCount() noexcept;
const Sm3dlGuestOverrideInfo* Sm3dlGuestOverrideTable() noexcept;

} // namespace Sm3dlNativeGame
