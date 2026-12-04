#include <cstdlib>
#include "oot3d_native_pica_vulkan_bridge.h"
#include "oot3d_native_vertex_binaries.h"

#include "fast/oot3d/pica_uniform_layout.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>

namespace Oot3dNativeGame {
std::span<const Fast::Renderer3ds::PicaVertexArtifact> NativePicaVertexProgramFamily() {
    return TitleVertexArtifacts();
}
std::span<const Fast::Renderer::PassShaderArtifact> NativePicaTitlePassPrograms() {
    return TitlePassArtifacts();
}
namespace {

template <typename Destination, typename Source>
Destination SameValueEnum(Source source) {
    return static_cast<Destination>(static_cast<uint8_t>(source));
}

static_assert(offsetof(Oot3dPicaVertexUniformState, BooleanMask) ==
              Fast::Oot3d::kPicaPackedVertexBooleanMaskOffset);
static_assert(offsetof(Oot3dPicaVertexUniformState, FlipViewport) ==
              Fast::Oot3d::kPicaPackedVertexFlipViewportOffset);
static_assert(offsetof(Oot3dPicaVertexUniformState, Integers) ==
              Fast::Oot3d::kPicaPackedVertexIntegerOffset);
static_assert(offsetof(Oot3dPicaVertexUniformState, Floats) ==
              Fast::Oot3d::kPicaPackedVertexFloatOffset);
static_assert(sizeof(Oot3dPicaVertexUniformState) ==
              Fast::Oot3d::kPicaPackedVertexUniformSize);

static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Specular0) == 0U);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Specular1) ==
              Fast::Oot3d::kPicaPackedFragmentLightingSpecular1Offset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Diffuse) ==
              Fast::Oot3d::kPicaPackedFragmentLightingDiffuseOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Ambient) ==
              Fast::Oot3d::kPicaPackedFragmentLightingAmbientOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Position) ==
              Fast::Oot3d::kPicaPackedFragmentLightingPositionOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, SpotDirection) ==
              Fast::Oot3d::kPicaPackedFragmentLightingSpotDirectionOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, Attenuation) ==
              Fast::Oot3d::kPicaPackedFragmentLightingAttenuationOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(offsetof(Oot3dPicaFragmentLightingUniformState, GlobalAmbient) ==
              Fast::Oot3d::kPicaPackedFragmentLightingGlobalAmbientOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);
static_assert(sizeof(Oot3dPicaFragmentLightingUniformState) ==
              Fast::Oot3d::kPicaPackedFragmentShadowTextureBiasOffset -
                  Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset);

static_assert(offsetof(Oot3dPicaFragmentUniformState, CombinerBufferColor) -
                  offsetof(Oot3dPicaFragmentUniformState, TevConstants) ==
              Fast::Oot3d::kPicaPackedFragmentCombinerBufferOffset -
                  Fast::Oot3d::kPicaPackedFragmentTevConstantsOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, AlphaReference) -
                  offsetof(Oot3dPicaFragmentUniformState, TevConstants) ==
              Fast::Oot3d::kPicaPackedFragmentAlphaReferenceOffset -
                  Fast::Oot3d::kPicaPackedFragmentTevConstantsOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, ShadowOrthographic) -
                  offsetof(Oot3dPicaFragmentUniformState, ShadowTextureBias) ==
              Fast::Oot3d::kPicaPackedFragmentShadowOrthographicOffset -
                  Fast::Oot3d::kPicaPackedFragmentShadowTextureBiasOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, ShadowBiasConstant) -
                  offsetof(Oot3dPicaFragmentUniformState, ShadowTextureBias) ==
              Fast::Oot3d::kPicaPackedFragmentShadowBiasConstantOffset -
                  Fast::Oot3d::kPicaPackedFragmentShadowTextureBiasOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, ShadowBiasLinear) -
                  offsetof(Oot3dPicaFragmentUniformState, ShadowTextureBias) ==
              Fast::Oot3d::kPicaPackedFragmentShadowBiasLinearOffset -
                  Fast::Oot3d::kPicaPackedFragmentShadowTextureBiasOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, LightingProgram) -
                  offsetof(Oot3dPicaFragmentUniformState, TevProgram) ==
              Fast::Oot3d::kPicaPackedFragmentLightingProgramOffset -
                  Fast::Oot3d::kPicaPackedFragmentTevProgramOffset);
static_assert(offsetof(Oot3dPicaFragmentUniformState, FragmentControl) -
                  offsetof(Oot3dPicaFragmentUniformState, TevProgram) ==
              Fast::Oot3d::kPicaPackedFragmentControlOffset -
                  Fast::Oot3d::kPicaPackedFragmentTevProgramOffset);

