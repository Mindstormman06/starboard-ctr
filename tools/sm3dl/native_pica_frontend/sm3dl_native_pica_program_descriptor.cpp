#include "sm3dl_native_pica_program_descriptor.h"
#include "sm3dl_native_pica_canonical_hash.h"
#include "sm3dl_native_pica_fragment_lighting_gen.h"
#include "sm3dl_native_pica_fragment_shader_gen.h"
#include "sm3dl_native_pica_proctex.h"
#include "fast/sm3dl/pica_fragment_lighting.h"

#include <atomic>
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace Sm3dlNativeGame {
namespace {

constexpr uint64_t kFnvOffset = CanonicalHashDetail::OffsetBasis;
constexpr uint64_t kFnvPrime = CanonicalHashDetail::Prime;
constexpr size_t kSm3dlPicaRegisterWords =
    std::tuple_size_v<decltype(Sm3dlPicaDrawPacket::Registers)>;

constexpr std::array<uint16_t, 6> kTevStageBases{
    0x0C0U, 0x0C8U, 0x0D0U, 0x0D8U, 0x0F0U, 0x0F8U};

constexpr uint32_t FeatureBit(Sm3dlPicaFragmentUnsupportedFeature feature) {
    return static_cast<uint32_t>(feature);
}

bool IsSupportedColorModifier(uint8_t modifier) {
    switch (modifier) {
    case 0x0U:
    case 0x1U:
    case 0x2U:
    case 0x3U:
    case 0x4U:
    case 0x5U:
    case 0x8U:
    case 0x9U:
    case 0xCU:
    case 0xDU:
        return true;
    default:
        return false;
    }
}

bool IsSupportedTevSource(uint8_t source) {
    return source <= 0x6U || source == 0xDU || source == 0xEU ||
           source == 0xFU;
}

constexpr uint64_t MakeDomainSeed(std::string_view domain) noexcept {
    uint64_t h = kFnvOffset;
    const auto addU32 = [&](uint32_t v) {
        for (uint32_t s = 0; s < 32U; s += 8U) {
            h = (h ^ static_cast<uint8_t>(v >> s)) * kFnvPrime;
        }
    };
    addU32(kSm3dlPicaProgramDescriptorSchemaVersion);
    addU32(static_cast<uint32_t>(domain.size()));
    for (const char ch : domain) {
        h = (h ^ static_cast<uint8_t>(ch)) * kFnvPrime;
    }
    return h;
}

constexpr std::array<uint64_t, 17> kFnvPrimePowers = []() constexpr {
    std::array<uint64_t, 17> p{};
    p[0] = 1ULL;
    for (size_t i = 1; i < p.size(); ++i) {
        p[i] = p[i - 1U] * kFnvPrime;
    }
    return p;
}();

class CanonicalHashBuilder {
  public:
    explicit CanonicalHashBuilder(std::string_view domain) {
        AppendU32(kSm3dlPicaProgramDescriptorSchemaVersion);
        AppendU32(static_cast<uint32_t>(domain.size()));
        AppendBytes(std::as_bytes(std::span(domain)));
    }

    struct PreseededTag {};
    CanonicalHashBuilder(PreseededTag, uint64_t seed) noexcept : mHash(seed) {}

    void AppendU8(uint8_t value) {
        mHash = (mHash ^ value) * kFnvPrime;
    }

    // Hashing N zero bytes in FNV-1a multiplies by kFnvPrime^N mod 2^64.
    void AppendZeroBytes(size_t count) noexcept {
        while (count >= 16U) {
            mHash *= kFnvPrimePowers[16];
            count -= 16U;
        }
        if (count != 0U) {
            mHash *= kFnvPrimePowers[count];
        }
    }

    void AppendBool(bool value) {
        AppendU8(value ? 1U : 0U);
    }

    void AppendU16(uint16_t value) {
        AppendU8(static_cast<uint8_t>(value));
        AppendU8(static_cast<uint8_t>(value >> 8U));
    }

    void AppendU32(uint32_t value) {
        mHash = CanonicalHashDetail::AppendWord(mHash, value);
    }

    void AppendU64(uint64_t value) noexcept {
        if (value == 0U) {
            mHash *= kFnvPrimePowers[8];
            return;
        }
        uint64_t h = mHash;
        h = (h ^ static_cast<uint8_t>(value)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 8U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 16U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 24U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 32U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 40U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 48U)) * kFnvPrime;
        h = (h ^ static_cast<uint8_t>(value >> 56U)) * kFnvPrime;
        mHash = h;
    }

    void AppendS16(int16_t value) {
        AppendU16(std::bit_cast<uint16_t>(value));
    }

    void AppendFloat(float value) {
        AppendU32(std::bit_cast<uint32_t>(value));
    }

    void AppendBytes(std::span<const std::byte> bytes) {
        for (const std::byte byte : bytes) {
            AppendU8(std::to_integer<uint8_t>(byte));
        }
    }

    template <size_t Size>
    void AppendWords(const std::array<uint32_t, Size>& words,
                     size_t count = Size) {
        AppendU32(static_cast<uint32_t>(count));
        for (size_t index = 0; index < count; ++index) {
            AppendU32(words[index]);
        }
    }

    uint64_t Finish() const {
        return mHash == 0U ? 1U : mHash;
    }

    // The fold state, for resuming a hash whose prefix is known.
    uint64_t State() const {
        return mHash;
    }

    void Resume(uint64_t state) {
        mHash = state;
    }

  private:
    uint64_t mHash = kFnvOffset;
};

void AppendShaderProgram(CanonicalHashBuilder& hash,
                         const Sm3dlPicaShaderState& shader) {
    hash.AppendWords(shader.Program.Values(), shader.ProgramWordCount);
    hash.AppendWords(shader.Swizzles.Values(), shader.SwizzleWordCount);
}

uint64_t BuildVertexProgramIdImpl(const Sm3dlPicaDrawPacket& packet,
                                  const Sm3dlPicaDecodedDrawState& state) {
    CanonicalHashBuilder hash("sm3dl.pica.vertex_program");
    AppendShaderProgram(hash, packet.VertexShader);
    hash.AppendBool(state.ShaderInterface.GeometryShaderEnabled);
    if (state.ShaderInterface.GeometryShaderEnabled) {
        AppendShaderProgram(hash, packet.GeometryShaderView());
    }
    hash.AppendU16(state.ShaderInterface.VertexMainOffset);
    hash.AppendU8(state.ShaderInterface.MaximumInputAttribute);
    for (const uint8_t input :
         state.ShaderInterface.InputRegisterByAttribute) {
        hash.AppendU8(input);
    }
    hash.AppendU16(state.ShaderInterface.OutputMask);
    for (uint16_t reg = 0x04FU; reg <= 0x056U; ++reg) {
        hash.AppendU32(packet.Registers[reg]);
    }
    // Shader mode and input-map registers consumed by the decompiler.
    for (const uint16_t reg :
         std::array<uint16_t, 4>{0x229U, 0x2B9U, 0x2BAU, 0x2BDU}) {
        hash.AppendU32(packet.Registers[reg]);
    }
    return hash.Finish();
}

uint64_t BuildFragmentProgramId(const Sm3dlPicaDrawPacket& packet,
                                const Sm3dlPicaDecodedDrawState& state) {
    CanonicalHashBuilder hash("sm3dl.pica.fragment_program");
    hash.AppendU32(packet.Registers[0x080U]);
    hash.AppendBool(state.Texture2UsesCoordinate1);
    for (const auto& texture : state.Textures) {
        hash.AppendBool(texture.Enabled);
        hash.AppendU8(texture.Type);
    }

    // Fragment-lighting, procedural-texture and fog modes alter generated
    // shader control flow. Data tables and colors remain dynamic state.
    hash.AppendU32(packet.Registers[0x08FU]);
    for (uint16_t reg = 0x0A8U; reg <= 0x0AFU; ++reg) {
        hash.AppendU32(packet.Registers[reg]);
    }
    if ((packet.Registers[0x080U] & (1U << 10U)) != 0U) {
        bool shadowProcTexReferenced = false;
        if (Fast::Sm3dl::IsPicaFragmentLightingEnabled(packet.Registers)) {
            const auto& lighting =
                Fast::Sm3dl::DecodePicaFragmentLighting(packet.Registers);
            shadowProcTexReferenced =
                lighting.ShadowFactorEnabled && lighting.ShadowTextureUnit == 3U;
        }
        if (Sm3dlPicaReferencesProceduralTexture(packet) ||
            shadowProcTexReferenced) {
            hash.AppendWords(packet.ProcTexLuts.Noise.Values());
            hash.AppendWords(packet.ProcTexLuts.ColorMap.Values());
            hash.AppendWords(packet.ProcTexLuts.AlphaMap.Values());
            hash.AppendWords(packet.ProcTexLuts.Color.Values());
            hash.AppendWords(packet.ProcTexLuts.ColorDifference.Values());
        }
    }
    hash.AppendU32(packet.Registers[0x0E0U]);
    hash.AppendU32(packet.Registers[0x104U] & 0x00000071U);
    hash.AppendU32(packet.Registers[0x100U] & 3U);

    for (const uint16_t base : kTevStageBases) {
        hash.AppendU32(packet.Registers[base]);
        hash.AppendU32(packet.Registers[base + 1U]);
        hash.AppendU32(packet.Registers[base + 2U]);
        hash.AppendU32(packet.Registers[base + 4U]);
    }

    // This mirrors the structural portion of Azahar's LightConfig: global
    // mode/LUT routing plus each light's feature-enable word. Color,
    // direction, position and LUT samples are uniform data.
    for (const uint16_t reg : std::array<uint16_t, 7>{
             0x1C2U, 0x1C3U, 0x1C4U, 0x1C6U,
             0x1D0U, 0x1D1U, 0x1D2U}) {
        hash.AppendU32(packet.Registers[reg]);
    }
    hash.AppendU32(packet.Registers[0x1D9U]);
    for (uint16_t light = 0; light < 8U; ++light) {
        hash.AppendU32(packet.Registers[0x140U + light * 0x10U + 9U]);
    }
    // Z-buffered depth with scale -1 and offset 0 is left to fixed function by
    // the specialized program (another program than the explicit depth form),
    // as its shader state key records. Only then, so other identities remain.
    if (Sm3dlPicaFragmentDepthIsRasterDepth(state))
        hash.AppendU32(0x5A524153U);
    return hash.Finish();
}

uint64_t BuildRasterStateId(const Sm3dlPicaDrawPacket& packet,
                            const Sm3dlPicaDecodedDrawState& state) {
    constexpr uint64_t kRasterSeed = MakeDomainSeed("sm3dl.pica.raster_state");
    CanonicalHashBuilder hash(CanonicalHashBuilder::PreseededTag{}, kRasterSeed);
    hash.AppendU8(static_cast<uint8_t>(state.Topology));
    hash.AppendU8(static_cast<uint8_t>(state.CullMode));
    hash.AppendU8(state.VertexInput.AttributeCount);
    size_t zeroRun = 0U;
    for (const auto& attribute : state.VertexInput.Attributes) {
        const uint8_t fmt = static_cast<uint8_t>(attribute.Format);
        const uint8_t cnt = attribute.ComponentCount;
        const uint8_t def = attribute.Default ? 1U : 0U;
        if ((fmt | cnt | def) == 0U) {
            zeroRun += 3U;
        } else {
            if (zeroRun != 0U) {
                hash.AppendZeroBytes(zeroRun);
                zeroRun = 0U;
            }
            hash.AppendU8(fmt);
            hash.AppendU8(cnt);
            hash.AppendU8(def);
        }
    }
    static_assert(offsetof(Sm3dlPicaVertexLoaderState, ComponentCount) ==
                  offsetof(Sm3dlPicaVertexLoaderState, ByteStride) + 1U);
    static_assert(offsetof(Sm3dlPicaVertexLoaderState, Components) ==
                  offsetof(Sm3dlPicaVertexLoaderState, ByteStride) + 2U);
    for (const auto& loader : state.VertexInput.Loaders) {
        uint64_t lo = 0U;
        uint64_t hi = 0U;
        std::memcpy(&lo, &loader.ByteStride, 8U);
        std::memcpy(&hi, &loader.ByteStride + 6U, 8U);
        hi >>= 16U;
        if ((lo | hi) == 0U) {
            zeroRun += 14U;
            continue;
        }
        if (zeroRun != 0U) {
            hash.AppendZeroBytes(zeroRun);
            zeroRun = 0U;
        }
        hash.AppendU8(loader.ByteStride);
        hash.AppendU8(loader.ComponentCount);
        if (((lo >> 16U) | hi) == 0U) {
            zeroRun += 12U;
        } else {
            const size_t active = std::min<size_t>(loader.ComponentCount, 12U);
            for (size_t c = 0; c < active; ++c) {
                hash.AppendU8(loader.Components[c]);
            }
            const size_t tail = 12U - active;
            if (tail != 0U) {
                uint8_t tailOr = 0U;
                for (size_t c = active; c < 12U; ++c) {
                    tailOr |= loader.Components[c];
                }
                if (tailOr == 0U) {
                    zeroRun += tail;
                } else {
                    for (size_t c = active; c < 12U; ++c) {
                        hash.AppendU8(loader.Components[c]);
                    }
                }
            }
        }
    }
    if (zeroRun != 0U) {
        hash.AppendZeroBytes(zeroRun);
    }
    hash.AppendBool(state.VertexInput.Indexed);
    hash.AppendBool(state.VertexInput.IndicesAre16Bit);
    hash.AppendU8(state.Framebuffer.ColorFormat);
    hash.AppendU8(state.Framebuffer.DepthFormat);
    hash.AppendBool(state.Framebuffer.Flipped);
    hash.AppendBool(state.Framebuffer.ColorWriteEnabled);
    hash.AppendBool(state.Framebuffer.DepthStencilWriteEnabled);
    hash.AppendU8(static_cast<uint8_t>(state.Scissor.Mode));
    hash.AppendU8(state.OutputMerger.FragmentOperationMode);
    hash.AppendU8(state.OutputMerger.ColorWriteMask);
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.LogicOperation));
    hash.AppendBool(state.OutputMerger.Depth.TestEnabled);
    hash.AppendBool(state.OutputMerger.Depth.WriteEnabled);
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Depth.Compare));
    hash.AppendBool(state.OutputMerger.Stencil.Enabled);
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Compare));
    hash.AppendU8(state.OutputMerger.Stencil.CompareMask);
    hash.AppendU8(state.OutputMerger.Stencil.WriteMask);
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Fail));
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.DepthFail));
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Pass));
    hash.AppendBool(state.OutputMerger.Blend.Enabled);
    hash.AppendU8(
        static_cast<uint8_t>(state.OutputMerger.Blend.ColorEquation));
    hash.AppendU8(
        static_cast<uint8_t>(state.OutputMerger.Blend.AlphaEquation));
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Blend.SourceColor));
    hash.AppendU8(
        static_cast<uint8_t>(state.OutputMerger.Blend.DestinationColor));
    hash.AppendU8(static_cast<uint8_t>(state.OutputMerger.Blend.SourceAlpha));
    hash.AppendU8(
        static_cast<uint8_t>(state.OutputMerger.Blend.DestinationAlpha));
    for (const auto& texture : state.Textures) {
        hash.AppendU8(texture.WrapS);
        hash.AppendU8(texture.WrapT);
        hash.AppendBool(texture.MinLinear);
        hash.AppendBool(texture.MagLinear);
    }
    // Preserve raw output-merger encodings as a collision guard while the
    // decoded contract grows to cover remaining PICA modes.
    const uint32_t* const page8 = packet.Registers.PageData(0x100U >> 5U);
    for (size_t reg = 0U; reg < 8U; ++reg) {
        const uint32_t word = page8[reg];
        if (word == 0U) {
            hash.AppendZeroBytes(4U);
        } else {
            hash.AppendU32(word);
        }
    }
    return hash.Finish();
}

