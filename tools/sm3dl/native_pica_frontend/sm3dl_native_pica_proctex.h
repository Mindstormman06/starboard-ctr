#pragma once
#include "fast/renderer3ds/pica_proctex_program.h"

#include "oot3d_native_pica_frontend.h"

#include <string>

namespace Oot3dNativeGame {
struct Oot3dPicaProcTexUniformState {
    using LutTable = std::array<std::array<uint32_t, 4>, 224>;
    Oot3dPicaProcTexUniformState() : Registers{}, Lut{} {}
    explicit Oot3dPicaProcTexUniformState(Oot3dPicaUninitializedTag) noexcept {}
    std::array<std::array<uint32_t, 4>, 2> Registers;
    Oot3dPicaZeroDefaultArray<std::array<uint32_t, 4>, 224> Lut;
};

Fast::Renderer3ds::PicaProcTexProgram BuildOot3dPicaProcTexProgram(const Oot3dPicaDrawPacket& packet);
void PopulateOot3dPicaProcTexUniformState(const Oot3dPicaDrawPacket& packet,
                                          Oot3dPicaProcTexUniformState& out);

bool Oot3dPicaReferencesProceduralTexture(
    const Oot3dPicaDrawPacket& packet);

bool Oot3dPicaProceduralTextureConfigurationSupported(
    const Oot3dPicaDrawPacket& packet);

bool GenerateOot3dPicaProceduralTextureSampler(
    const Oot3dPicaDrawPacket& packet, std::string& source,
    std::string* error = nullptr);

} // namespace Oot3dNativeGame