void PackVertexUniformsInto(
    const Oot3dPicaVertexUniformState& uniforms, bool flipViewport,
    uint8_t* bytes) {
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedVertexBooleanMaskOffset,
                &uniforms.BooleanMask,
                sizeof(uniforms.BooleanMask));
    const int32_t flip = flipViewport ? 1 : 0;
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedVertexFlipViewportOffset,
                &flip, sizeof(flip));
    const uint64_t paddingZero = 0U;
    std::memcpy(bytes + 8U, &paddingZero, sizeof(paddingZero));
    std::memcpy(bytes + Fast::Oot3d::kPicaPackedVertexIntegerOffset,
                uniforms.Integers.data(),
                sizeof(uniforms.Integers));
    std::memcpy(bytes + Fast::Oot3d::kPicaPackedVertexFloatOffset,
                uniforms.Floats.data(),
                sizeof(uniforms.Floats));
}

void PackFragmentUniformsInto(
    const Oot3dPicaFragmentUniformState& uniforms,
    const Oot3dPicaViewportState& viewport,
    uint8_t* bytes,
    bool& procTexLutDirty,
    uint64_t& lastFogLutIdentity,
    uint64_t& lastLightingRevision,
    uint64_t& lastProgramRevision) {
    constexpr size_t kTevHeaderBytes =
        sizeof(uniforms.TevConstants) + sizeof(uniforms.CombinerBufferColor) +
        sizeof(uniforms.AlphaReference);
    std::memcpy(bytes + Fast::Oot3d::kPicaPackedFragmentTevConstantsOffset,
                &uniforms.TevConstants, kTevHeaderBytes);
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentDepthScaleOffset,
                &viewport.DepthRange,
                sizeof(viewport.DepthRange));
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentDepthOffsetOffset,
                &viewport.NearPlane,
                sizeof(viewport.NearPlane));
    const int32_t wBuffering = viewport.ZBuffering ? 0 : 1;
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentWBufferingOffset,
                &wBuffering,
                sizeof(wBuffering));
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentFogColorOffset,
                uniforms.FogColor.data(),
                sizeof(uniforms.FogColor));
    constexpr size_t kFogLutBytes =
        sizeof(Oot3dPicaFragmentUniformState::FogLutArray);
    const uint64_t fogIdentity = uniforms.FogLut.MutationIdentity();
    if (fogIdentity != lastFogLutIdentity) {
        if (uniforms.FogLut.IsZero()) {
            std::memset(bytes + Fast::Oot3d::kPicaPackedFragmentFogLutOffset, 0,
                        kFogLutBytes);
        } else {
            std::memcpy(bytes + Fast::Oot3d::kPicaPackedFragmentFogLutOffset,
                        uniforms.FogLut.data(), kFogLutBytes);
        }
        lastFogLutIdentity = fogIdentity;
    }
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentTextureLodBiasOffset,
                uniforms.TextureLodBias.data(),
                sizeof(uniforms.TextureLodBias));
    const uint64_t lightingRevision = uniforms.LightingRevision;
    if (lightingRevision == 0U || lightingRevision != lastLightingRevision) {
        std::memcpy(bytes +
                        Fast::Oot3d::kPicaPackedFragmentLightingSpecular0Offset,
                    &uniforms.Lighting, sizeof(uniforms.Lighting));
        lastLightingRevision = lightingRevision;
    }
    constexpr size_t kShadowBytes =
        sizeof(uniforms.ShadowTextureBias) + sizeof(uniforms.ShadowOrthographic) +
        sizeof(uniforms.ShadowBiasConstant) + sizeof(uniforms.ShadowBiasLinear);
    std::memcpy(bytes +
                    Fast::Oot3d::kPicaPackedFragmentShadowTextureBiasOffset,
                &uniforms.ShadowTextureBias, kShadowBytes);
    static_assert(sizeof(uniforms.TevProgram) == 112U);
    static_assert(sizeof(uniforms.LightingProgram) == 256U);
    constexpr size_t kProgramThroughControlBytes =
        (Fast::Oot3d::kPicaPackedFragmentControlOffset +
         sizeof(uniforms.FragmentControl)) -
        Fast::Oot3d::kPicaPackedFragmentTevProgramOffset;
    const uint64_t programRevision = uniforms.ProgramRevision;
    if (programRevision == 0U || programRevision != lastProgramRevision) {
        std::memcpy(bytes + Fast::Oot3d::kPicaPackedFragmentTevProgramOffset,
                    &uniforms.TevProgram, kProgramThroughControlBytes);
        lastProgramRevision = programRevision;
    } else {
        std::memcpy(bytes + Fast::Oot3d::kPicaPackedFragmentControlOffset,
                    uniforms.FragmentControl.data(),
                    sizeof(uniforms.FragmentControl));
    }
    static_assert(sizeof(uniforms.ProcTexProgram.Registers) == 32U);
    std::memcpy(bytes + Fast::Oot3d::kPicaPackedFragmentProcTexOffset,
                uniforms.ProcTexProgram.Registers.data(),
                sizeof(uniforms.ProcTexProgram.Registers));
    constexpr size_t kProcTexLutOffset =
        Fast::Oot3d::kPicaPackedFragmentProcTexOffset +
        sizeof(uniforms.ProcTexProgram.Registers);
    constexpr size_t kProcTexLutBytes =
        sizeof(Oot3dPicaProcTexUniformState::LutTable);
    static_assert(kProcTexLutOffset + kProcTexLutBytes ==
                  Fast::Oot3d::kPicaPackedFragmentUniformSize);
    if (!uniforms.ProcTexProgram.Lut.IsZero()) {
        std::memcpy(bytes + kProcTexLutOffset,
                    uniforms.ProcTexProgram.Lut.data(), kProcTexLutBytes);
        procTexLutDirty = true;
    } else if (procTexLutDirty) {
        std::memset(bytes + kProcTexLutOffset, 0, kProcTexLutBytes);
        procTexLutDirty = false;
    }
}