uint64_t BuildPipelineId(uint64_t vertexProgramId,
                         uint64_t fragmentProgramId,
                         uint64_t rasterStateId) {
    constexpr uint64_t kPipelineSeed = MakeDomainSeed("sm3dl.pica.pipeline");
    CanonicalHashBuilder hash(CanonicalHashBuilder::PreseededTag{}, kPipelineSeed);
    hash.AppendU64(vertexProgramId);
    hash.AppendU64(fragmentProgramId);
    hash.AppendU64(rasterStateId);
    return hash.Finish();
}

uint64_t BuildDynamicStateId(const Sm3dlPicaDrawPacket& packet,
                             const Sm3dlPicaDecodedDrawState& state) {
    CanonicalHashBuilder hash("sm3dl.pica.dynamic_state");
    hash.AppendU32(state.VertexInput.PhysicalBaseAddress);
    hash.AppendU32(state.VertexInput.IndexPhysicalAddress);
    hash.AppendU32(state.VertexInput.VertexCount);
    hash.AppendU32(state.VertexInput.VertexOffset);
    for (const auto& loader : state.VertexInput.Loaders) {
        hash.AppendU32(loader.DataOffset);
        hash.AppendU32(loader.PhysicalAddress);
    }
    for (const auto& texture : state.Textures) {
        hash.AppendU32(texture.PhysicalAddress);
        hash.AppendU16(texture.Width);
        hash.AppendU16(texture.Height);
        hash.AppendU8(texture.Format);
    }
    hash.AppendU32(state.Framebuffer.ColorPhysicalAddress);
    hash.AppendU32(state.Framebuffer.DepthPhysicalAddress);
    hash.AppendU16(state.Framebuffer.Width);
    hash.AppendU16(state.Framebuffer.Height);
    hash.AppendFloat(state.Viewport.HalfWidth);
    hash.AppendFloat(state.Viewport.HalfHeight);
    hash.AppendFloat(state.Viewport.DepthRange);
    hash.AppendFloat(state.Viewport.NearPlane);
    hash.AppendS16(state.Viewport.CornerX);
    hash.AppendS16(state.Viewport.CornerY);
    hash.AppendBool(state.Viewport.ZBuffering);
    hash.AppendU16(state.Scissor.X1);
    hash.AppendU16(state.Scissor.Y1);
    hash.AppendU16(state.Scissor.X2);
    hash.AppendU16(state.Scissor.Y2);
    hash.AppendU8(state.OutputMerger.Stencil.Reference);
    for (const float component : state.OutputMerger.Blend.ConstantColor) {
        hash.AppendFloat(component);
    }

    for (const bool value : packet.VertexShader.BooleanUniforms) {
        hash.AppendBool(value);
    }
    for (const auto& row : packet.VertexShader.IntegerUniforms) {
        for (const uint8_t value : row) {
            hash.AppendU8(value);
        }
    }
    for (const auto& row : packet.VertexShader.FloatUniforms) {
        for (const float value : row) {
            hash.AppendFloat(value);
        }
    }
    for (const auto& attribute : packet.DefaultAttributes) {
        for (const float value : attribute) {
            hash.AppendFloat(value);
        }
    }
    for (const uint16_t base : kTevStageBases) {
        hash.AppendU32(packet.Registers[base + 3U]);
    }
    hash.AppendU32(packet.Registers[0x0E1U]);
    hash.AppendU32(packet.Registers[0x0FDU]);
    hash.AppendU32(packet.Registers[0x08BU]);
    hash.AppendU32(packet.Registers[0x130U]);
    hash.AppendWords(packet.FogLut.Values());

    // Lighting values and lookup-table data are uniforms. Hash the complete
    // native ranges so traces detect missing state before every field has a
    // typed representation in the renderer contract.
    for (uint16_t reg = 0x140U; reg <= 0x1D9U; ++reg) {
        hash.AppendU32(packet.Registers[reg]);
    }
    if (packet.LightingLuts != nullptr &&
        packet.LightingLuts->ContentHashAvailable) {
        hash.AppendU64(packet.LightingLuts->ContentHash);
    }
    return hash.Finish();
}

