#pragma once
#include "fast/renderer3ds/pica_proctex_program.h"

#include "sm3dl_native_pica_frontend.h"

#include <string>

namespace Sm3dlNativeGame {
struct Sm3dlPicaProcTexUniformState {
    using LutTable = std::array<std::array<uint32_t, 4>, 224>;
    Sm3dlPicaProcTexUniformState() : Lut{}, Registers{} {}
    explicit Sm3dlPicaProcTexUniformState(Sm3dlPicaUninitializedTag) noexcept {}
    Sm3dlPicaZeroDefaultArray<std::array<uint32_t, 4>, 224> Lut;
    std::array<std::array<uint32_t, 4>, 2> Registers;
};

Fast::Renderer3ds::PicaProcTexProgram BuildSm3dlPicaProcTexProgram(const Sm3dlPicaDrawPacket& packet);
void PopulateSm3dlPicaProcTexUniformState(const Sm3dlPicaDrawPacket& packet,
                                          Sm3dlPicaProcTexUniformState& out);

bool Sm3dlPicaReferencesProceduralTexture(
    const Sm3dlPicaDrawPacket& packet);

bool Sm3dlPicaProceduralTextureConfigurationSupported(
    const Sm3dlPicaDrawPacket& packet);

bool GenerateSm3dlPicaProceduralTextureSampler(
    const Sm3dlPicaDrawPacket& packet, std::string& source,
    std::string* error = nullptr);

} // namespace Sm3dlNativeGame