struct PackedFragmentSlot {
    alignas(16) std::array<uint8_t, Fast::Oot3d::kPicaPackedFragmentUniformSize>
        Bytes{};
    uint64_t LastFogLutIdentity = 0U;
    uint64_t LastLightingRevision = 0U;
    uint64_t LastProgramRevision = 0U;
    bool ProcTexLutDirty = false;
};

struct PackedUniformScratch {
    alignas(16) std::array<uint8_t, Fast::Oot3d::kPicaPackedVertexUniformSize>
        Vertex{};
    std::array<PackedFragmentSlot, 4U> FragmentSlots{};
    std::array<Oot3d::Renderer::PicaVertexBindingView, 16> Bindings{};
    std::array<Oot3d::Renderer::PicaVertexAttributeView, 16> Attributes{};
    std::array<Oot3d::Renderer::PicaTextureView, 3> Textures{};
    Oot3d::Renderer::PicaDrawView Draw{};
    bool HasTemporalVertexProgram = false;
    bool HasUberFragmentShader = false;
    bool HasLightingLut = false;
    bool InUse = false;
};

// Builds the backend view of a plan and hands it to `consume`; the view and
// the packed state it references live only for that call. A view without
// fragment state carries no fragment uniforms or textures.
template <typename Consume>
bool WithOot3dPicaVulkanDrawView(
    const Oot3dPicaVulkanDrawPlan& plan, std::string* error,
    uint64_t renderTargetNamespace,
    const Oot3dPicaVulkanDrawOverrides* overrides,
    Oot3dPicaVulkanDrawBridgeTiming* timing, bool fragmentState,
    Consume&& consume) {
    using Clock = std::chrono::steady_clock;
    auto phaseStart =
        timing != nullptr ? Clock::now() : Clock::time_point{};
    const auto& vertexUniformState = overrides != nullptr && overrides->VertexUniforms != nullptr
                                         ? *overrides->VertexUniforms
                                         : plan.VertexShader.Uniforms;
    const auto& fragmentUniformState = overrides != nullptr && overrides->FragmentUniforms != nullptr
                                           ? *overrides->FragmentUniforms
                                           : plan.FragmentShader.Uniforms;
    const auto& viewport =
        overrides != nullptr && overrides->Viewport != nullptr ? *overrides->Viewport : plan.State.Viewport;
    const auto& vertexBindings =
        overrides != nullptr && overrides->VertexBindings != nullptr ? *overrides->VertexBindings : plan.VertexBindings;
    const auto& blendConstantColor = overrides != nullptr && overrides->BlendConstantColor != nullptr
                                         ? *overrides->BlendConstantColor
                                         : plan.State.OutputMerger.Blend.ConstantColor;
    const bool depthOnly = overrides != nullptr && overrides->DepthOnly;
#if !defined(__SWITCH__)
    // TRIAEVUM_DEPTH_PREPASS_REAL_FRAGMENT=1 (desktop test): the copy keeps
    // the draw's own fragment program and only writes no colour.
    static const bool realFragment = [] {
        const char* value = std::getenv("TRIAEVUM_DEPTH_PREPASS_REAL_FRAGMENT");
        return value != nullptr && value[0] == '1';
    }();
    // TRIAEVUM_DEPTH_PREPASS_GREEN=1 (desktop test): the copies' program
    // writes pure green, so a picture shows any copy whose colour mask
    // was not applied.
    static const bool green = [] {
        const char* value = std::getenv("TRIAEVUM_DEPTH_PREPASS_GREEN");
        return value != nullptr && value[0] == '1';
    }();
#else
    constexpr bool realFragment = false;
    constexpr bool green = false;
#endif
    const bool plainDepthOnly = depthOnly && !realFragment && !green;
    const bool replaceFragmentShader = depthOnly && !realFragment;
    thread_local PackedUniformScratch tlsScratch;
    const bool useTls = !tlsScratch.InUse;
    if (useTls) {
        tlsScratch.InUse = true;
    }
    struct ReleaseTls {
        bool Release = false;
        PackedUniformScratch* Scratch = nullptr;
        ~ReleaseTls() {
            if (Release) Scratch->InUse = false;
        }
    } releaseTls{useTls, &tlsScratch};
    std::unique_ptr<PackedUniformScratch> fallbackScratch;
    if (!useTls) {
        fallbackScratch = std::make_unique<PackedUniformScratch>();
    }
    PackedUniformScratch& scratch = useTls ? tlsScratch : *fallbackScratch;
    const int32_t flip = plan.State.Framebuffer.Flipped ? 1 : 0;
    std::span<const uint8_t> vertexUniforms;
    if (vertexUniformState.FlipViewport == flip &&
        vertexUniformState.PaddingZero == 0U) {
        vertexUniforms = std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(&vertexUniformState),
            Fast::Oot3d::kPicaPackedVertexUniformSize);
    } else {
        uint8_t* vertexPtr = scratch.Vertex.data();
        PackVertexUniformsInto(vertexUniformState,
                               plan.State.Framebuffer.Flipped, vertexPtr);
        vertexUniforms = std::span<const uint8_t>(
            vertexPtr, Fast::Oot3d::kPicaPackedVertexUniformSize);
    }
    const uint64_t slotKey = fragmentUniformState.ProgramRevision != 0U
                                 ? fragmentUniformState.ProgramRevision
                                 : fragmentUniformState.LightingRevision;
    auto& fragmentSlot = scratch.FragmentSlots[slotKey & 3U];
    uint8_t* fragmentPtr = fragmentSlot.Bytes.data();
    if (fragmentState) {
        PackFragmentUniformsInto(fragmentUniformState, viewport, fragmentPtr,
                                 fragmentSlot.ProcTexLutDirty,
                                 fragmentSlot.LastFogLutIdentity,
                                 fragmentSlot.LastLightingRevision,
                                 fragmentSlot.LastProgramRevision);
    }
    const std::span<const uint8_t> fragmentUniforms =
        fragmentState
            ? std::span<const uint8_t>(
                  fragmentPtr, Fast::Oot3d::kPicaPackedFragmentUniformSize)
            : std::span<const uint8_t>{};
    if (timing != nullptr) {
        const auto now = Clock::now();
        timing->UniformPackingSeconds +=
            std::chrono::duration<double>(now - phaseStart).count();
        phaseStart = now;
    }

    auto& bindings = scratch.Bindings;
    if (vertexBindings.size() > bindings.size()) {
        if (error != nullptr) {
            *error = "native PICA draw exceeds the 16 vertex binding limit";
        }
        return false;
    }
    size_t bindingCount = 0;
    for (const auto& binding : vertexBindings) {
      bindings[bindingCount++] = {binding.Binding, binding.ByteStride,
                                  binding.InputRate ==
                                      Oot3dPicaVertexInputRate::PerInstance,
                                  binding.ResolvedBytes()};
    }
    auto& attributes = scratch.Attributes;
    if (plan.VertexAttributes.size() > attributes.size()) {
        if (error != nullptr) {
            *error = "native PICA draw exceeds the 16 vertex attribute limit";
        }
        return false;
    }
    size_t attributeCount = 0;
    for (const auto& attribute : plan.VertexAttributes) {
        attributes[attributeCount++] = {
            attribute.Location, attribute.Binding,
            SameValueEnum<Oot3d::Renderer::PicaVertexFormat>(attribute.Format),
            attribute.ComponentCount, attribute.ByteOffset};
    }
    auto& textures = scratch.Textures;
    if (plan.Textures.size() > textures.size()) {
        if (error != nullptr) {
            *error = "native PICA draw exceeds the three texture unit limit";
        }
        return false;
    }
    size_t textureCount = 0;
    if (fragmentState && !plainDepthOnly) {
        for (const auto& texture : plan.Textures) {
            textures[textureCount++] = {
                texture.Slot, texture.State.Width, texture.State.Height,
                texture.State.Format, texture.State.Type, texture.State.WrapS,
                texture.State.WrapT, texture.State.MinLinear,
                texture.State.MagLinear, texture.State.MipLinear,
                texture.State.LodBiasRaw, texture.State.MinMipLevel,
                texture.State.MaxMipLevel, texture.State.PhysicalAddress,
                texture.ResolvedNativeBytes(), texture.NativeContentHash,
                texture.NativeContentHashAvailable,
                texture.NativeBaseLevelContentHash,
                texture.NativeBaseLevelContentHashAvailable,
                texture.CopyReferences};
        }
    }

    Oot3d::Renderer::PicaDrawView& draw = scratch.Draw;
    draw.SubmissionId = plan.SubmissionId;
    draw.RenderTargetNamespace = renderTargetNamespace;
    draw.CommandListAddress = plan.CommandListAddress;
    draw.CommandListOffsetWords = plan.CommandListOffsetWords;
    draw.CompositionDomain =
        SameValueEnum<Oot3d::Renderer::PicaCompositionDomain>(
            plan.CompositionDomain);
    draw.Composition = {
        SameValueEnum<Oot3d::Renderer::PicaCompositionLayer>(
            plan.Composition.Layer),
        SameValueEnum<Oot3d::Renderer::PicaCompositionProvenance>(
            plan.Composition.Provenance),
        plan.Composition.SourcePc,
        plan.Composition.NativeValue,
        plan.Composition.NativeProjectedShadow,
        plan.Composition.NativeActorGeometry,
        plan.Composition.NativeActorIdentity,
        plan.Composition.IsolatedLighting,
        plan.Composition.TemporalIdentity,
    };
    const auto& lightBinding =
        overrides != nullptr && overrides->LightBinding != nullptr
            ? *overrides->LightBinding
            : plan.LightBinding;
    const bool hasCustomLightBinding = !lightBinding.IsDefault();
    if (hasCustomLightBinding) {
        draw.LightBinding = lightBinding;
    }
    struct ClearLightBinding {
        bool Active = false;
        Oot3d::Renderer::PicaDrawView* Draw = nullptr;
        ~ClearLightBinding() {
            if (Active) {
                Draw->LightBinding = {};
            }
        }
    } clearLightBinding{hasCustomLightBinding, &draw};
    draw.CanonicalDescriptorSchemaVersion =
        plan.CanonicalIdentity.SchemaVersion;
    draw.CanonicalVertexProgramId =
        plan.CanonicalIdentity.VertexProgramId;
    draw.CanonicalFragmentProgramId =
        plan.CanonicalIdentity.FragmentProgramId;
    draw.CanonicalRasterStateId = plan.CanonicalIdentity.RasterStateId;
    draw.CanonicalPipelineId = plan.CanonicalIdentity.PipelineId;
    draw.CanonicalDynamicStateId = plan.CanonicalIdentity.DynamicStateId;
    draw.CanonicalFullRegisterStateId =
        plan.CanonicalIdentity.FullRegisterStateId;
    draw.VertexShaderKey = plan.VertexShader.StateKey;
    draw.VertexShaderSource = plan.ResolvedVertexShaderSource();
    draw.VertexShaderSourceIdentity = plan.VertexShader.SourceIdentity;
    // Immutable title-owned family: the backend selects the effective program
    // after applying typed instrumentation, never by a scene/material identity.
    draw.VertexArtifacts = TitleVertexArtifacts();
    if (plan.VertexShader.TemporalProgram != nullptr) {
        draw.TemporalVertexProgram = {
            plan.VertexShader.TemporalProgram->Hooks,
            plan.VertexShader.TemporalProgram->PreviousRegisterState,
            plan.VertexShader.TemporalProgram->PreviousMainBody,
        };
        scratch.HasTemporalVertexProgram = true;
    } else if (scratch.HasTemporalVertexProgram) {
        draw.TemporalVertexProgram = {};
        scratch.HasTemporalVertexProgram = false;
    }
    if (!replaceFragmentShader) {
        draw.FragmentShaderKey = plan.FragmentShader.StateKey;
        draw.FragmentShaderSource = plan.ResolvedFragmentShaderSource();
        draw.FragmentShaderSourceIdentity =
            plan.FragmentShader.SourceIdentity;
        draw.FragmentShaderHooks = plan.FragmentShader.Hooks;
        if (plan.SharedUberFragmentShaderSource != nullptr) {
            draw.UberFragmentShaderKey = plan.UberFragmentShader.StateKey;
            draw.UberFragmentShaderSource = *plan.SharedUberFragmentShaderSource;
            draw.UberFragmentShaderSourceIdentity =
                plan.UberFragmentShader.SourceIdentity;
            draw.UberFragmentShaderHooks = plan.UberFragmentShader.Hooks;
            scratch.HasUberFragmentShader = true;
        } else if (scratch.HasUberFragmentShader) {
            draw.UberFragmentShaderKey = 0U;
            draw.UberFragmentShaderSource = {};
            draw.UberFragmentShaderSourceIdentity = {};
            draw.UberFragmentShaderHooks = {};
            scratch.HasUberFragmentShader = false;
        }
    } else {
        draw.FragmentShaderKey = 0U;
        draw.FragmentShaderSource = {};
        draw.FragmentShaderSourceIdentity = {};
        draw.FragmentShaderHooks = {};
        if (scratch.HasUberFragmentShader) {
            draw.UberFragmentShaderKey = 0U;
            draw.UberFragmentShaderSource = {};
            draw.UberFragmentShaderSourceIdentity = {};
            draw.UberFragmentShaderHooks = {};
            scratch.HasUberFragmentShader = false;
        }
    }
    draw.FragmentFeatures.SurfaceColorResponse = plan.FragmentFeatures.SurfaceColorResponse;
    draw.FragmentFeatures.SchemaVersion =
        plan.FragmentFeatures.FragmentLighting.Available()
            ? Oot3d::Renderer::kPicaFragmentFeatureSchemaVersion
            : Oot3d::Renderer::kPicaFragmentFeatureLegacySchemaVersion;
    draw.FragmentFeatures.FragmentLightingEnabled =
        plan.FragmentFeatures.FragmentLightingEnabled;
    draw.FragmentFeatures.FogEnabled =
        plan.FragmentFeatures.FogEnabled;
    draw.FragmentFeatures.FogFlip = plan.FragmentFeatures.FogFlip;
    draw.FragmentFeatures.FogMode = plan.FragmentFeatures.FogMode;
    draw.FragmentFeatures.FragmentLighting =
        plan.FragmentFeatures.FragmentLighting;
    draw.VertexUniformBytes = vertexUniforms;
    draw.FragmentUniformBytes = fragmentUniforms;
    draw.VertexBindings =
        std::span<const Oot3d::Renderer::PicaVertexBindingView>(
        bindings.data(), bindingCount);
    draw.VertexAttributes =
        std::span<const Oot3d::Renderer::PicaVertexAttributeView>(
            attributes.data(), attributeCount);
    draw.GeometryIdentity = plan.GeometryIdentity;
    draw.GeometryContentVersion = plan.GeometryContentVersion;
    draw.GeometryIdentityAvailable =
        plan.GeometryIdentityAvailable &&
        (overrides == nullptr || overrides->VertexBindings == nullptr);
    const auto semantics =
        ResolveOot3dCmbVertexSemanticLocations(plan.State);
    draw.PositionAttributeLocation = semantics.Position;
    draw.TexCoord0AttributeLocation = semantics.TexCoord0;
    draw.IndexBytes = plan.ResolvedIndexBytes();
    draw.Indexed = plan.Indexed;
    draw.IndicesAre16Bit = plan.IndicesAre16Bit;
    draw.BaseVertex = plan.BaseVertex;
    draw.VertexCount = plan.VertexCount;
    draw.Textures = std::span<const Oot3d::Renderer::PicaTextureView>(
        textures.data(), textureCount);
    if (!plainDepthOnly && plan.LightingLuts != nullptr) {
        draw.LightingLut.PackedEntries = plan.LightingLuts->PackedEntries;
        draw.LightingLut.ContentHash = plan.LightingLuts->ContentHash;
        draw.LightingLut.ContentHashAvailable =
            plan.LightingLuts->ContentHashAvailable;
        scratch.HasLightingLut = true;
    } else if (scratch.HasLightingLut) {
        draw.LightingLut = {};
        scratch.HasLightingLut = false;
    }
    draw.Topology = SameValueEnum<Oot3d::Renderer::PicaTopology>(
        plan.State.Topology);
    draw.CullMode = SameValueEnum<Oot3d::Renderer::NativeCullMode>(
        plan.State.CullMode);
    draw.ViewportX = static_cast<float>(viewport.CornerX);
    draw.ViewportY = static_cast<float>(viewport.CornerY);
    draw.ViewportWidth = viewport.HalfWidth * 2.0F;
    draw.ViewportHeight = viewport.HalfHeight * 2.0F;
    draw.WidescreenPlacement = viewport.WidePlacement;
    draw.WidescreenCanvasShift = viewport.WideCanvasShift;
    draw.DepthRange = viewport.DepthRange;
    draw.NearPlane = viewport.NearPlane;
    draw.WBuffering = !viewport.ZBuffering;
    draw.FramebufferFlipped = plan.State.Framebuffer.Flipped;
    draw.FramebufferWidth = plan.State.Framebuffer.Width;
    draw.FramebufferHeight = plan.State.Framebuffer.Height;
    draw.FramebufferColorPhysicalAddress =
        plan.State.Framebuffer.ColorPhysicalAddress;
    draw.FramebufferDepthPhysicalAddress =
        plan.State.Framebuffer.DepthPhysicalAddress;
    draw.FramebufferColorFormat = plan.State.Framebuffer.ColorFormat;
    draw.FramebufferDepthFormat = plan.State.Framebuffer.DepthFormat;
    draw.ScissorMode = static_cast<uint8_t>(plan.State.Scissor.Mode);
    draw.ScissorX1 = plan.State.Scissor.X1;
    draw.ScissorY1 = plan.State.Scissor.Y1;
    draw.ScissorX2 = plan.State.Scissor.X2;
    draw.ScissorY2 = plan.State.Scissor.Y2;
    draw.ColorWriteMask = plan.State.OutputMerger.ColorWriteMask;
    draw.FragmentOperationMode =
        plan.State.OutputMerger.FragmentOperationMode;
    draw.LogicOperation =
        SameValueEnum<Oot3d::Renderer::PicaLogicOperation>(
            plan.State.OutputMerger.LogicOperation);
    draw.Blend.Enabled = plan.State.OutputMerger.Blend.Enabled;
    draw.Blend.EquationRgb =
        SameValueEnum<Oot3d::Renderer::NativeBlendEquation>(
        plan.State.OutputMerger.Blend.ColorEquation);
    draw.Blend.EquationAlpha =
        SameValueEnum<Oot3d::Renderer::NativeBlendEquation>(
        plan.State.OutputMerger.Blend.AlphaEquation);
    draw.Blend.SourceRgb =
        SameValueEnum<Oot3d::Renderer::NativeBlendFactor>(
        plan.State.OutputMerger.Blend.SourceColor);
    draw.Blend.DestRgb =
        SameValueEnum<Oot3d::Renderer::NativeBlendFactor>(
        plan.State.OutputMerger.Blend.DestinationColor);
    draw.Blend.SourceAlpha =
        SameValueEnum<Oot3d::Renderer::NativeBlendFactor>(
        plan.State.OutputMerger.Blend.SourceAlpha);
    draw.Blend.DestAlpha =
        SameValueEnum<Oot3d::Renderer::NativeBlendFactor>(
        plan.State.OutputMerger.Blend.DestinationAlpha);
    std::copy(blendConstantColor.begin(), blendConstantColor.end(),
              draw.Blend.ConstantColor);
    const auto alphaTest = DecodeOot3dPicaAlphaTest(fragmentUniformState.FragmentControl[1]);
    draw.AlphaTestEnabled = alphaTest.Enabled;
    draw.AlphaCompare =
        SameValueEnum<Oot3d::Renderer::PicaCompareFunction>(alphaTest.Compare);
    draw.AlphaReference = alphaTest.Reference;
    draw.DepthTestEnabled = plan.State.OutputMerger.Depth.TestEnabled;
    draw.DepthWriteEnabled = plan.State.OutputMerger.Depth.WriteEnabled;
    draw.DepthCompare =
        SameValueEnum<Oot3d::Renderer::PicaCompareFunction>(
            plan.State.OutputMerger.Depth.Compare);
    const auto& stencil = plan.State.OutputMerger.Stencil;
    draw.Stencil.Enabled = stencil.Enabled;
    draw.Stencil.Compare =
        SameValueEnum<Oot3d::Renderer::PicaCompareFunction>(stencil.Compare);
    draw.Stencil.Reference = stencil.Reference;
    draw.Stencil.CompareMask = stencil.CompareMask;
    draw.Stencil.WriteMask = stencil.WriteMask;
    draw.Stencil.Fail =
        SameValueEnum<Oot3d::Renderer::PicaStencilAction>(stencil.Fail);
    draw.Stencil.DepthFail =
        SameValueEnum<Oot3d::Renderer::PicaStencilAction>(stencil.DepthFail);
    draw.Stencil.Pass =
        SameValueEnum<Oot3d::Renderer::PicaStencilAction>(stencil.Pass);
    draw.DepthOnly = depthOnly;
    if (depthOnly) {
        // The depth-only copy of an opaque draw (config/depth_prepass; see
        // PicaDrawView::DepthOnly): the same vertex side, a fragment program
        // without outputs, no colour.
        static const auto depthOnlyIdentity =
            Oot3d::Renderer::IdentifyPicaShaderSource(
                Fast::Renderer3ds::kPicaDepthOnlyFragmentSource);
#if !defined(__SWITCH__)
        static const char* const kGreenSource =
            "#version 450\nlayout(location = 0) out vec4 pica_color;\nvoid main() { pica_color = vec4(0.0, 1.0, 0.0, 1.0); }\n";
        static const auto greenIdentity = Oot3d::Renderer::IdentifyPicaShaderSource(kGreenSource);
#endif
        if (green && !realFragment) {
#if !defined(__SWITCH__)
            draw.FragmentShaderKey = 0xD3E9740000000002ULL;
            draw.FragmentShaderSource = kGreenSource;
            draw.FragmentShaderSourceIdentity = greenIdentity;
#endif
        } else if (!realFragment) {
            draw.FragmentShaderKey = 0xD3E9740000000001ULL;
            draw.FragmentShaderSource = Fast::Renderer3ds::kPicaDepthOnlyFragmentSource;
            draw.FragmentShaderSourceIdentity = depthOnlyIdentity;
        }
        draw.ColorWriteMask = 0U;
        draw.Blend.Enabled = false;
        draw.AlphaTestEnabled = false;
        draw.LogicOperation = Oot3d::Renderer::PicaLogicOperation::Copy;
    }
    if (timing != nullptr) {
        const auto now = Clock::now();
        timing->ViewConstructionSeconds +=
            std::chrono::duration<double>(now - phaseStart).count();
        phaseStart = now;
    }
    const bool submitted = consume(draw);
    if (timing != nullptr) {
        timing->BackendSubmissionSeconds +=
            std::chrono::duration<double>(Clock::now() - phaseStart).count();
    }
    return submitted;
}

} // namespace