// Hashing the 3 KB register file byte by byte is a serial chain on every
// draw, while consecutive draws change few registers. FNV-1a is a left fold,
// so the state after a prefix depends only on that prefix: keep the previous
// file with the fold state at every block boundary and resume from the first
// block that changed. The result equals hashing the whole file. The cache is
// per thread, so concurrent callers never share it.
uint64_t HashRegisterFile(const Sm3dlPicaRegisterFile& words) {
    constexpr size_t kBlockWords = Sm3dlPicaRegisterFile::PageElements;
    constexpr size_t kBlocks = Sm3dlPicaRegisterFile::PageCount;
    static_assert(kBlockWords == 32U);
    static_assert(kBlocks * kBlockWords == kSm3dlPicaRegisterWords);
    struct Cache {
        bool Valid = false;
        std::array<uint64_t, kBlocks> PageIds{};
        std::array<uint32_t, kSm3dlPicaRegisterWords> Words{};
        // States[b] is the fold state before block b; States[kBlocks] is final.
        std::array<uint64_t, kBlocks + 1U> States{};
    };
    thread_local Cache cache;

    size_t first = 0U;
    if (cache.Valid) {
        first = kBlocks;
        for (size_t block = 0; block < kBlocks; ++block) {
            const uint64_t pageId = words.PageIdentity(block);
            if (pageId != Fast::Renderer3ds::PicaPagedRegisterView::UncacheablePageIdentity &&
                cache.PageIds[block] == pageId) {
                continue;
            }
            if (std::memcmp(words.PageData(block),
                            cache.Words.data() + block * kBlockWords,
                            kBlockWords * sizeof(uint32_t)) != 0) {
                first = block;
                break;
            }
            cache.PageIds[block] = pageId;
        }
    } else {
        CanonicalHashBuilder prefix("sm3dl.pica.register_file");
        prefix.AppendU32(static_cast<uint32_t>(kSm3dlPicaRegisterWords));
        cache.States[0] = prefix.State();
        cache.PageIds.fill(
            Fast::Renderer3ds::PicaPagedRegisterView::UncacheablePageIdentity);
        cache.Valid = true;
    }
    uint64_t state = cache.States[first];
    for (size_t block = first; block < kBlocks; ++block) {
        const uint32_t* pageWords = words.PageData(block);
        for (size_t i = 0; i < kBlockWords; ++i) {
            state = CanonicalHashDetail::AppendWord(state, pageWords[i]);
        }
        cache.States[block + 1U] = state;
        std::memcpy(cache.Words.data() + block * kBlockWords, pageWords,
                    kBlockWords * sizeof(uint32_t));
        cache.PageIds[block] = words.PageIdentity(block);
    }
    return cache.States[kBlocks];
}

