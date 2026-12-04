#pragma once

#include "sm3dl_native_pica_draw_state.h"

#include <array>
#include <cstdint>
#include <string>

namespace Sm3dlNativeGame {

constexpr size_t kSm3dlPicaPackedLightingLutCount = 22U;
constexpr std::array<uint8_t, kSm3dlPicaPackedLightingLutCount>
    kSm3dlPicaPackedLightingLutTables{
        0, 1, 3, 4, 5, 6, 8, 9, 10, 11, 12,
        13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23 };

struct Sm3dlPicaFragmentLightingUniforms {
    std::array<float, 4> GlobalAmbient{};
    std::array<std::array<float, 4>, 8> Specular0{};
    std::array<std::array<float, 4>, 8> Specular1{};
    std::array<std::array<float, 4>, 8> Diffuse{};
    std::array<std::array<float, 4>, 8> Ambient{};
    std::array<std::array<float, 4>, 8> Position{};
    std::array<std::array<float, 4>, 8> SpotDirection{};
    std::array<std::array<float, 4>, 8> Attenuation{};
    std::shared_ptr<const Sm3dlPicaLightingLutState> LutTables;
};

struct Sm3dlPicaFragmentLightingShader {
    bool Enabled = false;
    uint64_t StructuralKey = 0;
    std::string UniformDeclarations;
    std::string Helpers;
    std::string Body;
    Sm3dlPicaFragmentLightingUniforms Uniforms;
};

bool BuildSm3dlPicaFragmentLightingShader(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    Sm3dlPicaFragmentLightingShader& shader,
    std::string* error = nullptr);

} // namespace Sm3dlNativeGame