Oot3dPicaAlphaTest DecodeOot3dPicaAlphaTest(uint32_t alphaTestRegister) {
    return {
        (alphaTestRegister & 1U) != 0U,
        static_cast<uint8_t>((alphaTestRegister >> 4U) & 7U),
        static_cast<uint8_t>((alphaTestRegister >> 8U) & 0xFFU),
    };
}

bool SubmitOot3dPicaVulkanDrawPlan(
    Oot3d::Renderer::PicaRenderBackend& renderingApi,
    const Oot3dPicaVulkanDrawPlan& plan, std::string* error,
    uint64_t renderTargetNamespace,
    const Oot3dPicaVulkanDrawOverrides* overrides,
    Oot3dPicaVulkanDrawBridgeTiming* timing) {
    return WithOot3dPicaVulkanDrawView(
        plan, error, renderTargetNamespace, overrides, timing, true,
        [&](const Oot3d::Renderer::PicaDrawView& draw) {
            return renderingApi.SubmitPicaDraw(draw, error);
        });
}

bool PrepareOot3dPicaVulkanSequenceDraw(
    Oot3d::Renderer::PicaRenderBackend& renderingApi,
    const Oot3dPicaVulkanDrawPlan& plan, std::string* error,
    uint64_t renderTargetNamespace,
    const Oot3dPicaVulkanDrawOverrides* overrides) {
    // Preparation consumers inspect more than shadow alpha testing: grass
    // classifies explicit/twin sources and evaluates alpha-blended overlays.
    // Preserve the same texture identities, payloads and TEV/uniform state as
    // submission, including opaque and non-alpha-tested transparent draws.
    return WithOot3dPicaVulkanDrawView(
        plan, error, renderTargetNamespace, overrides, nullptr, true,
        [&](const Oot3d::Renderer::PicaDrawView& draw) {
            return renderingApi.PreparePicaSequenceDraw(draw, error);
        });
}