uint64_t BuildFullRegisterStateId(const Sm3dlPicaDrawPacket& packet) {
    CanonicalHashBuilder hash("sm3dl.pica.register_file");
    hash.Resume(HashRegisterFile(packet.Registers));
    if (packet.LightingLuts != nullptr &&
        packet.LightingLuts->ContentHashAvailable) {
        hash.AppendU64(packet.LightingLuts->ContentHash);
    }
    return hash.Finish();
}

} // namespace

uint64_t HashSm3dlPicaCanonicalBytes(std::span<const uint8_t> bytes) {
    const uint64_t hash = CanonicalHashDetail::AppendBytes(kFnvOffset, bytes);
    return hash == 0U ? 1U : hash;
}

std::string FormatSm3dlPicaCanonicalId(uint64_t id) {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::setw(16) << std::setfill('0') << id;
    return stream.str();
}

Sm3dlPicaFragmentFeatureSet AnalyzeSm3dlPicaFragmentFeatures(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state) {
    Sm3dlPicaFragmentFeatureSet result;
    result.SurfaceColorResponse = Fast::Renderer3ds::DecodePicaSurfaceColorResponse(packet.Registers);
    result.FragmentLightingEnabled = Sm3dlPicaFragmentLightingEnabled(packet);
    result.FragmentLighting =
        BuildSm3dlPicaFragmentLightingLayout(packet);
    result.ProceduralTextureEnabled =
        (packet.Registers[0x080U] & (1U << 10U)) != 0U;
    result.FogMode = static_cast<uint8_t>(packet.Registers[0x0E0U] & 7U);
    result.FogEnabled = result.FogMode == 5U;
    result.FogFlip =
        result.FogEnabled &&
        (packet.Registers[0x0E0U] & (1U << 16U)) != 0U;
    result.GasEnabled = result.FogMode == 7U;
    result.Texture0Type = state.Textures[0].Type;
    for (size_t texture = 0; texture < state.Textures.size(); ++texture) {
        if (state.Textures[texture].Enabled) {
            result.EnabledTextureMask |= static_cast<uint8_t>(1U << texture);
        }
    }

    if (result.FragmentLightingEnabled) {
        const auto& lighting =
            Fast::Sm3dl::DecodePicaFragmentLighting(packet.Registers);
        if (lighting.BumpMode != Fast::Sm3dl::PicaLightingBumpMode::None &&
            lighting.BumpTextureUnit < state.Textures.size()) {
            result.ReferencedTextureMask |= static_cast<uint8_t>(
                1U << lighting.BumpTextureUnit);
        }
        if (lighting.ShadowFactorEnabled) {
            result.ReferencedTextureMask |= static_cast<uint8_t>(
                1U << lighting.ShadowTextureUnit);
        }
    }

    bool tevEncodingSupported = true;
    for (const uint16_t base : kTevStageBases) {
        const uint32_t sources = packet.Registers[base];
        const uint32_t modifiers = packet.Registers[base + 1U];
        const uint32_t operations = packet.Registers[base + 2U];
        for (size_t input = 0; input < 3U; ++input) {
            const uint8_t colorSource = static_cast<uint8_t>(
                (sources >> (input * 4U)) & 0xFU);
            const uint8_t alphaSource = static_cast<uint8_t>(
                (sources >> (16U + input * 4U)) & 0xFU);
            for (const uint8_t source : {colorSource, alphaSource}) {
                tevEncodingSupported &= IsSupportedTevSource(source);
                if (source >= 0x3U && source <= 0x6U) {
                    result.ReferencedTextureMask |=
                        static_cast<uint8_t>(1U << (source - 0x3U));
                }
            }
            tevEncodingSupported &= IsSupportedColorModifier(
                static_cast<uint8_t>((modifiers >> (input * 4U)) & 0xFU));
        }
        const uint8_t colorOperation =
            static_cast<uint8_t>(operations & 0xFU);
        const uint8_t alphaOperation =
            static_cast<uint8_t>((operations >> 16U) & 0xFU);
        tevEncodingSupported &= colorOperation <= 9U;
        tevEncodingSupported &=
            alphaOperation <= 5U || alphaOperation == 8U ||
            alphaOperation == 9U || colorOperation == 7U;
    }
    result.ProceduralTextureReferenced =
        (result.ReferencedTextureMask & (1U << 3U)) != 0U;

    if (result.FragmentLightingEnabled &&
        !Sm3dlPicaFragmentLightingConfigurationSupported(packet)) {
        result.UnsupportedFeatureMask |= FeatureBit(
            Sm3dlPicaFragmentUnsupportedFeature::FragmentLighting);
    }
    if (result.ProceduralTextureReferenced &&
        result.ProceduralTextureEnabled &&
        !Sm3dlPicaProceduralTextureConfigurationSupported(packet)) {
        result.UnsupportedFeatureMask |= FeatureBit(
            Sm3dlPicaFragmentUnsupportedFeature::ProceduralTexture);
    }
    if ((result.ReferencedTextureMask & 1U) != 0U &&
        state.Textures[0].Enabled) {
        switch (result.Texture0Type) {
        case 0U:
        case 2U:
        case 3U:
        case 5U:
            break;
        case 1U:
            result.UnsupportedFeatureMask |= FeatureBit(
                Sm3dlPicaFragmentUnsupportedFeature::TextureCube);
            break;
        case 4U:
            result.UnsupportedFeatureMask |= FeatureBit(
                Sm3dlPicaFragmentUnsupportedFeature::ShadowCube);
            break;
        default:
            result.UnsupportedFeatureMask |= FeatureBit(
                Sm3dlPicaFragmentUnsupportedFeature::TevEncoding);
            break;
        }
    }
    if (result.GasEnabled) {
        result.UnsupportedFeatureMask |=
            FeatureBit(Sm3dlPicaFragmentUnsupportedFeature::Gas);
    } else if (result.FogMode != 0U && !result.FogEnabled) {
        result.UnsupportedFeatureMask |= FeatureBit(
            Sm3dlPicaFragmentUnsupportedFeature::InvalidFogMode);
    }
    if (!tevEncodingSupported) {
        result.UnsupportedFeatureMask |= FeatureBit(
            Sm3dlPicaFragmentUnsupportedFeature::TevEncoding);
    }
    return result;
}

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state) {
    return BuildSm3dlPicaCanonicalDrawIdentity(
        packet, state, BuildVertexProgramIdImpl(packet, state));
}

