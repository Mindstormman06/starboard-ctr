#pragma once

#include "sm3dl_native_a32_memory.h"
#include "sm3dl_native_pica_frontend.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

struct Sm3dlPicaTextureCopySpan {
    uint32_t InputAddress = 0;
    uint32_t OutputAddress = 0;
    uint32_t Size = 0;
};

struct Sm3dlPicaTextureCopyPlan {
    uint32_t Size = 0;
    std::vector<Sm3dlPicaTextureCopySpan> Spans;
};

// Raw GSP TextureCopy: widths and gaps are measured in 16-byte blocks,
// independently of the format or dimensions of any GPU surface involved.
bool BuildSm3dlPicaTextureCopyPlan(
    const Sm3dlGspCommandPacket& command, Sm3dlPicaTextureCopyPlan& plan,
    std::string* error = nullptr);

// The caller must first flush GPU-owned source/destination ranges and then
// invalidate destination aliases. This function alone does not complete GSP.
bool ExecuteSm3dlPicaTextureCopy(
    const Sm3dlPicaTextureCopyPlan& plan, NativeA32Memory& memory,
    std::string* error = nullptr);

bool ExecuteSm3dlPicaDisplayTransfer(
    const Sm3dlPicaDisplayTransfer& transfer, NativeA32Memory& memory,
    std::string* error = nullptr);

bool ExecuteSm3dlPicaMemoryFill(const Sm3dlPicaMemoryFill& fill,
                                NativeA32Memory& memory,
                                std::string* error = nullptr);

} // namespace Sm3dlNativeGame
