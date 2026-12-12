#include "sm3dl_native_pica_fragment_shader_gen.h"
#include "sm3dl_native_pica_program_descriptor.h"
#include "sm3dl_native_pica_canonical_hash.h"
#include "fast/sm3dl/pica_fragment_lighting.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
#include <shaderc/shaderc.hpp>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "sm3dl_native_pica_program_descriptor_tests: " << message
                  << '\n';
        std::exit(1);
    }
}

#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
void RequireFragmentShaderCompiles(const std::string& source) {
    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan,
                                 shaderc_env_version_vulkan_1_1);
    const auto result = compiler.CompileGlslToSpv(
        source, shaderc_fragment_shader, "native_pica_lighting.frag", options);
    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        std::cerr << "native PICA lighting shader did not compile: "
                  << result.GetErrorMessage() << '\n';
        std::exit(1);
    }
}
#endif

// The specialized program runs the parametric lighting text with its decoded
// program as a constant: returns that program when the source carries it.
std::optional<Fast::Renderer3ds::PicaLightingProgram> ConstantLightingProgram(
    const std::string& source, const Sm3dlNativeGame::Sm3dlPicaDrawPacket& packet) {
    const auto program = Fast::Sm3dl::BuildPicaLightingProgram(
        Fast::Sm3dl::DecodePicaFragmentLighting(packet.Registers));
    std::string control = "const PicaLightingProgram pica_lighting_constant_program = "
                          "PicaLightingProgram(uvec4(";
    for (size_t i = 0; i < program.Control.size(); ++i)
        control += std::to_string(program.Control[i]) + (i + 1 < program.Control.size() ? "u, " : "u)");
    if (source.find(control) == std::string::npos) return std::nullopt;
    return program;
}

Sm3dlNativeGame::Sm3dlPicaDrawPacket MakePacket() {
    Sm3dlNativeGame::Sm3dlPicaDrawPacket packet;
    packet.VertexShader.ProgramWordCount = 2;
    packet.VertexShader.Program[0] = 0x12345678U;
    packet.VertexShader.Program[1] = 0x9ABCDEF0U;
    packet.VertexShader.SwizzleWordCount = 1;
    packet.VertexShader.Swizzles[0] = 0x10203040U;
    packet.Registers[0x04FU] = 1U;
    packet.Registers[0x050U] = 0x03020100U;
    packet.Registers[0x080U] = 1U;
    packet.Registers[0x0C0U] = 0x00000F03U;
    packet.Registers[0x0C1U] = 0U;
    packet.Registers[0x0C2U] = 0U;
    packet.Registers[0x0C3U] = 0xFFFFFFFFU;
    packet.Registers[0x0C4U] = 0U;
    packet.Registers[0x103U] = 0x00000F01U;
    packet.Registers[0x104U] = 0x00000031U;
    packet.Registers[0x116U] = 0U;
    packet.Registers[0x117U] = 0U;
    return packet;
}

Sm3dlNativeGame::Sm3dlPicaDecodedDrawState MakeState() {
    Sm3dlNativeGame::Sm3dlPicaDecodedDrawState state;
    state.ShaderInterface.VertexMainOffset = 0U;
    state.ShaderInterface.MaximumInputAttribute = 0U;
    state.ShaderInterface.OutputMask = 1U;
    state.VertexInput.AttributeCount = 1U;
    state.VertexInput.Attributes[0].Default = false;
    state.VertexInput.Attributes[0].Format =
        Sm3dlNativeGame::Sm3dlPicaVertexFormat::Float;
    state.VertexInput.Attributes[0].ComponentCount = 3U;
    state.VertexInput.Loaders[0].ByteStride = 12U;
    state.VertexInput.Loaders[0].ComponentCount = 1U;
    state.VertexInput.Loaders[0].Components[0] = 0U;
    state.VertexInput.VertexCount = 3U;
    state.Framebuffer.Width = 240U;
    state.Framebuffer.Height = 400U;
    state.Framebuffer.ColorFormat = 0U;
    state.Framebuffer.DepthFormat = 0U;
    state.OutputMerger.ColorWriteMask = 0x0FU;
    return state;
}

void TestCanonicalHashZeroRuns() {
    using namespace Sm3dlNativeGame;
    uint32_t random = 0x12345678U;
    const auto next = [&] {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    };
    constexpr size_t wordCases = 1U << 20U;
    for (size_t i = 0; i < wordCases; ++i) {
        const uint64_t high = next();
        const uint64_t initial = (high << 32U) | next();
        const uint32_t word = i % 4 == 0 ? 0 : next();
        uint64_t reference = initial;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            reference = (reference ^ static_cast<uint8_t>(word >> shift)) * 1099511628211ULL;
        }
        Require(CanonicalHashDetail::AppendWord(initial, word) == reference,
                "canonical word hash differs from original bytewise algorithm");
    }
    size_t byteCases = 0;
    for (size_t pattern = 0; pattern < 3; ++pattern) {
        std::array<uint8_t, 8200> bytes{};
        for (size_t i = 0; i < bytes.size(); ++i) {
            const uint32_t value = next();
            if (pattern == 0 || (pattern == 1 && i % 64 < 8)) {
                bytes[i] = static_cast<uint8_t>(value);
            }
        }
        for (size_t alignment = 0; alignment < 8; ++alignment) {
            for (size_t size = 0; size <= 8192; size += size < 80 ? 1 : 31) {
                const auto view = std::span(bytes).subspan(alignment, size);
                uint64_t reference = 1469598103934665603ULL;
                for (const uint8_t byte : view) {
                    reference = (reference ^ byte) * 1099511628211ULL;
                }
                if (reference == 0) reference = 1;
                Require(HashSm3dlPicaCanonicalBytes(view) == reference,
                        "canonical byte hash differs from original bytewise algorithm");
                ++byteCases;
            }
        }
    }
    std::cout << "canonical hash: " << wordCases << " word and " << byteCases
              << " byte-stream differential cases passed\n";
}