uint64_t BuildSm3dlPicaCanonicalVertexProgramId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state) {
    return BuildVertexProgramIdImpl(packet, state);
}

uint64_t BuildSm3dlPicaCanonicalFragmentProgramId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state) {
    return BuildFragmentProgramId(packet, state);
}

uint64_t BuildSm3dlPicaCanonicalRasterStateId(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state) {
    return BuildRasterStateId(packet, state);
}

uint64_t BuildSm3dlPicaCanonicalPipelineId(
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId,
    uint64_t rasterStateId) noexcept {
    return BuildPipelineId(vertexProgramId, fragmentProgramId, rasterStateId);
}

namespace {
std::atomic<bool> gCanonicalStateIdsEnabled{true};
} // namespace

void SetSm3dlPicaCanonicalStateIdsEnabled(bool enabled) noexcept {
    gCanonicalStateIdsEnabled.store(enabled, std::memory_order_relaxed);
}

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId) {
    return BuildSm3dlPicaCanonicalDrawIdentity(
        packet, state, vertexProgramId, BuildFragmentProgramId(packet, state));
}

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId) {
    const uint64_t rasterStateId = BuildRasterStateId(packet, state);
    return BuildSm3dlPicaCanonicalDrawIdentity(
        packet, state, vertexProgramId, fragmentProgramId, rasterStateId,
        BuildPipelineId(vertexProgramId, fragmentProgramId, rasterStateId));
}

Sm3dlPicaCanonicalDrawIdentity BuildSm3dlPicaCanonicalDrawIdentity(
    const Sm3dlPicaDrawPacket& packet,
    const Sm3dlPicaDecodedDrawState& state,
    uint64_t vertexProgramId,
    uint64_t fragmentProgramId,
    uint64_t rasterStateId,
    uint64_t pipelineId) {
    const bool stateIds =
        gCanonicalStateIdsEnabled.load(std::memory_order_relaxed);
    Sm3dlPicaCanonicalDrawIdentity result;
    result.SchemaVersion = kSm3dlPicaProgramDescriptorSchemaVersion;
    result.VertexProgramId = vertexProgramId;
    result.FragmentProgramId = fragmentProgramId;
    result.RasterStateId = rasterStateId;
    result.PipelineId = pipelineId;
    result.DynamicStateId = stateIds ? BuildDynamicStateId(packet, state) : 0U;
    result.FullRegisterStateId = stateIds ? BuildFullRegisterStateId(packet) : 0U;
    return result;
}

} // namespace Sm3dlNativeGame
