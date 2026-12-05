#pragma once

#include "sm3dl_native_pica_draw_state.h"
#include "sm3dl/renderer/pica_render_backend.h"

#include <cstdint>
#include <span>
#include <string>

namespace Sm3dlNativeGame {

// Increment when the canonical byte layout changes. These identities are used
// by traces and offline shader packs, so host object layout is never hashed.
inline constexpr uint32_t kSm3dlPicaProgramDescriptorSchemaVersion = 3U;

struct Sm3dlPicaCanonicalDrawIdentity {
    Sm3dlPicaCanonicalDrawIdentity() noexcept
        : SchemaVersion(kSm3dlPicaProgramDescriptorSchemaVersion),
          VertexProgramId(0),
          FragmentProgramId(0),
          RasterStateId(0),
          PipelineId(0),
          DynamicStateId(0),
          FullRegisterStateId(0) {}
    explicit Sm3dlPicaCanonicalDrawIdentity(Sm3dlPicaUninitializedTag) noexcept {}

    uint32_t SchemaVersion;
    uint64_t VertexProgramId;
    uint64_t FragmentProgramId;
    uint64_t RasterStateId;
    uint64_t PipelineId;
    uint64_t DynamicStateId;
    uint64_t FullRegisterStateId;

    bool operator==(const Sm3dlPicaCanonicalDrawIdentity&) const = default;
};

enum class Sm3dlPicaFragmentUnsupportedFeature : uint32_t {
    None = 0,
    FragmentLighting = 1U << 0U,
    ProceduralTexture = 1U << 1U,
    TextureCube = 1U << 2U,
    Shadow2D = 1U << 3U,
    ShadowCube = 1U << 4U,
    Gas = 1U << 5U,
    InvalidFogMode = 1U << 6U,
    TevEncoding = 1U << 7U,
};

struct Sm3dlPicaFragmentFeatureSet {
    Sm3dlPicaFragmentFeatureSet() noexcept
        : SurfaceColorResponse{},
          FragmentLightingEnabled(false),
          ProceduralTextureEnabled(false),
          ProceduralTextureReferenced(false),
          FogEnabled(false),
          FogFlip(false),
          GasEnabled(false),
          FogMode(0),
          Texture0Type(0),
          EnabledTextureMask(0),
          ReferencedTextureMask(0),
          UnsupportedFeatureMask(0),
          FragmentLighting{} {}
    explicit Sm3dlPicaFragmentFeatureSet(Sm3dlPicaUninitializedTag) noexcept
        : SurfaceColorResponse(
              Fast::Renderer3ds::PicaSurfaceColorResponse::UninitializedTag{}),
          FragmentLighting(
              Sm3dl::Renderer::PicaFragmentLightingLayout::UninitializedTag{}) {}

    Fast::Renderer3ds::PicaSurfaceColorResponse SurfaceColorResponse;
    bool FragmentLightingEnabled;
    bool ProceduralTextureEnabled;
    bool ProceduralTextureReferenced;
    bool FogEnabled;
    bool FogFlip;
    bool GasEnabled;
    uint8_t FogMode;
    uint8_t Texture0Type;
    uint8_t EnabledTextureMask;
    uint8_t ReferencedTextureMask;
    uint32_t UnsupportedFeatureMask;
    Sm3dl::Renderer::PicaFragmentLightingLayout FragmentLighting;

    bool FullySupported() const noexcept {
        return UnsupportedFeatureMask == 0U;
    }

    bool operator==(const Sm3dlPicaFragmentFeatureSet&) const = default;
};

// Stable FNV-1a over bytes. Zero is reserved for "identity unavailable".
uint64_t HashSm3dlPicaCanonicalBytes(std::span<const uint8_t> bytes);

std::string FormatSm3dlPicaCanonicalId(uint64_t id);

Sm3dlPicaFragmentFeatureSet AnalyzeSm3dlPicaFragmentFeatures(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state);

uint64_t BuildSm3dlPicaCanonicalVertexProgramId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state);

uint64_t BuildSm3dlPicaCanonicalFragmentProgramId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state);

uint64_t BuildSm3dlPicaCanonicalRasterStateId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state);

uint64_t BuildSm3dlPicaCanonicalPipelineId(
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId,
    uint64_t rasterStateId) noexcept;

// DynamicStateId and FullRegisterStateId hash about 3 KiB of state per draw
// byte by byte, and only the Vulkan backend and the semantic trace read them.
// Off, BuildSm3dlPicaCanonicalDrawIdentity leaves both 0 (OpenGL and deko3d,
// set at start-up by the window setup). On by default.
void SetSm3dlPicaCanonicalStateIdsEnabled(bool enabled) noexcept;

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state);

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId);

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId);

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId,
    uint64_t rasterStateId,
    uint64_t pipelineId);

} // namespace Sm3dlNativeGame