// The register-file ID resumes from the previous draw's fold state. Every
// value must still equal a bytewise FNV-1a of the whole file, whatever
// changed in between.
void TestIncrementalRegisterFileHash() {
    using namespace Sm3dlNativeGame;
    const auto reference = [](const Sm3dlPicaDrawPacket& packet) {
        uint64_t hash = 1469598103934665603ULL;
        const auto appendByte = [&](uint8_t byte) {
            hash = (hash ^ byte) * 1099511628211ULL;
        };
        const auto appendWord = [&](uint32_t word) {
            for (unsigned shift = 0; shift < 32U; shift += 8U) {
                appendByte(static_cast<uint8_t>(word >> shift));
            }
        };
        constexpr std::string_view domain = "sm3dl.pica.register_file";
        appendWord(kSm3dlPicaProgramDescriptorSchemaVersion);
        appendWord(static_cast<uint32_t>(domain.size()));
        for (const char c : domain) appendByte(static_cast<uint8_t>(c));
        appendWord(static_cast<uint32_t>(packet.Registers.size()));
        for (const uint32_t word : packet.Registers) appendWord(word);
        return hash == 0U ? 1U : hash;
    };
    uint32_t random = 0x9E3779B9U;
    const auto next = [&] {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    };
    auto packet = MakePacket();
    const auto state = MakeState();
    const auto original = packet.Registers;
    for (int draw = 0; draw < 3000; ++draw) {
        switch (next() % 6U) {
        case 0:
            break;  // unchanged file
        case 1:
            packet.Registers[0] ^= next() | 1U;  // first block
            break;
        case 2:
            packet.Registers.back() = next();  // last block
            break;
        case 3:
            packet.Registers = original;  // back to a state seen before
            break;
        default:
            for (uint32_t n = next() % 4U; n != 0U; --n) {
                packet.Registers[next() % packet.Registers.size()] =
                    next() % 3U == 0U ? 0U : next();
            }
            break;
        }
        Require(BuildSm3dlPicaCanonicalDrawIdentity(packet, state)
                        .FullRegisterStateId == reference(packet),
                "incremental register-file ID differs from a full bytewise hash");
    }
    std::cout << "register-file ID: 3000 incremental draws match full hashes\n";
}