bool SubmitOot3dPicaVulkanDisplayTransfer(
    Oot3d::Renderer::PicaRenderBackend& renderingApi,
    const Oot3dPicaDisplayTransferSubmission& submission,
    bool present, std::string* error, uint64_t renderTargetNamespace,
    bool materializeGuest,
    Oot3d::Renderer::PicaPresentationMode presentationMode) {
    const auto& transfer = submission.Transfer;
    Oot3d::Renderer::PicaDisplayTransferView view;
    view.CompletionId = submission.CompletionId;
    view.RenderTargetNamespace = renderTargetNamespace;
    view.InputPhysicalAddress = submission.InputPhysicalAddress;
    view.OutputPhysicalAddress = submission.OutputPhysicalAddress;
    view.InputLineOffset = submission.InputLineOffset;
    view.InputWidth = static_cast<uint16_t>(transfer.InputSize & 0xFFFFU);
    view.InputHeight = static_cast<uint16_t>(transfer.InputSize >> 16U);
    const uint16_t declaredOutputWidth =
        static_cast<uint16_t>(transfer.OutputSize & 0xFFFFU);
    const uint16_t declaredOutputHeight =
        static_cast<uint16_t>(transfer.OutputSize >> 16U);
    const uint32_t scaling = (transfer.Flags >> 24U) & 3U;
    view.OutputWidth = static_cast<uint16_t>(
        declaredOutputWidth >> (scaling != 0U ? 1U : 0U));
    view.OutputHeight = static_cast<uint16_t>(
        declaredOutputHeight >> (scaling == 2U ? 1U : 0U));
    view.Flags = transfer.Flags;
    view.TextureCopyBytes = transfer.TextureCopyBytes;
    view.AfterDrawSubmissionId = submission.AfterDrawSubmissionId;
    view.MaterializeGuest = materializeGuest;
    if (transfer.TextureCopyBytes != 0U) {
        view.OutputWidth = declaredOutputWidth;
        view.OutputHeight = declaredOutputHeight;
    }
    view.Present = present;
    view.PresentationMode = presentationMode;
    return renderingApi.SubmitPicaDisplayTransfer(view, error);
}

bool ClearOot3dPicaVulkanRenderTarget(
    Oot3d::Renderer::PicaRenderBackend& renderingApi,
    uint64_t renderTargetNamespace,
    uint32_t colorPhysicalAddress, std::string* error) {
    return renderingApi.ClearPicaRenderTarget(
        renderTargetNamespace, colorPhysicalAddress, error);
}

bool SubmitOot3dPicaVulkanMemoryFill(
    Oot3d::Renderer::PicaRenderBackend& renderingApi,
    const Oot3dPicaMemoryFillSubmission& submission,
    std::string* error, uint64_t renderTargetNamespace) {
    Oot3d::Renderer::PicaMemoryFillView view;
    view.RenderTargetNamespace = renderTargetNamespace;
    view.StartPhysicalAddress = submission.StartPhysicalAddress;
    view.EndPhysicalAddress = submission.EndPhysicalAddress;
    view.Value = submission.Value;
    view.Control = submission.Control;
    return renderingApi.SubmitPicaMemoryFill(view, error);
}

} // namespace Oot3dNativeGame
