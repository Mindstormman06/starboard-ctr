#pragma once

#include "oot3d_native_pica_draw_state.h"
#include "oot3d_native_pica_texture_interpolation.h"
#include "fast/renderer3ds/pica_affine_uniform_layout.h"
#include "oot3d/renderer/pica_shader_hooks.h"
#include "oot3d/renderer/pica_shader_source_identity.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Oot3dNativeGame {

struct Oot3dPicaVertexUniformState {
    Oot3dPicaVertexUniformState()
        : BooleanMask(0), FlipViewport(-1), PaddingZero(0), Integers{}, Floats{} {}
    explicit Oot3dPicaVertexUniformState(Oot3dPicaUninitializedTag) noexcept {}
    uint32_t BooleanMask;
    // Matches Fast::Oot3d::kPicaPackedVertexFlipViewportOffset when 0 or 1;
    // -1 marks an unset/custom state so WithOot3dPicaVulkanDrawView packs it.
    int32_t FlipViewport;
    uint64_t PaddingZero;
    std::array<std::array<uint32_t, 4>, 4> Integers;
    std::array<std::array<float, 4>, 96> Floats;
};

struct Oot3dPicaTemporalVertexProgram {
    Oot3d::Renderer::PicaVertexShaderHookLayout Hooks;
    Fast::Renderer3ds::PicaAffineUniformLayout AffineLayout;
    Oot3dCmbTextureCoordinates CmbTextureCoordinates{};
    std::string PreviousRegisterState;
    std::string PreviousMainBody;
    // The program multiplies a vector by the rows c86-c89 (DP4): on titles
    // whose model shaders keep the projection there (NW4C: Super Mario 3D
    // Land) this is a program of the 3D scene. Their 2D layer programs
    // (layout panes, text) keep discrete data in uniforms: a glyph's
    // rectangle in the font texture, matrix indices.
    bool UsesWorldProjectionRows = false;
    // Facts about the code reachable from the entry point (diagnostics and
    // the in-between sampler): a dot product with a view row c90-c92, MOVA
    // (uniforms read through an index), the instruction count, the entry.
    bool UsesViewRows = false;
    bool UsesAddressRegister = false;
    uint32_t ReachableWords = 0;
    uint32_t MainOffset = 0;
    // The uploaded program words (one copy per cached vertex shader): the
    // in-between sampler works out from them, the entry point and a draw's
    // boolean uniforms which float uniform rows the draw reads. A captured
    // draw carries all 96 rows, also the ones another draw left behind.
    std::shared_ptr<const std::vector<uint32_t>> ProgramWords;
};

struct Oot3dPicaGeneratedVertexShader {
    Oot3dPicaGeneratedVertexShader() = default;
    explicit Oot3dPicaGeneratedVertexShader(Oot3dPicaUninitializedTag tag)
        : Uniforms(tag) {}
    uint64_t StateKey = 0;
    std::string Source;
    Oot3d::Renderer::PicaShaderSourceIdentity SourceIdentity;
    std::shared_ptr<const Oot3dPicaTemporalVertexProgram>
        TemporalProgram;
    Oot3dPicaVertexUniformState Uniforms;
};

uint64_t ComputeOot3dPicaVertexShaderStateKey(
    const Oot3dPicaDrawPacket& packet);

void PopulateOot3dPicaVertexUniformState(
    const Oot3dPicaDrawPacket& packet,
    Oot3dPicaVertexUniformState& uniforms,
    int32_t flipViewport = -1) noexcept;

Oot3dPicaVertexUniformState BuildOot3dPicaVertexUniformState(
    const Oot3dPicaDrawPacket& packet);

bool GenerateOot3dPicaVertexShader(
    const Oot3dPicaDrawPacket& packet,
    const Oot3dPicaDecodedDrawState& state,
    Oot3dPicaGeneratedVertexShader& shader,
    std::string* error = nullptr,
    bool requireTranslatedProgram = false);

} // namespace Oot3dNativeGame