void TestRasterAndPipelineIdDifferential() {
    using namespace Sm3dlNativeGame;
    const auto refRaster = [](const Sm3dlPicaDrawPacket& packet,
                              const Sm3dlPicaDecodedDrawState& state) {
        uint64_t hash = 1469598103934665603ULL;
        const auto appendU8 = [&](uint8_t byte) {
            hash = (hash ^ byte) * 1099511628211ULL;
        };
        const auto appendBool = [&](bool value) {
            appendU8(value ? 1U : 0U);
        };
        const auto appendU32 = [&](uint32_t word) {
            for (unsigned shift = 0; shift < 32U; shift += 8U) {
                appendU8(static_cast<uint8_t>(word >> shift));
            }
        };
        constexpr std::string_view domain = "sm3dl.pica.raster_state";
        appendU32(kSm3dlPicaProgramDescriptorSchemaVersion);
        appendU32(static_cast<uint32_t>(domain.size()));
        for (const char c : domain) appendU8(static_cast<uint8_t>(c));
        appendU8(static_cast<uint8_t>(state.Topology));
        appendU8(static_cast<uint8_t>(state.CullMode));
        appendU8(state.VertexInput.AttributeCount);
        for (const auto& attr : state.VertexInput.Attributes) {
            appendU8(static_cast<uint8_t>(attr.Format));
            appendU8(attr.ComponentCount);
            appendBool(attr.Default);
        }
        for (const auto& loader : state.VertexInput.Loaders) {
            appendU8(loader.ByteStride);
            appendU8(loader.ComponentCount);
            for (const uint8_t comp : loader.Components) appendU8(comp);
        }
        appendBool(state.VertexInput.Indexed);
        appendBool(state.VertexInput.IndicesAre16Bit);
        appendU8(state.Framebuffer.ColorFormat);
        appendU8(state.Framebuffer.DepthFormat);
        appendBool(state.Framebuffer.Flipped);
        appendBool(state.Framebuffer.ColorWriteEnabled);
        appendBool(state.Framebuffer.DepthStencilWriteEnabled);
        appendU8(static_cast<uint8_t>(state.Scissor.Mode));
        appendU8(state.OutputMerger.FragmentOperationMode);
        appendU8(state.OutputMerger.ColorWriteMask);
        appendU8(static_cast<uint8_t>(state.OutputMerger.LogicOperation));
        appendBool(state.OutputMerger.Depth.TestEnabled);
        appendBool(state.OutputMerger.Depth.WriteEnabled);
        appendU8(static_cast<uint8_t>(state.OutputMerger.Depth.Compare));
        appendBool(state.OutputMerger.Stencil.Enabled);
        appendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Compare));
        appendU8(state.OutputMerger.Stencil.CompareMask);
        appendU8(state.OutputMerger.Stencil.WriteMask);
        appendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Fail));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.DepthFail));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Stencil.Pass));
        appendBool(state.OutputMerger.Blend.Enabled);
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.ColorEquation));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.AlphaEquation));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.SourceColor));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.DestinationColor));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.SourceAlpha));
        appendU8(static_cast<uint8_t>(state.OutputMerger.Blend.DestinationAlpha));
        for (const auto& texture : state.Textures) {
            appendU8(texture.WrapS);
            appendU8(texture.WrapT);
            appendBool(texture.MinLinear);
            appendBool(texture.MagLinear);
        }
        for (uint16_t reg = 0x100U; reg <= 0x107U; ++reg) {
            appendU32(packet.Registers[reg]);
        }
        return hash == 0U ? 1U : hash;
    };
    const auto refPipeline = [](uint64_t vId, uint64_t fId, uint64_t rId) {
        uint64_t hash = 1469598103934665603ULL;
        const auto appendU8 = [&](uint8_t byte) {
            hash = (hash ^ byte) * 1099511628211ULL;
        };
        const auto appendU32 = [&](uint32_t word) {
            for (unsigned shift = 0; shift < 32U; shift += 8U) {
                appendU8(static_cast<uint8_t>(word >> shift));
            }
        };
        const auto appendU64 = [&](uint64_t word) {
            for (unsigned shift = 0; shift < 64U; shift += 8U) {
                appendU8(static_cast<uint8_t>(word >> shift));
            }
        };
        constexpr std::string_view domain = "sm3dl.pica.pipeline";
        appendU32(kSm3dlPicaProgramDescriptorSchemaVersion);
        appendU32(static_cast<uint32_t>(domain.size()));
        for (const char c : domain) appendU8(static_cast<uint8_t>(c));
        appendU64(vId);
        appendU64(fId);
        appendU64(rId);
        return hash == 0U ? 1U : hash;
    };

    uint64_t rng = 0xD1B54A32D192ED03ULL;
    const auto next64 = [&]() -> uint64_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return rng * 0x2545F4914F6CDD1DULL;
    };
    for (int i = 0; i < 512; ++i) {
        Sm3dlPicaDrawPacket packet;
        Sm3dlPicaDecodedDrawState state;
        state.VertexInput.AttributeCount = static_cast<uint8_t>(next64() % 17U);
        for (size_t a = 0; a < state.VertexInput.Attributes.size(); ++a) {
            if ((next64() & 3U) != 0U) {
                state.VertexInput.Attributes[a].Format =
                    static_cast<Sm3dlPicaVertexFormat>(next64() % 4U);
                state.VertexInput.Attributes[a].ComponentCount =
                    static_cast<uint8_t>(next64() % 5U);
                state.VertexInput.Attributes[a].Default = (next64() & 1U) != 0U;
            }
        }
        for (size_t l = 0; l < state.VertexInput.Loaders.size(); ++l) {
            auto& loader = state.VertexInput.Loaders[l];
            const uint64_t kind = next64() % 5U;
            if (kind == 0U) {
                // all zero
            } else if (kind == 1U) {
                // non-zero stride, all-zero components
                loader.ByteStride = static_cast<uint8_t>(1U + (next64() % 64U));
            } else if (kind == 2U) {
                // active prefix non-zero, zero tail
                loader.ByteStride = 32U;
                loader.ComponentCount = static_cast<uint8_t>(1U + (next64() % 6U));
                for (size_t c = 0; c < loader.ComponentCount; ++c) {
                    loader.Components[c] = static_cast<uint8_t>(next64() % 16U);
                }
            } else if (kind == 3U) {
                // zero active count, non-zero tail component (edge case!)
                loader.ByteStride = 16U;
                loader.ComponentCount = static_cast<uint8_t>(next64() % 6U);
                loader.Components[11] = static_cast<uint8_t>(1U + (next64() % 15U));
            } else {
                // non-zero ByteStride/ComponentCount=0 but non-zero middle component
                loader.Components[next64() % 12U] = static_cast<uint8_t>(1U + (next64() % 15U));
            }
        }
        for (uint16_t reg = 0x100U; reg <= 0x107U; ++reg) {
            if ((next64() & 1U) != 0U) {
                packet.Registers[reg] = static_cast<uint32_t>(next64());
            }
        }
        const uint64_t gotRaster = BuildSm3dlPicaCanonicalRasterStateId(packet, state);
        const uint64_t wantRaster = refRaster(packet, state);
        Require(gotRaster == wantRaster,
                "BuildSm3dlPicaCanonicalRasterStateId diverged from bytewise FNV-1a");
        const uint64_t vId = (i & 3) == 0 ? 0ULL : next64();
        const uint64_t fId = (i & 7) == 0 ? 0ULL : next64();
        const uint64_t rId = (i & 15) == 0 ? 0ULL : gotRaster;
        Require(BuildSm3dlPicaCanonicalPipelineId(vId, fId, rId) ==
                    refPipeline(vId, fId, rId),
                "BuildSm3dlPicaCanonicalPipelineId diverged from bytewise FNV-1a");
    }
}

} // namespace

