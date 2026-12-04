#pragma once

#include "oot3d_native_pica_draw_state.h"
#include "fast/renderer3ds/pica_tev_program.h"
#include "fast/renderer3ds/pica_lighting_program.h"
#include "fast/renderer3ds/pica_proctex_program.h"
#include "oot3d_native_pica_fragment_lighting_gen.h"
#include "oot3d_native_pica_proctex.h"
#include "oot3d/renderer/pica_shader_hooks.h"
#include "oot3d/renderer/pica_shader_source_identity.h"

#include <array>
#include <cstdint>
#include <string>

namespace Oot3dNativeGame {

enum class Oot3dPicaTevMode { Specialized, Parametric };

struct Oot3dPicaFragmentUniformState {
    using FogLutArray = std::array<std::array<float, 2>, 128>;
    using FogLutType = Oot3dPicaZeroDefaultArray<std::array<float, 2>, 128>;

    Oot3dPicaFragmentUniformState()
        : TevConstants{}, CombinerBufferColor{}, AlphaReference(0),
          FogColor{}, FogLut{}, TextureLodBias{}, Lighting{},
          ShadowTextureBias(0), ShadowOrthographic(0),
          ShadowBiasConstant(0.0F), ShadowBiasLinear(0.0F),
          TevProgram{}, LightingProgram{}, FragmentControl{},
          ProcTexProgram{}, LightingRevision(0U), ProgramRevision(0U) {}
    explicit Oot3dPicaFragmentUniformState(
        Oot3dPicaUninitializedTag tag) noexcept
        : Lighting(tag),
          TevProgram(Fast::Renderer3ds::PicaUninitializedTag{}),
          LightingProgram(Fast::Renderer3ds::PicaUninitializedTag{}),
          ProcTexProgram(tag),
          LightingRevision(0U),
          ProgramRevision(0U) {}
    std::array<std::array<float, 4>, 6> TevConstants;
    std::array<float, 4> CombinerBufferColor;
    int32_t AlphaReference;
    std::array<float, 4> FogColor;
    FogLutType FogLut;
    std::array<float, 4> TextureLodBias;
    Oot3dPicaFragmentLightingUniformState Lighting;
    int32_t ShadowTextureBias;
    int32_t ShadowOrthographic;
    float ShadowBiasConstant;
    float ShadowBiasLinear;
    Fast::Renderer3ds::PicaTevProgram TevProgram;
    Fast::Renderer3ds::PicaLightingProgram LightingProgram;
    std::array<uint32_t, 4> FragmentControl; // native fog, alpha-test, texture main/config0
    Oot3dPicaProcTexUniformState ProcTexProgram;
    // Globally unique revision of Lighting when populated from cached decode
    // (0 when manually constructed, restored from savestate or interpolated).
    uint64_t LightingRevision;
    // Globally unique revision of TevProgram + LightingProgram when populated
    // from cached structural decode (0 when uncached or restored from savestate).
    uint64_t ProgramRevision;
};

struct Oot3dPicaGeneratedFragmentShader {
    Oot3dPicaGeneratedFragmentShader() = default;
    explicit Oot3dPicaGeneratedFragmentShader(Oot3dPicaUninitializedTag tag)
        : Uniforms(tag) {}
    uint64_t StateKey = 0;
    std::string Source;
    Oot3d::Renderer::PicaShaderSourceIdentity SourceIdentity;
    Oot3d::Renderer::PicaShaderHookLayout Hooks;
    Oot3dPicaFragmentUniformState Uniforms;
};

// True when a specialized program's PICA depth equals the rasterized depth
// exactly, so it leaves depth to fixed function.
bool Oot3dPicaFragmentDepthIsRasterDepth(const Oot3dPicaDecodedDrawState& state,
                                         Oot3dPicaTevMode mode = Oot3dPicaTevMode::Specialized);

uint64_t ComputeOot3dPicaFragmentShaderStateKey(
    const Oot3dPicaDrawPacket& packet,
    const Oot3dPicaDecodedDrawState& state,
    Oot3dPicaTevMode mode = Oot3dPicaTevMode::Specialized);

void PopulateOot3dPicaFragmentUniformState(
    const Oot3dPicaDrawPacket& packet,
    Oot3dPicaFragmentUniformState& uniforms);

void PopulateOot3dPicaFragmentUniformState(
    const Oot3dPicaDrawPacket& packet,
    Oot3dPicaFragmentUniformState& uniforms,
    const Fast::Renderer3ds::PicaTevProgram* cachedTevProgram,
    const Fast::Renderer3ds::PicaLightingProgram* cachedLightingProgram,
    uint64_t cachedProgramRevision = 0U);

Oot3dPicaFragmentUniformState BuildOot3dPicaFragmentUniformState(
    const Oot3dPicaDrawPacket& packet);

// OfflineSource emits identical code without draw-time uniforms or resident
// lighting LUTs. It rejects missing data that would be embedded into source.
bool GenerateOot3dPicaFragmentShader(
    const Oot3dPicaDrawPacket& packet,
    const Oot3dPicaDecodedDrawState& state,
    Oot3dPicaGeneratedFragmentShader& shader,
    std::string* error = nullptr,
    Oot3dPicaShaderBuildPurpose purpose = Oot3dPicaShaderBuildPurpose::RuntimeDraw,
    Oot3dPicaTevMode mode = Oot3dPicaTevMode::Specialized);

// The parametric program of one structural configuration. Its text depends
// only on native fragment lighting, an integer (shadow) texture 0 and the
// procedural texture unit; every parametric draw program is one of these,
// with draw-specific hooks.
bool GenerateOot3dPicaParametricBaseFragmentShader(
    bool fragmentLighting, bool integerTexture0,
    Oot3dPicaGeneratedFragmentShader& shader, std::string* error = nullptr,
    bool procTex = true, bool lightingUsesLuts = true);

} // namespace Oot3dNativeGame