int main() {
    using namespace Sm3dlNativeGame;
    TestCanonicalHashZeroRuns();
    TestIncrementalRegisterFileHash();
    TestRasterAndPipelineIdDifferential();
    auto packet = MakePacket();
    auto state = MakeState();
    const auto baseline = BuildSm3dlPicaCanonicalDrawIdentity(packet, state);
    const auto baselineFeatures =
        AnalyzeSm3dlPicaFragmentFeatures(packet, state);
    Require(baselineFeatures.FullySupported(),
            "baseline fragment feature classification is unsupported");
    Require(baseline == BuildSm3dlPicaCanonicalDrawIdentity(packet, state),
            "identity is not deterministic");
    Require(baseline.VertexProgramId != 0U &&
                baseline.FragmentProgramId != 0U &&
                baseline.RasterStateId != 0U &&
                baseline.PipelineId != 0U && baseline.DynamicStateId != 0U &&
                baseline.FullRegisterStateId != 0U,
            "zero identity escaped the unavailable sentinel");
    // OpenGL and deko3d turn the two per-draw state ids off; the program
    // and pipeline ids must not change with them.
    SetSm3dlPicaCanonicalStateIdsEnabled(false);
    const auto withoutStateIds =
        BuildSm3dlPicaCanonicalDrawIdentity(packet, state);
    SetSm3dlPicaCanonicalStateIdsEnabled(true);
    Require(withoutStateIds.DynamicStateId == 0U &&
                withoutStateIds.FullRegisterStateId == 0U &&
                withoutStateIds.VertexProgramId == baseline.VertexProgramId &&
                withoutStateIds.FragmentProgramId ==
                    baseline.FragmentProgramId &&
                withoutStateIds.RasterStateId == baseline.RasterStateId &&
                withoutStateIds.PipelineId == baseline.PipelineId &&
                BuildSm3dlPicaCanonicalDrawIdentity(packet, state) == baseline,
            "turning the per-draw state ids off changed another id");

    auto uniformPacket = packet;
    uniformPacket.VertexShader.FloatUniforms[4][2] = 3.5F;
    const auto uniform =
        BuildSm3dlPicaCanonicalDrawIdentity(uniformPacket, state);
    Require(uniform.VertexProgramId == baseline.VertexProgramId &&
                uniform.FragmentProgramId == baseline.FragmentProgramId &&
                uniform.RasterStateId == baseline.RasterStateId &&
                uniform.PipelineId == baseline.PipelineId,
            "uniform data changed a structural identity");
    Require(uniform.DynamicStateId != baseline.DynamicStateId,
            "uniform data did not change dynamic identity");

    auto tevPacket = packet;
    tevPacket.Registers[0x0C2U] ^= 1U;
    const auto tev = BuildSm3dlPicaCanonicalDrawIdentity(tevPacket, state);
    Require(tev.VertexProgramId == baseline.VertexProgramId &&
                tev.FragmentProgramId != baseline.FragmentProgramId &&
                tev.RasterStateId == baseline.RasterStateId &&
                tev.PipelineId != baseline.PipelineId,
            "TEV operation did not change the complete pipeline identity");

    auto depthState = state;
    depthState.OutputMerger.Depth.TestEnabled = true;
    depthState.OutputMerger.Depth.WriteEnabled = true;
    depthState.OutputMerger.Depth.Compare = Sm3dlPicaCompareFunction::Less;
    const auto depth =
        BuildSm3dlPicaCanonicalDrawIdentity(packet, depthState);
    Require(depth.VertexProgramId == baseline.VertexProgramId &&
                depth.FragmentProgramId == baseline.FragmentProgramId &&
                depth.RasterStateId != baseline.RasterStateId &&
                depth.PipelineId != baseline.PipelineId,
            "depth state did not change only pipeline structure");

    auto unknownRegisterPacket = packet;
    unknownRegisterPacket.Registers[0x2F0U] = 0xBAADF00DU;
    const auto unknown =
        BuildSm3dlPicaCanonicalDrawIdentity(unknownRegisterPacket, state);
    Require(unknown.FullRegisterStateId != baseline.FullRegisterStateId,
            "full register collision guard ignored a register mutation");

    Require(FormatSm3dlPicaCanonicalId(baseline.VertexProgramId).size() == 18U,
            "canonical ID text is not fixed-width hexadecimal");

    // Lighting the TEV never reads: the base packet's last stage replaces with
    // the vertex color. The specialized program leaves the lighting out, so its
    // text is the unlit one whatever the light setup.
    auto deadLightingPacket = packet;
    deadLightingPacket.Registers[0x08FU] = 1U;
    deadLightingPacket.Registers[0x1C4U] = 0xFF7FFFFFU;
    deadLightingPacket.Registers[0x149U] = 1U;
    deadLightingPacket.Registers[0x142U] = 0x0FF00000U;
    auto otherDeadLightingPacket = deadLightingPacket;
    otherDeadLightingPacket.Registers[0x142U] = 0x0FF00001U;
    Sm3dlPicaGeneratedFragmentShader unlitShader;
    Sm3dlPicaGeneratedFragmentShader deadLightingShader;
    Sm3dlPicaGeneratedFragmentShader otherDeadLightingShader;
    std::string deadLightingError;
    Require(GenerateSm3dlPicaFragmentShader(packet, state, unlitShader, &deadLightingError) &&
                GenerateSm3dlPicaFragmentShader(deadLightingPacket, state, deadLightingShader,
                                                &deadLightingError) &&
                GenerateSm3dlPicaFragmentShader(otherDeadLightingPacket, state,
                                                otherDeadLightingShader, &deadLightingError) &&
                deadLightingShader.Source.find("pica_diffuse_sum") == std::string::npos &&
                deadLightingShader.Source == unlitShader.Source &&
                otherDeadLightingShader.Source == unlitShader.Source &&
                !deadLightingShader.Hooks.Has(
                    Sm3dl::Renderer::PicaShaderSemantic::MaterialLightingPoint) &&
                !deadLightingShader.Hooks.Has(
                    Sm3dl::Renderer::PicaShaderSemantic::MaterialNormal),
            "fragment lighting the TEV never reads was generated");
    // The always-available program keeps it (it reads its program from uniforms).
    Sm3dlPicaGeneratedFragmentShader deadLightingParametric;
    Require(GenerateSm3dlPicaFragmentShader(deadLightingPacket, state, deadLightingParametric,
                                            &deadLightingError,
                                            Sm3dlPicaShaderBuildPurpose::RuntimeDraw,
                                            Sm3dlPicaTevMode::Parametric) &&
                deadLightingParametric.Source.find("pica_diffuse_sum") != std::string::npos,
            "the parametric program lost its fragment lighting");

    auto lightingPacket = deadLightingPacket;
    lightingPacket.Registers[0x0F8U] = 0x00010001U; // last stage: fragment primary color
    const auto lighting =
        AnalyzeSm3dlPicaFragmentFeatures(lightingPacket, state);
    Sm3dlPicaGeneratedFragmentShader lightingShader;
    std::string lightingError;
    Require(lighting.FragmentLightingEnabled &&
                lighting.FragmentLighting.Valid() &&
                lighting.FragmentLighting.ActiveLightCount == 1U &&
                lighting.FragmentLighting.LightPermutation[0] == 0U &&
                lighting.FragmentLighting.Lights[0].Directional &&
                lighting.FullySupported() &&
                GenerateSm3dlPicaFragmentShader(lightingPacket, state,
                                                lightingShader, &lightingError) &&
                lightingShader.Source.find("pica_diffuse_sum") !=
                    std::string::npos &&
                lightingShader.Hooks.Has(
                    Sm3dl::Renderer::PicaShaderSemantic::MaterialLightingPoint) &&
                lightingShader.Uniforms.Lighting.Diffuse[0][0] == 1.0F,
            "direct native fragment lighting was not generated");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    auto shadowState = state;
    shadowState.Textures[0].Enabled = true;
    shadowState.Textures[0].Type = 2U;
    shadowState.Textures[0].Width = 32U;
    shadowState.Textures[0].Height = 32U;
    auto shadowPacket = lightingPacket;
    shadowPacket.Registers[0x080U] |= 1U;
    shadowPacket.Registers[0x08BU] = 0x0002468BU;
    shadowPacket.Registers[0x130U] = 0x38003C00U;
    shadowPacket.Registers[0x1C3U] =
        1U | (3U << 2U) | (1U << 16U) | (1U << 17U) |
        (1U << 18U) | (1U << 19U);
    shadowPacket.Registers[0x1C4U] &= ~1U;
    const auto shadowFeatures =
        AnalyzeSm3dlPicaFragmentFeatures(shadowPacket, shadowState);
    Require(shadowFeatures.FullySupported() &&
                shadowFeatures.Texture0Type == 2U &&
                (shadowFeatures.ReferencedTextureMask & 1U) != 0U &&
                GenerateSm3dlPicaFragmentShader(
                    shadowPacket, shadowState, lightingShader,
                    &lightingError) &&
                lightingShader.Source.find(
                    "uniform usampler2D pica_texture0") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "return value.x > z ? float(value.y)") !=
                    std::string::npos &&
                lightingShader.Source.find("PicaLightingProgram") ==
                    std::string::npos &&
                lightingShader.Source.find(
                    "vec4 pica_shadow_sample = pica_sample_shadow2d("
                    "pica_texcoord0, pica_texcoord0_w);\n"
                    "    vec4 pica_shadow_factor = vec4(1.0) - pica_shadow_sample;") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "diffuse *= pica_shadow_factor.rgb") != std::string::npos &&
                lightingShader.Source.find(
                    "pica_specular_sum.a *= pica_shadow_factor.a") !=
                    std::string::npos &&
                lightingShader.Hooks.SamplesTexture(0U) &&
                lightingShader.Hooks.TextureSample(0U) != nullptr &&
                lightingShader.Hooks.TextureSample(0U)->Operation ==
                    Sm3dl::Renderer::
                        PicaTextureCoordinateOperation::Shadow2DNative &&
                lightingShader.Uniforms.ShadowTextureBias == 0x0002468A &&
                lightingShader.Uniforms.ShadowOrthographic == 1 &&
                lightingShader.Uniforms.ShadowBiasConstant == 1.0F &&
                lightingShader.Uniforms.ShadowBiasLinear == 0.5F,
            "native PICA Shadow2D sampling or lighting factor is wrong");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    auto shadowProducerState = state;
    shadowProducerState.OutputMerger.FragmentOperationMode = 3U;
    auto shadowProducerPacket = packet;
    shadowProducerPacket.Registers[0x100U] = 3U;
    shadowProducerPacket.Registers[0x130U] = 0x38003C00U;
    const auto shadowProducerFeatures =
        AnalyzeSm3dlPicaFragmentFeatures(shadowProducerPacket,
                                         shadowProducerState);
    Require(shadowProducerFeatures.FullySupported() &&
                GenerateSm3dlPicaFragmentShader(
                    shadowProducerPacket, shadowProducerState,
                    lightingShader, &lightingError) &&
                lightingShader.Source.find(
                    "binding=5,r32ui) uniform uimage2D "
                    "pica_shadow_buffer") != std::string::npos &&
                lightingShader.Source.find("pica_update_shadow2d") !=
                    std::string::npos &&
                lightingShader.Source.find("imageAtomicCompSwap") !=
                    std::string::npos &&
                lightingShader.Source.find("gl_FragDepth = pica_depth") ==
                    std::string::npos &&
                lightingShader.Hooks.Outputs.Depth ==
                    Sm3dl::Renderer::
                        PicaFragmentDepthOutput::FixedFunction,
            "native PICA Shadow2D producer pass is wrong");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    auto bumpState = state;
    bumpState.Textures[2].Enabled = true;
    bumpState.Textures[2].Width = 16U;
    bumpState.Textures[2].Height = 16U;
    bumpState.Texture2UsesCoordinate1 = true;
    auto bumpPacket =
        std::make_unique<Sm3dlPicaDrawPacket>(lightingPacket);
    bumpPacket->Registers[0x080U] |= (1U << 2U) | (1U << 13U);
    bumpPacket->Registers[0x1C3U] =
        (2U << 22U) | (1U << 28U);
    const auto normalMapFeatures =
        AnalyzeSm3dlPicaFragmentFeatures(*bumpPacket, bumpState);
    Require(normalMapFeatures.FullySupported() &&
                (normalMapFeatures.ReferencedTextureMask & (1U << 2U)) !=
                    0U &&
                GenerateSm3dlPicaFragmentShader(
                    *bumpPacket, bumpState, lightingShader,
                    &lightingError) &&
                lightingShader.Source.find(
                    "vec4 pica_bump_sample = pica_sample_texture2(vec2("
                    "pica_texcoord1.x, 1.0 - pica_texcoord1.y));\n"
                    "    precise vec3 pica_surface_normal = 2.0 * "
                    "pica_bump_sample.rgb - vec3(1.0)") != std::string::npos &&
                lightingShader.Source.find(
                    "pica_surface_normal.z = sqrt(max(1.0 -") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "pica_normal_quaternion, pica_surface_normal") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "vec3 normal = pica_lighting_normal") !=
                    std::string::npos &&
                lightingShader.Hooks.SamplesTexture(2U) &&
                lightingShader.Hooks.TextureSample(2U) != nullptr &&
                lightingShader.Hooks.TextureSample(2U)->Coordinate == 1U &&
                lightingShader.Hooks.Has(
                    Sm3dl::Renderer::PicaShaderSemantic::MaterialNormal),
            "native PICA normal-map bump lighting was not generated");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    bumpPacket->Registers[0x1C3U] |= 1U << 30U;
    Require(GenerateSm3dlPicaFragmentShader(
                *bumpPacket, bumpState, lightingShader,
                &lightingError) &&
                lightingShader.Source.find(
                    "precise vec3 pica_surface_normal = 2.0 *") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "pica_surface_normal.z = sqrt(max(1.0 -") ==
                    std::string::npos,
            "PICA disable-bump-renormalization bit was ignored");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    auto tangentState = state;
    tangentState.Textures[1].Enabled = true;
    tangentState.Textures[1].Width = 16U;
    tangentState.Textures[1].Height = 16U;
    *bumpPacket = lightingPacket;
    bumpPacket->Registers[0x080U] |= 1U << 1U;
    bumpPacket->Registers[0x1C3U] =
        (1U << 22U) | (2U << 28U);
    Require(GenerateSm3dlPicaFragmentShader(
                *bumpPacket, tangentState, lightingShader,
                &lightingError) &&
                lightingShader.Source.find(
                    "vec4 pica_bump_sample = pica_sample_texture1(vec2("
                    "pica_texcoord1.x, 1.0 - pica_texcoord1.y));\n"
                    "    precise vec3 pica_surface_tangent = 2.0 * "
                    "pica_bump_sample.rgb - vec3(1.0)") != std::string::npos &&
                lightingShader.Hooks.SamplesTexture(1U),
            "native PICA tangent-map bump lighting was not generated");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    *bumpPacket = lightingPacket;
    bumpPacket->Registers[0x1C3U] = 3U << 28U;
    Require(!Sm3dlPicaFragmentLightingConfigurationSupported(
                *bumpPacket, &lightingError),
            "reserved PICA bump mode was accepted");
    bumpPacket->Registers[0x1C3U] =
        (3U << 22U) | (1U << 28U);
    Require(!Sm3dlPicaFragmentLightingConfigurationSupported(
                *bumpPacket, &lightingError),
            "reserved PICA bump texture selector was accepted");
    auto lutLightingPacket = lightingPacket;
    lutLightingPacket.Registers[0x1C4U] &= ~(1U << 16U);
    const auto missingLutLighting =
        AnalyzeSm3dlPicaFragmentFeatures(lutLightingPacket, state);
    Require(!missingLutLighting.FullySupported(),
            "fragment-lighting accepted unavailable LUT state");
    auto lutState = std::make_shared<Sm3dlPicaLightingLutState>();
    lutState->PackedEntries.fill(0x00000FFFU);
    lutState->ContentHash =
        ComputeSm3dlPicaLightingLutContentHash(*lutState);
    lutState->ContentHashAvailable = true;
    lutLightingPacket.LightingLuts = lutState;
    const auto lutLighting =
        AnalyzeSm3dlPicaFragmentFeatures(lutLightingPacket, state);
    Require(lutLighting.FullySupported() &&
                GenerateSm3dlPicaFragmentShader(
                    lutLightingPacket, state, lightingShader,
                    &lightingError) &&
                lightingShader.Source.find(
                    "binding=13) uniform usampler2D pica_lighting_lut") !=
                    std::string::npos &&
                lightingShader.Source.find(
                    "pica_lighting_lut_unsigned(0,") !=
                    std::string::npos,
            "native fragment-lighting LUT shader was not generated");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    auto offlineLutPacket = lutLightingPacket;
    offlineLutPacket.LightingLuts.reset();
    Sm3dlPicaGeneratedFragmentShader offlineLutShader;
    Require(!GenerateSm3dlPicaFragmentShader(offlineLutPacket, state,
                offlineLutShader, &lightingError),
            "runtime generation must still reject missing lighting LUTs");
    Require(GenerateSm3dlPicaFragmentShader(offlineLutPacket, state,
                offlineLutShader, &lightingError,
                Sm3dlPicaShaderBuildPurpose::OfflineSource) &&
                offlineLutShader.Source == lightingShader.Source &&
                offlineLutShader.SourceIdentity == lightingShader.SourceIdentity,
            "offline preparation changed native lighting shader source");
    auto offlineProcPacket = offlineLutPacket;
    offlineProcPacket.Registers[0x080U] |= 1U << 10U;
    offlineProcPacket.Registers[0x0C0U] = 6U;
    Require(!GenerateSm3dlPicaFragmentShader(offlineProcPacket, state,
                offlineLutShader, &lightingError,
                Sm3dlPicaShaderBuildPurpose::OfflineSource) &&
                lightingError.find("procedural LUT payload") != std::string::npos,
            "offline preparation fabricated an embedded procedural LUT");
    auto completeLutLightingPacket = lightingPacket;
    completeLutLightingPacket.Registers[0x1C3U] =
        (8U << 4U) | (3U << 2U);
    completeLutLightingPacket.Registers[0x1C4U] = 0U;
    completeLutLightingPacket.LightingLuts = lutState;
    const auto completeLutLighting =
        AnalyzeSm3dlPicaFragmentFeatures(completeLutLightingPacket, state);
    Require(completeLutLighting.FullySupported() &&
                GenerateSm3dlPicaFragmentShader(
                    completeLutLightingPacket, state, lightingShader,
                    &lightingError),
            "complete native fragment-lighting LUT configuration failed");
    // Every LUT path is unrolled in the specialized program: D0, D1, fresnel,
    // the three reflection tables, and light 0's spot and distance attenuation.
    (void)&ConstantLightingProgram;
    for (const char* expectedLookup : {
             "pica_lighting_lut_unsigned(0,",
             "pica_lighting_lut_unsigned(1,",
             "pica_lighting_lut_unsigned(3,",
             "pica_lighting_lut_unsigned(4,",
             "pica_lighting_lut_unsigned(5,",
             "pica_lighting_lut_unsigned(6,",
             "pica_lighting_lut_unsigned(8,",
             "pica_lighting_lut_unsigned(16,"}) {
        Require(lightingShader.Source.find(expectedLookup) != std::string::npos,
                "complete native fragment-lighting LUT or attenuation path is missing");
    }
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(lightingShader.Source);
#endif
    const auto lutIdentity =
        BuildSm3dlPicaCanonicalDrawIdentity(lutLightingPacket, state);
    auto changedLutState =
        std::make_shared<Sm3dlPicaLightingLutState>(*lutState);
    changedLutState->Entry(0U, 0U) ^= 1U;
    changedLutState->ContentHash =
        ComputeSm3dlPicaLightingLutContentHash(*changedLutState);
    lutLightingPacket.LightingLuts = changedLutState;
    const auto changedLutIdentity =
        BuildSm3dlPicaCanonicalDrawIdentity(lutLightingPacket, state);
    Require(changedLutIdentity.FragmentProgramId ==
                lutIdentity.FragmentProgramId &&
                changedLutIdentity.DynamicStateId !=
                    lutIdentity.DynamicStateId &&
                changedLutIdentity.FullRegisterStateId !=
                    lutIdentity.FullRegisterStateId,
            "lighting LUT data changed structure or escaped dynamic identity");

    // Disabled LUT samplers and inactive light slots leave stale PICA register
    // values behind from earlier materials; they must canonicalize to one
    // program and one structural key so offline shader packs match at runtime.
    auto noLutLitA = lightingPacket;
    noLutLitA.Registers[0x1C2U] = 0U;          // 1 active light (slot 0 -> light 0)
    noLutLitA.Registers[0x1C3U] = 0U;          // env=0, fresnel=0
    noLutLitA.Registers[0x1C4U] = 0xFF7FFFFFU; // all standard LUTs + attenuations disabled
    auto noLutLitB = noLutLitA;
    noLutLitB.Registers[0x1D0U] = 0x02222222U; // stale signed LUT flags
    noLutLitB.Registers[0x1D1U] = 0x03332222U; // stale LUT inputs
    noLutLitB.Registers[0x1D2U] = 0x01117771U; // stale LUT scales
    noLutLitB.Registers[0x159U] = 0x0000000DU; // inactive light 1 config
    noLutLitB.Registers[0x1D9U] = 0x76543210U; // permutation for inactive slots 1..7
    Sm3dlPicaGeneratedFragmentShader noLutShaderA, noLutShaderB;
    Require(GenerateSm3dlPicaFragmentShader(noLutLitA, state, noLutShaderA, &lightingError) &&
                GenerateSm3dlPicaFragmentShader(noLutLitB, state, noLutShaderB, &lightingError) &&
                noLutShaderA.Source == noLutShaderB.Source &&
                noLutShaderA.StateKey == noLutShaderB.StateKey,
            "disabled LUT samplers or inactive lights leaked into shader source or key");

    auto fogPacket = packet;
    fogPacket.Registers[0x0E0U] = 5U | (1U << 16U);
    const auto fog = AnalyzeSm3dlPicaFragmentFeatures(fogPacket, state);
    Require(fog.FogEnabled && fog.FogFlip && fog.FogMode == 5U,
            "native fog mode and LUT direction were not classified");

    auto proceduralPacket = packet;
    proceduralPacket.Registers[0x080U] |= 1U << 10U;
    proceduralPacket.Registers[0x0C0U] = 0x00000F06U;
    const auto procedural =
        AnalyzeSm3dlPicaFragmentFeatures(proceduralPacket, state);
    Require(procedural.ProceduralTextureEnabled &&
                procedural.ProceduralTextureReferenced &&
                !procedural.FullySupported(),
            "procedural-texture coverage gap was not classified");

    // Z-buffering with scale -1 and offset 0: the PICA depth is the
    // rasterized depth, so the program leaves depth to fixed function (early
    // depth testing) and gets its own key. A depth offset, another scale or
    // W-buffering keeps the explicit depth.
    auto rasterState = state;
    rasterState.Viewport.ZBuffering = true;
    rasterState.Viewport.DepthRange = -1.0F;
    rasterState.Viewport.NearPlane = 0.0F;
    Sm3dlPicaGeneratedFragmentShader rasterShader;
    std::string rasterError;
    Require(Sm3dlPicaFragmentDepthIsRasterDepth(rasterState) &&
                GenerateSm3dlPicaFragmentShader(packet, rasterState, rasterShader, &rasterError) &&
                rasterShader.Source.find("gl_FragDepth") == std::string::npos &&
                rasterShader.Source.find("float pica_depth = gl_FragCoord.z;") != std::string::npos &&
                rasterShader.Hooks.Outputs.Depth == Sm3dl::Renderer::PicaFragmentDepthOutput::FixedFunction,
            "raster-depth fragment program still writes its depth");
    Sm3dlPicaGeneratedFragmentShader parametricShader;
    Require(!Sm3dlPicaFragmentDepthIsRasterDepth(rasterState, Sm3dlPicaTevMode::Parametric) &&
                GenerateSm3dlPicaFragmentShader(packet, rasterState, parametricShader, &rasterError,
                                                Sm3dlPicaShaderBuildPurpose::RuntimeDraw,
                                                Sm3dlPicaTevMode::Parametric) &&
                parametricShader.Source.find("gl_FragDepth = pica_depth;") != std::string::npos,
            "parametric program lost its explicit depth");
#if defined(SM3DL_NATIVE_PICA_TEST_SHADERC)
    RequireFragmentShaderCompiles(rasterShader.Source);
#endif
    for (int variant = 0; variant < 3; ++variant) {
        auto explicitState = rasterState;
        if (variant == 0) explicitState.Viewport.NearPlane = -3.0517578125e-05F;
        if (variant == 1) explicitState.Viewport.DepthRange = -0.5F;
        if (variant == 2) explicitState.Viewport.ZBuffering = false;
        Sm3dlPicaGeneratedFragmentShader explicitShader;
        Require(!Sm3dlPicaFragmentDepthIsRasterDepth(explicitState) &&
                    GenerateSm3dlPicaFragmentShader(packet, explicitState, explicitShader, &rasterError) &&
                    explicitShader.Source.find("gl_FragDepth = pica_depth;") != std::string::npos &&
                    explicitShader.Hooks.Outputs.Depth ==
                        Sm3dl::Renderer::PicaFragmentDepthOutput::ExplicitNative &&
                    explicitShader.StateKey != rasterShader.StateKey,
                "explicit-depth fragment program lost its depth write or key");
    }
    std::cout << "sm3dl_native_pica_program_descriptor_tests: ok\n";
    return 0;
}
