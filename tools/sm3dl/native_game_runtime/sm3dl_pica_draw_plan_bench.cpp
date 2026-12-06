// Host benchmark for PICA draw plan construction and the per-draw capture,
// deferred placeholder, resolution, uniform packing and sampling pipeline.
//
// Commands (Release build outside the repository):
//   cmake -S . -B ~/build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release \
//     -DSM3DL_ENABLE_VULKAN_RENDERER=OFF -DTHREE_DS_RECOMP_ENABLE_SSSR=OFF \
//     -DTHREE_DS_RECOMP_ENABLE_CACAO=OFF
//   ninja -C ~/build-bench sm3dl_pica_draw_plan_bench
//   ~/build-bench/sm3dl_pica_draw_plan_bench --plans=20000
//
// With copy_callers.c (compile with -mstringop-strategy=libcall so x86 GCC
// emits library calls for struct copies/clears as AArch64 does):
//   gcc -O2 -fPIC -shared -fno-builtin -o ~/build-copies/copy_callers.so \
//     port/copy-callers/copy_callers.c -lpthread
//   cmake -S . -B ~/build-copies -G Ninja -DCMAKE_BUILD_TYPE=Release \
//     "-DCMAKE_CXX_FLAGS=-mstringop-strategy=libcall -fno-builtin-memcpy -fno-builtin-memmove -fno-builtin-memset -g1 -fno-pie" \
//     -DCMAKE_EXE_LINKER_FLAGS=-no-pie -DSM3DL_ENABLE_VULKAN_RENDERER=OFF \
//     -DTHREE_DS_RECOMP_ENABLE_SSSR=OFF -DTHREE_DS_RECOMP_ENABLE_CACAO=OFF
//   ninja -C ~/build-copies sm3dl_pica_draw_plan_bench
//   LD_PRELOAD=~/build-copies/copy_callers.so MM_START_SECONDS=1 \
//     MM_OUT=/tmp/gx_copies.txt \
//     ~/build-copies/sm3dl_pica_draw_plan_bench --mode=gx --plans=10000
//   port/copy-callers/report.sh /tmp/gx_copies.txt ~/build-copies/sm3dl_pica_draw_plan_bench 25
#include "ctr_single_screen.h"
#include "sm3dl_native_a32_memory.h"
#include "sm3dl_native_pica_deferred_plan.h"
#include "sm3dl_native_pica_vulkan_bridge.h"
#include "pica_vertex_program_test_assembler.h"

#include <array>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Sm3dlNativeGame {

struct CtrSingleScreenMeasureTestHook {
    static CtrSingleScreenComposer::NdcBounds MeasureNdc(
        const CtrSingleScreenComposer& composer,
        const std::array<uint32_t, 0x300>& registers,
        const Sm3dlPicaShaderState& shader,
        const std::array<std::array<float, 4>, 96>& floatUniforms,
        const std::array<std::array<float, 4>, 16>& defaultAttrs,
        bool indexed,
        const Sm3dlPicaDecodedDrawState& state,
        bool cornersOnly,
        bool allowFarProbe = true) {
        const CtrSingleScreenComposer::DrawView view{
            registers, shader, floatUniforms, defaultAttrs, indexed, nullptr};
        return composer.MeasureNdc(view, state, cornersOnly, allowFarProbe);
    }
    static void AdvanceFrame(CtrSingleScreenComposer& composer) noexcept {
        ++composer.mStats.Frames;
    }
    static uint64_t Hits(const CtrSingleScreenComposer& composer) noexcept {
        return composer.mMeasureMemoHits;
    }
    static uint64_t Misses(const CtrSingleScreenComposer& composer) noexcept {
        return composer.mMeasureMemoMisses;
    }
    static uint64_t MeasureEvaluations(const CtrSingleScreenComposer& composer) noexcept {
        return composer.mEvaluations[0];
    }
};

} // namespace Sm3dlNativeGame

namespace {

using namespace Sm3dlNativeGame;
using Clock = std::chrono::steady_clock;

[[noreturn]] void Fail(std::string_view message,
                       std::source_location loc = std::source_location::current()) {
    std::fprintf(stderr, "sm3dl_pica_draw_plan_bench:%u: %.*s\n",
                 loc.line(), static_cast<int>(message.size()), message.data());
    std::exit(1);
}

void Require(bool condition, std::string_view message,
             std::source_location loc = std::source_location::current()) {
    if (!condition) Fail(message, loc);
}

void Require(bool condition, const std::string& message,
             std::source_location loc = std::source_location::current()) {
    if (!condition) Fail(std::string_view(message), loc);
}

void Require(bool condition, const char* message,
             std::source_location loc = std::source_location::current()) {
    if (!condition) Fail(std::string_view(message), loc);
}

class NullRenderBackend final : public Sm3dl::Renderer::PicaRenderBackend {
  public:
    uint64_t Draws = 0;
    uint64_t UniformBytesSeen = 0;

    bool SubmitPicaDraw(const Sm3dl::Renderer::PicaDrawView& draw,
                        std::string*) override {
        ++Draws;
        UniformBytesSeen += draw.VertexUniformBytes.size() +
                            draw.FragmentUniformBytes.size();
        if (!draw.FragmentUniformBytes.empty()) {
            Sink ^= draw.FragmentUniformBytes[0] ^
                    draw.FragmentUniformBytes[draw.FragmentUniformBytes.size() - 1U];
        }
        return true;
    }

    bool SubmitPicaDisplayTransfer(
        const Sm3dl::Renderer::PicaDisplayTransferView&, std::string*) override {
        return true;
    }

    bool ClearPicaRenderTarget(uint64_t, uint32_t, std::string*) override {
        return true;
    }

    bool SubmitPicaMemoryFill(
        const Sm3dl::Renderer::PicaMemoryFillView&, std::string*) override {
        return true;
    }

    uint8_t Sink = 0;
};

struct SharedFixtureAssets {
    std::shared_ptr<const Sm3dlPicaLightingLutState> LightingLuts;
    std::shared_ptr<const std::vector<uint8_t>> IndexBytes;
    std::shared_ptr<const std::vector<uint8_t>> VertexBytes;
    std::shared_ptr<const std::vector<uint8_t>> TextureBytes;
    uint64_t TextureHash = 0;

    SharedFixtureAssets() {
        auto luts = std::make_shared<Sm3dlPicaLightingLutState>();
        for (size_t table = 0; table < Sm3dlPicaLightingLutState::TableCount; ++table) {
            for (size_t i = 0; i < Sm3dlPicaLightingLutState::EntryCount; ++i) {
                luts->Entry(table, i) =
                    static_cast<uint32_t>((i * 16U) & 0xFFFU) |
                    (static_cast<uint32_t>((table + 1U) & 0x7FFU) << 12U);
            }
        }
        luts->ContentHash = ComputeSm3dlPicaLightingLutContentHash(*luts);
        luts->ContentHashAvailable = true;
        LightingLuts = std::move(luts);

        IndexBytes = std::make_shared<const std::vector<uint8_t>>(
            std::vector<uint8_t>{0U, 1U, 2U, 2U, 1U, 3U});
        std::vector<uint8_t> vertices(4U * 24U, 0U);
        for (size_t i = 0; i < vertices.size(); ++i) {
            vertices[i] = static_cast<uint8_t>((i * 17U + 3U) & 0xFFU);
        }
        VertexBytes = std::make_shared<const std::vector<uint8_t>>(std::move(vertices));

        std::vector<uint8_t> tex(16U * 16U * 4U, 0x7FU);
        for (size_t i = 0; i < tex.size(); ++i) {
            tex[i] = static_cast<uint8_t>((i * 29U + 11U) & 0xFFU);
        }
        TextureHash = HashSm3dlPicaSnapshot(tex);
        TextureBytes = std::make_shared<const std::vector<uint8_t>>(std::move(tex));
    }
};

Sm3dlPicaDrawSubmission MakeSyntheticSubmission(
    const SharedFixtureAssets& assets, const Sm3dlPicaDrawPacket& basePacket,
    uint64_t id, bool textured, bool lit) {
    Sm3dlPicaDrawSubmission sub;
    sub.Id = id;
    sub.MinimumVertexIndex = 0U;
    sub.MaximumVertexIndex = 3U;
    sub.Packet = basePacket;
    sub.Packet.Indexed = true;
    sub.Packet.CommandListAddress = 0x14002000U + static_cast<uint32_t>((id & 7U) * 0x40U);
    sub.Packet.CommandListOffsetWords = static_cast<uint32_t>(0x20U + (id & 15U) * 2U);
    sub.Packet.CompositionDomain = Sm3dlPicaCompositionDomain::Scene;
    sub.Packet.Composition.Layer = Sm3dlPicaCompositionLayer::OpaqueWorld;
    sub.Packet.Composition.Provenance = Sm3dlPicaCompositionProvenance::NativeCmbDrawPass;
    sub.Packet.Composition.TemporalIdentity = {1U, static_cast<uint32_t>(id & 3U), 0U, 1U};
    sub.Packet.VertexShader.FloatUniforms[0] = {
        1.0F + static_cast<float>(id & 15U) * 0.0625F, 0.0F, 0.0F, 0.25F};
    sub.Packet.VertexShader.FloatUniforms[86] = {1.0F, 0.0F, 0.0F, 0.0F};
    sub.Packet.VertexShader.FloatUniforms[87] = {0.0F, 1.0F, 0.0F, 0.0F};
    sub.Packet.VertexShader.FloatUniforms[88] = {0.0F, 0.0F, 1.0F, -0.5F};
    sub.Packet.VertexShader.FloatUniforms[89] = {0.0F, 0.0F, -1.0F, 0.0F};
    sub.Packet.Registers[0x04FU] = 2U;
    sub.Packet.Registers[0x050U] = 0x03020100U;
    sub.Packet.Registers[0x051U] = 0x0D0C0908U;
    sub.Packet.Registers[0x2BDU] = 3U;
    sub.Packet.Registers[0x080U] = textured ? 1U : 0U;
    sub.Packet.Registers[0x0C0U] = textured ? 0x00030003U : 0x000E000EU;
    sub.Packet.Registers[0x0C3U] = 0xFF806040U + static_cast<uint32_t>(id & 0xFFU);
    sub.Packet.Registers[0x0E0U] = 0x00000005U;
    sub.Packet.Registers[0x0E1U] = 0x00406080U;
    sub.Packet.Registers[0x104U] = 0x00001061U;
    sub.Packet.LightingLuts = assets.LightingLuts;

    if (lit) {
        sub.Packet.Registers[0x08FU] = 1U;
        sub.Packet.Registers[0x1C0U] = (0x20U << 20U) | (0x20U << 10U) | 0x20U;
        sub.Packet.Registers[0x1C2U] = 1U;
        sub.Packet.Registers[0x1C3U] = 0x00000020U;
        sub.Packet.Registers[0x1C4U] = 0U;
        sub.Packet.Registers[0x1C6U] = 0U;
        sub.Packet.Registers[0x1D0U] = 0U;
        sub.Packet.Registers[0x1D1U] = 0x00210410U;
        sub.Packet.Registers[0x1D2U] = 0U;
        sub.Packet.Registers[0x1D9U] = 0x76543210U;
        for (size_t l = 0; l < 2U; ++l) {
            const size_t base = 0x140U + l * 0x10U;
            sub.Packet.Registers[base + 0U] = (0xFFU << 20U) | (0xCCU << 10U) | 0x88U;
            sub.Packet.Registers[base + 1U] = (0x40U << 20U) | (0x40U << 10U) | 0x40U;
            sub.Packet.Registers[base + 2U] = (0xEEU << 20U) | (0xEEU << 10U) | 0xEEU;
            sub.Packet.Registers[base + 3U] = (0x10U << 20U) | (0x10U << 10U) | 0x10U;
            sub.Packet.Registers[base + 4U] = 0x3C003C00U;
            sub.Packet.Registers[base + 5U] = 0x3C00U;
            sub.Packet.Registers[base + 9U] = 1U;
        }
    }

    auto& state = sub.State;
    state.Framebuffer.ColorPhysicalAddress = 0x1F000000U;
    state.Framebuffer.DepthPhysicalAddress = 0x1F100000U;
    state.Framebuffer.Width = 400U;
    state.Framebuffer.Height = 240U;
    state.Framebuffer.ColorWriteEnabled = true;
    state.Framebuffer.DepthStencilWriteEnabled = true;
    state.Viewport.HalfWidth = 200.0F;
    state.Viewport.HalfHeight = 120.0F;
    state.Viewport.DepthRange = -1.0F;
    state.Viewport.NearPlane = 0.0F;
    state.Viewport.ZBuffering = true;
    state.VertexInput.Indexed = true;
    state.VertexInput.IndicesAre16Bit = false;
    state.VertexInput.VertexCount = 6U;
    state.VertexInput.AttributeCount = 2U;
    state.VertexInput.Attributes[0] = {Sm3dlPicaVertexFormat::Float, 3U, false};
    state.VertexInput.Attributes[1] = {Sm3dlPicaVertexFormat::Float, 3U, false};
    state.VertexInput.Loaders[0].ByteStride = 24U;
    state.VertexInput.Loaders[0].ComponentCount = 2U;
    state.VertexInput.Loaders[0].Components[0] = 0U;
    state.VertexInput.Loaders[0].Components[1] = 1U;
    state.ShaderInterface.OutputMask = 3U;
    state.ShaderInterface.InputRegisterByAttribute[0] = 0U;
    state.ShaderInterface.InputRegisterByAttribute[1] = 1U;
    state.OutputMerger.ColorWriteMask = 0xFU;
    state.OutputMerger.Depth.TestEnabled = true;
    state.OutputMerger.Depth.WriteEnabled = true;

    Sm3dlPicaResourceSnapshot indices;
    indices.Kind = Sm3dlPicaResourceKind::IndexBuffer;
    indices.PhysicalAddress = 0x14100000U;
    indices.SharedBytes = assets.IndexBytes;
    indices.ContentVersion = 1U;
    indices.ContentVersionAvailable = true;
    sub.Resources.push_back(std::move(indices));

    Sm3dlPicaResourceSnapshot vertices;
    vertices.Kind = Sm3dlPicaResourceKind::VertexLoader;
    vertices.Slot = 0U;
    vertices.PhysicalAddress = 0x14101000U;
    vertices.SharedBytes = assets.VertexBytes;
    vertices.ContentVersion = 2U;
    vertices.ContentVersionAvailable = true;
    sub.Resources.push_back(std::move(vertices));

    if (textured) {
        state.Textures[0].Enabled = true;
        state.Textures[0].Width = 16U;
        state.Textures[0].Height = 16U;
        state.Textures[0].Format = 0U;
        state.Textures[0].PhysicalAddress = 0x18000000U;
        Sm3dlPicaResourceSnapshot texture;
        texture.Kind = Sm3dlPicaResourceKind::Texture;
        texture.Slot = 0U;
        texture.PhysicalAddress = 0x18000000U;
        texture.SharedBytes = assets.TextureBytes;
        texture.ContentHash = assets.TextureHash;
        texture.ContentHashAvailable = true;
        texture.BaseLevelContentHash = assets.TextureHash;
        texture.BaseLevelContentHashAvailable = true;
        sub.Resources.push_back(std::move(texture));
    }
    return sub;
}

void WaitForCopyCallersIfEnabled() {
    if (const char* start = std::getenv("MM_START_SECONDS")) {
        const int seconds = std::atoi(start);
        const int waitMs = (seconds > 0 ? seconds * 1000 : 0) + 150;
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
    } else if (std::getenv("MM_OUT") != nullptr) {
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }
}

void RunPlanBenchmark(size_t totalPlans, bool copyCallersMode) {
    SharedFixtureAssets assets;
    Sm3dlPicaDrawPacket basePacket;
    basePacket.VertexShader.Program[0] = 0x88000000U;
    basePacket.VertexShader.ProgramWordCount = 1U;
    basePacket.VertexShader.SwizzleWordCount = 1U;
    for (size_t i = 0; i < basePacket.FogLut.size(); ++i) {
        basePacket.FogLut[i] = static_cast<uint32_t>((i * 16U) << 13U);
    }

    const std::array<Sm3dlPicaDrawSubmission, 4> templates{
        MakeSyntheticSubmission(assets, basePacket, 1U, false, false),
        MakeSyntheticSubmission(assets, basePacket, 2U, true, false),
        MakeSyntheticSubmission(assets, basePacket, 3U, false, true),
        MakeSyntheticSubmission(assets, basePacket, 4U, true, true),
    };
    constexpr std::array<const char*, 4> kNames{
        "untextured_unlit",
        "textured_unlit",
        "untextured_lit",
        "textured_lit",
    };

    Sm3dlPicaVulkanShaderSourceCache cache;
    cache.UberFragments = true;
    Sm3dlPicaVulkanDrawPlan plan;
    std::string error;

    // Warm the shader, structural, fixed-binding and lighting caches.
    for (size_t round = 0; round < 4U; ++round) {
        for (size_t k = 0; k < templates.size(); ++k) {
            auto sub = templates[k];
            sub.Id = 100U + round * 4U + k;
            Require(BuildSm3dlPicaVulkanDrawPlanAndConsumeResources(
                        sub, plan, &error, &cache),
                    error);
        }
    }

    if (!copyCallersMode) {
        const size_t perKind = std::max<size_t>(totalPlans / 4U, 1000U);
        for (size_t k = 0; k < templates.size(); ++k) {
            std::vector<Sm3dlPicaDrawSubmission> inputs;
            inputs.reserve(64U);
            for (size_t i = 0; i < 64U; ++i) {
                auto sub = templates[k];
                sub.Id = 1000U + i;
                sub.Packet.VertexShader.FloatUniforms[0][3] = static_cast<float>(i) * 0.125F;
                inputs.push_back(std::move(sub));
            }
            const auto t0 = Clock::now();
            uint64_t sink = 0;
            for (size_t i = 0; i < perKind; ++i) {
                Sm3dlPicaDrawSubmission sub = inputs[i & 63U];
                Require(BuildSm3dlPicaVulkanDrawPlan(sub, plan, &error, &cache), error);
                sink ^= plan.VertexShader.StateKey ^ plan.FragmentShader.StateKey;
            }
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                Clock::now() - t0)
                                .count();
            std::printf("plan_kind %-18s %8.1f ns/plan  (%zu plans, sink=%llx)\n",
                        kNames[k], static_cast<double>(ns) / static_cast<double>(perKind),
                        perKind, static_cast<unsigned long long>(sink & 0xFFFFULL));
        }
    }

    // Prepare the exact submissions outside the measured window so MM_OUT sees
    // only BuildSm3dlPicaVulkanDrawPlanAndConsumeResources.
    std::vector<Sm3dlPicaDrawSubmission> batchSubs;
    batchSubs.reserve(totalPlans);
    for (size_t i = 0; i < totalPlans; ++i) {
        auto sub = templates[i & 3U];
        sub.Id = 10000U + i;
        sub.Packet.VertexShader.FloatUniforms[0][3] = static_cast<float>(i & 63U) * 0.0625F;
        batchSubs.push_back(std::move(sub));
    }

    WaitForCopyCallersIfEnabled();
    const auto start = Clock::now();
    uint64_t sink = 0;
    for (size_t i = 0; i < totalPlans; ++i) {
        Require(BuildSm3dlPicaVulkanDrawPlanAndConsumeResources(
                    batchSubs[i], plan, &error, &cache),
                error);
        sink ^= plan.GeometryIdentity ^ plan.FragmentShader.StateKey;
    }
    const auto elapsedNs =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start)
            .count();
    std::printf("plan_mixed                   %8.1f ns/plan  (%zu plans, sizeof(Plan)=%zu, sink=%llx)\n",
                static_cast<double>(elapsedNs) / static_cast<double>(totalPlans),
                totalPlans, sizeof(Sm3dlPicaVulkanDrawPlan),
                static_cast<unsigned long long>(sink & 0xFFFFULL));

    // Realistic 140-draw scene working set (World 3-2 scale: 48 fragment
    // structural variants, 40 raster variants, 96 geometry identities, 12
    // custom default-attribute fixed bindings) to measure L1 cache pressure.
    if (!copyCallersMode) {
        constexpr size_t kSceneDraws = 140U;
        std::vector<Sm3dlPicaDrawSubmission> sceneTemplate;
        sceneTemplate.reserve(kSceneDraws);
        constexpr std::array<uint32_t, 4> kTevSources{0x0U, 0x1U, 0x3U, 0xEU};
        constexpr std::array<uint32_t, 3> kTevModes{0U, 1U, 2U};
        for (size_t d = 0; d < kSceneDraws; ++d) {
            auto sub = templates[d & 3U];
            sub.Id = 50000U + d;
            // 48 distinct fragment structural states.
            const size_t fVar = d % 48U;
            const uint32_t srcA = kTevSources[fVar & 3U];
            const uint32_t srcB = kTevSources[(fVar >> 2U) & 3U];
            const uint32_t mode = kTevModes[(fVar >> 4U) % 3U];
            sub.Packet.Registers[0x0C0U] =
                (srcA) | (srcB << 4U) | (0xEU << 8U) |
                (srcA << 16U) | (srcB << 20U) | (0xEU << 24U);
            sub.Packet.Registers[0x0C2U] = mode | (mode << 16U);
            // 40 distinct raster states (cull + depth/color write + blend).
            const size_t rVar = d % 40U;
            sub.State.CullMode =
                static_cast<Sm3dlPicaCullMode>(rVar % 3U);
            sub.State.OutputMerger.Depth.WriteEnabled = (rVar & 4U) != 0U;
            sub.State.OutputMerger.ColorWriteMask =
                static_cast<uint8_t>(0x0FU - (rVar & 3U));
            sub.State.OutputMerger.Blend.Enabled = (rVar & 8U) != 0U;
            sub.Packet.Registers[0x101U] =
                0x00000010U | (static_cast<uint32_t>(rVar % 5U) << 8U);
            // 96 distinct geometry identities (distinct VBO physical addresses).
            const size_t gVar = d % 96U;
            for (auto& res : sub.Resources) {
                if (res.Kind == Sm3dlPicaResourceKind::VertexLoader) {
                    res.PhysicalAddress =
                        0x14101000U + static_cast<uint32_t>(gVar) * 0x100U;
                }
            }
            // 12 distinct custom default-attribute fixed bindings.
            const size_t defVar = d % 12U;
            sub.Packet.DefaultAttributes[1] = {
                static_cast<float>(defVar) * 0.1F, 0.5F, 0.25F, 1.0F};
            sceneTemplate.push_back(std::move(sub));
        }
        Sm3dlPicaVulkanShaderSourceCache sceneCache;
        sceneCache.UberFragments = true;
        // Warm all 140 draws once.
        for (size_t d = 0; d < kSceneDraws; ++d) {
            Require(BuildSm3dlPicaVulkanDrawPlan(
                        sceneTemplate[d], plan, &error, &sceneCache),
                    error);
        }
        const size_t sceneFrames = std::max<size_t>(totalPlans / kSceneDraws, 50U);
        const auto s0 = Clock::now();
        uint64_t sceneSink = 0U;
        for (size_t f = 0; f < sceneFrames; ++f) {
            for (size_t d = 0; d < kSceneDraws; ++d) {
                Require(BuildSm3dlPicaVulkanDrawPlan(
                            sceneTemplate[d], plan, &error, &sceneCache),
                        error);
                sceneSink ^= plan.GeometryIdentity ^ plan.CanonicalIdentity.PipelineId;
            }
        }
        const auto sceneNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - s0)
                .count();
        const size_t sceneTotal = sceneFrames * kSceneDraws;
        std::printf("plan_scene (140d/48f/40r/96g)%8.1f ns/plan  (%zu plans, sizeof(Cache)=%zu, sink=%llx)\n",
                    static_cast<double>(sceneNs) / static_cast<double>(sceneTotal),
                    sceneTotal, sizeof(Sm3dlPicaVulkanShaderSourceCache),
                    static_cast<unsigned long long>(sceneSink & 0xFFFFULL));
    }
}

// Exercises graphics worker command list + jump + LUT run + packet capture,
// game-thread in-place deferred placeholder + FinishFrames, plan build +
// resolution, uniform packing into PicaDrawView and 60 Hz frame sampling.
void RunPipelineBenchmark(size_t totalDraws) {
    constexpr uint32_t kGuestBase = 0x14000000U;
    constexpr uint32_t kPhysBase = 0x20000000U;
    constexpr size_t kRamBytes = 512U * 1024U;
    std::vector<uint8_t> ram(kRamBytes, 0U);

    // Populate vertex buffer at +0x1000, index buffer at +0x2000, texture at +0x4000,
    // small jump command list at +0x8000, larger jump command list at +0x10000.
    const std::array<float, 24> verts{
        -0.5F, -0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
         0.5F, -0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
        -0.5F,  0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
         0.5F,  0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
    };
    std::memcpy(ram.data() + 0x1000U, verts.data(), sizeof(verts));
    const std::array<uint8_t, 8> idx{0U, 1U, 2U, 2U, 1U, 3U, 0U, 0U};
    std::memcpy(ram.data() + 0x2000U, idx.data(), idx.size());
    for (size_t i = 0; i < 1024U; ++i) {
        ram[0x4000U + i] = static_cast<uint8_t>((i * 13U + 7U) & 0xFFU);
    }

    auto buildDrawJumpWords = [](size_t paddingPairs, uint32_t colorSeed, bool textured, bool lit) {
        std::vector<uint32_t> w;
        auto writeReg = [&](uint16_t reg, uint32_t val) {
            w.push_back(val);
            w.push_back(0x000F0000U | reg);
        };
        // Float uniform 0 write (float32 mode)
        writeReg(0x2C0U, 0x80000000U);
        w.push_back(0x3F800000U);
        w.push_back(0x803F02C1U);
        w.push_back(0x00000000U);
        w.push_back(0x00000000U);
        w.push_back(colorSeed);
        // Lighting LUT short run (8 words) to exercise mPendingLutWords
        writeReg(0x1C5U, 0U);
        w.push_back(0x00100100U);
        w.push_back(0x007F01C8U);
        for (uint32_t i = 1; i < 8U; ++i) w.push_back(0x00100100U + i * 16U);
        if ((w.size() & 1U) != 0U) w.push_back(0U);
        for (size_t p = 0; p < paddingPairs; ++p) {
            writeReg(0x0C4U, colorSeed ^ static_cast<uint32_t>(p));
        }
        writeReg(0x080U, textured ? 1U : 0U);
        writeReg(0x0C0U, textured ? 0x00030003U : 0x000E000EU);
        writeReg(0x0C3U, 0xFF4080C0U ^ colorSeed);
        writeReg(0x08FU, lit ? 1U : 0U);
        // Trigger indexed draw (0x22F) and align to 8-byte command boundary.
        writeReg(0x22FU, 1U);
        if ((w.size() & 1U) != 0U) w.push_back(0U);
        return w;
    };

    const auto jumpSmall = buildDrawJumpWords(4U, 0x3E800000U, true, true);
    const auto jumpLarge = buildDrawJumpWords(160U, 0x3F000000U, false, false);
    std::memcpy(ram.data() + 0x8000U, jumpSmall.data(), jumpSmall.size() * sizeof(uint32_t));
    std::memcpy(ram.data() + 0x10000U, jumpLarge.data(), jumpLarge.size() * sizeof(uint32_t));

    Sm3dlPicaPhysicalMemoryView memView(
        {Sm3dlPicaPhysicalMemoryRegion{kPhysBase, kGuestBase, kRamBytes}},
        [&](uint32_t guestAddr, size_t size) -> std::span<const uint8_t> {
            if (guestAddr < kGuestBase) return {};
            const size_t off = guestAddr - kGuestBase;
            if (off + size > ram.size()) return {};
            return {ram.data() + off, size};
        },
        {}, {}, true);

    Sm3dlNativePicaSubmissionQueue queue(memView, true);
    queue.SetLeanCapture(true);
    Sm3dlNativePicaFrontend frontend(&queue);
    frontend.SetInPlaceDrawPackets(true);
    frontend.SetCommandBufferReader(MakeSm3dlPicaCommandBufferReader(memView));
    frontend.SetCommandBufferViewReader(MakeSm3dlPicaCommandBufferViewReader(memView));

    std::string error;
    // Initialize static PICA pipeline state once.
    {
        std::vector<uint32_t> init;
        auto wr = [&](uint16_t reg, uint32_t val) {
            init.push_back(val);
            init.push_back(0x000F0000U | reg);
        };
        // Vertex program: END (0x88000000) + swizzle 0
        wr(0x2CBU, 0U);
        wr(0x2CCU, 0x88000000U);
        wr(0x2D5U, 0U);
        wr(0x2D6U, 0U);
        wr(0x2BAU, 0U);
        wr(0x04FU, 2U);
        wr(0x050U, 0x03020100U);
        wr(0x051U, 0x0D0C0908U);
        wr(0x2B9U, 1U);
        wr(0x2BAU, 0U);
        wr(0x2BBU, 0x00000010U);
        wr(0x2BDU, 3U);
        // Framebuffer 400x240 at 0x20020000
        wr(0x116U, 0x00000002U);
        wr(0x117U, (kPhysBase + 0x30000U) >> 3U);
        wr(0x11DU, (kPhysBase + 0x20000U) >> 3U);
        wr(0x11EU, (240U << 12U) | 399U);
        wr(0x06EU, 0x0000018FU);
        // Viewport 400x240 (float24: 200.0 = 0x434800 -> 0x42C800? use valid non-zero)
        wr(0x041U, 0x3F6400U);
        wr(0x043U, 0x3F3C00U);
        wr(0x048U, 0U);
        wr(0x04DU, 1U);
        wr(0x107U, 0x00001F01U);
        // Vertex loader: base kPhysBase, loader 0 at +0x1000, 2 float3 attributes, 6 indexed vertices at +0x2000
        wr(0x200U, kPhysBase >> 3U);
        wr(0x201U, 0x000000AAU);
        wr(0x202U, 1U << 28U);
        wr(0x203U, 0x1000U);
        wr(0x204U, 0x00000010U);
        wr(0x205U, (24U << 16U) | (2U << 28U));
        wr(0x227U, 0x2000U);
        wr(0x228U, 6U);
        wr(0x25EU, 0x00000100U);
        // Texture 0 at kPhysBase + 0x4000 (16x16 RGBA8)
        wr(0x082U, (16U << 16U) | 16U);
        wr(0x085U, (kPhysBase + 0x4000U) >> 3U);
        wr(0x08EU, 0U);
        // Lighting setup (2 lights, env config 0)
        wr(0x1C2U, 1U);
        wr(0x1C3U, 0U);
        wr(0x1D9U, 0x76543210U);
        for (uint32_t t = 0; t < 6U; ++t) {
            wr(0x1C5U, t << 8U);
            for (uint32_t i = 0; i < 256U; ++i) wr(0x1C8U, (i * 16U) & 0xFFFU);
        }
        Sm3dlGspCommandPacket cmd{};
        cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::SubmitCommandList);
        cmd.Parameters[0] = kGuestBase + 0x7000U;
        cmd.Parameters[1] = static_cast<uint32_t>(init.size() * sizeof(uint32_t));
        Require(frontend.SubmitGspCommand(cmd, init, &error), error);
    }

    constexpr size_t kDrawsPerFrame = 20U;
    const size_t framesCount = std::max<size_t>(totalDraws / kDrawsPerFrame, 2U);
    const size_t measuredDraws = framesCount * kDrawsPerFrame;

    // Two alternating command lists that jump via CMDBUF_JUMP0 to jumpSmall / jumpLarge.
    auto makeJumpKick = [&](uint32_t physAddr, size_t wordCount) {
        std::array<uint32_t, 6> kick{
            static_cast<uint32_t>((wordCount * sizeof(uint32_t)) / 8U), 0x000F0238U,
            physAddr >> 3U, 0x000F023AU,
            1U, 0x000F023CU,
        };
        return kick;
    };
    const auto kickSmall = makeJumpKick(kPhysBase + 0x8000U, jumpSmall.size());
    const auto kickLarge = makeJumpKick(kPhysBase + 0x10000U, jumpLarge.size());

    Sm3dlPicaVulkanShaderSourceCache shaderCache;
    shaderCache.UberFragments = true;
    Sm3dlPicaDeferredPlanBuilder planBuilder(shaderCache);
    planBuilder.Configure(true, false);
    Sm3dlPicaVisualFrameAccumulator accumulator;
    NullRenderBackend backend;

    std::vector<Sm3dlPicaDrawSubmission> drainedDraws;
    std::vector<Sm3dlPicaCompletionSubmission> drainedCompletions;
    std::vector<Sm3dlPicaDisplayTransferSubmission> drainedTransfers;
    std::vector<Sm3dlPicaMemoryFillSubmission> drainedFills;
    Sm3dlPicaVisualFrame previousFrame;
    bool havePreviousFrame = false;
    Sm3dlPicaVisualFrameViewSample sampledView;

    auto runOneFrame = [&](size_t frameIdx) {
        for (size_t d = 0; d < kDrawsPerFrame; ++d) {
            const bool useLarge = ((frameIdx + d) & 1U) != 0U;
            const auto& kick = useLarge ? kickLarge : kickSmall;
            Sm3dlGspCommandPacket cmd{};
            cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::SubmitCommandList);
            cmd.Parameters[0] = kGuestBase + 0x6000U;
            cmd.Parameters[1] = static_cast<uint32_t>(kick.size() * sizeof(uint32_t));
            Require(frontend.SubmitGspCommand(cmd, kick, &error), error);
        }
        queue.TakePendingAll(drainedDraws, drainedCompletions, drainedTransfers, drainedFills);
        drainedCompletions.clear();
        drainedTransfers.clear();
        drainedFills.clear();
        Require(drainedDraws.size() == kDrawsPerFrame, "unexpected drained draw count");

        auto batch = planBuilder.BeginBatch(drainedDraws);
        for (size_t d = 0; d < batch->Submissions.size(); ++d) {
            planBuilder.FillDeferredPlan(batch, d, accumulator.EmplaceDraw());
        }
        planBuilder.Publish(std::move(batch));

        Sm3dlPicaDisplayTransferSubmission top{};
        top.CompletionId = frameIdx + 1U;
        top.AfterDrawSubmissionId = (frameIdx + 2U) * kDrawsPerFrame + 100U;
        top.InputPhysicalAddress = kPhysBase + 0x20000U;
        top.OutputPhysicalAddress = kPhysBase + 0x40000U;
        auto closed = accumulator.FinishFrames(top, {});
        Require(closed.size() == 1U, "expected one closed visual frame");
        Require(ResolveSm3dlPicaDeferredVisualFrame(closed[0], &error), error);

        for (const auto& draw : closed[0].Draws) {
            Require(SubmitSm3dlPicaVulkanDrawPlan(backend, draw, &error), error);
        }
        if (havePreviousFrame) {
            Sm3dlPicaVisualTransitionStats stats;
            Require(AnalyzeAndSampleSm3dlPicaVisualFrameView(
                        previousFrame, closed[0], 0.5F, stats, sampledView),
                    "visual frame view sample failed");
            for (const auto& view : sampledView.Draws) {
                Sm3dlPicaVulkanDrawOverrides ov;
                if (view.VertexUniforms) ov.VertexUniforms = &*view.VertexUniforms;
                if (view.FragmentUniforms) ov.FragmentUniforms = &*view.FragmentUniforms;
                if (view.Viewport) ov.Viewport = &*view.Viewport;
                Require(SubmitSm3dlPicaVulkanDrawPlan(
                            backend, *view.BasePlan, &error, 0U, &ov),
                        error);
            }
        }
        previousFrame = std::move(closed[0]);
        havePreviousFrame = true;
    };

    // Warmup two frames so pools, caches and jump buffers reach steady state.
    runOneFrame(0U);
    runOneFrame(1U);

    WaitForCopyCallersIfEnabled();
    const auto start = Clock::now();
    for (size_t f = 0; f < framesCount; ++f) {
        runOneFrame(f + 2U);
    }
    const auto elapsedNs =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start)
            .count();
    std::printf("pipeline_full                %8.1f ns/draw  (%zu draws across %zu frames, backend_draws=%llu, sink=%u)\n",
                static_cast<double>(elapsedNs) / static_cast<double>(measuredDraws),
                measuredDraws, framesCount,
                static_cast<unsigned long long>(backend.Draws),
                static_cast<unsigned>(backend.Sink));
}

uint32_t EncodeFloat24Bench(float value) {
    if (value == 0.0F) return 0U;
    int exponent = 0;
    const float mantissa = std::frexp(std::fabs(value), &exponent);
    const auto fraction =
        static_cast<uint32_t>(std::lround((mantissa * 2.0F - 1.0F) * 65536.0F));
    const auto biased = static_cast<uint32_t>(exponent - 1 + 63);
    return (value < 0.0F ? 0x800000U : 0U) | (biased << 16U) | (fraction & 0xFFFFU);
}

std::array<uint32_t, 3> PackFloat24Vec(float x, float y, float z, float w) {
    const uint32_t fx = EncodeFloat24Bench(x);
    const uint32_t fy = EncodeFloat24Bench(y);
    const uint32_t fz = EncodeFloat24Bench(z);
    const uint32_t fw = EncodeFloat24Bench(w);
    return {
        (fw << 8U) | ((fz >> 16U) & 0xFFU),
        ((fz & 0xFFFFU) << 16U) | ((fy >> 8U) & 0xFFFFU),
        ((fy & 0xFFU) << 24U) | (fx & 0xFFFFFFU),
    };
}

// Exercises the graphics worker stack in isolation:
//   NativeA32Memory (two disjoint physical regions: FCRAM + VRAM)
//   -> Sm3dlPicaPhysicalMemoryView(memory, regions)
//   -> Sm3dlNativePicaFrontend (CMDBUF_JUMP0, float24 uniforms, LUT re-uploads,
//      default attributes, in-place draw packets)
//   -> CtrSingleScreenComposer (widescreen 16/15, Course lower scene, flat rows)
//   -> Sm3dlNativePicaSubmissionQueue (lean capture, geometry/texture caches)
void RunGxWorkerBenchmark(size_t totalDraws) {
    namespace Asm = PicaVertexProgramTestAssembler;
    constexpr uint32_t kFcramGuestBase = 0x14000000U;
    constexpr uint32_t kFcramPhysBase = 0x20000000U;
    constexpr uint32_t kFcramSize = 0x00400000U; // 4 MiB
    constexpr uint32_t kVramGuestBase = 0x1F000000U;
    constexpr uint32_t kVramPhysBase = 0x18000000U;
    constexpr uint32_t kVramSize = 0x00200000U; // 2 MiB

    constexpr uint32_t kVert3dOffset = 0x00001000U;
    constexpr uint32_t kIdx3dOffset = 0x00002000U;
    constexpr uint32_t kVert2dOffset = 0x00004000U;
    constexpr uint32_t kJumpBaseOffset = 0x00010000U;
    constexpr uint32_t kLeftFbOffsets[2] = {0x00100000U, 0x00180000U};
    constexpr uint32_t kLowerFbOffset = 0x00200000U;

    constexpr uint32_t kTexBaseOffset = 0x00010000U; // VRAM + 0x10000 (4 x 1 KiB)
    constexpr uint32_t kColorOffset = 0x00080000U;   // VRAM + 0x80000 (400x240 RGBA8)
    constexpr uint32_t kDepthOffset = 0x00100000U;   // VRAM + 0x100000
    constexpr uint32_t kTargetBytes = 240U * 400U * 4U;
    constexpr uint32_t kLowerInputOffset = kColorOffset + 80U * 240U * 4U;
    constexpr uint32_t kUpperTransferSize = 240U | (400U << 16U);
    constexpr uint32_t kLowerTransferSize = 240U | (320U << 16U);

    struct Rect {
        float Left, Top, Right, Bottom;
    };
    constexpr std::array<Rect, 10> kSprites{{
        {0.0F, 0.0F, 320.0F, 240.0F},   // 0: Backdrop (hidden)
        {0.0F, 0.0F, 320.0F, 43.0F},    // 1: StripBackground
        {10.0F, 8.0F, 95.0F, 36.0F},    // 2: LevelLabel
        {112.0F, 6.0F, 205.0F, 38.0F},  // 3: StarMedals
        {220.0F, 6.0F, 312.0F, 38.0F},  // 4: Lives
        {78.0F, 49.0F, 242.0F, 215.0F}, // 5: ReserveBox
        {105.0F, 110.0F, 215.0F, 144.0F}, // 6: ReserveCaption
        {4.0F, 180.0F, 60.0F, 236.0F},  // 7: CameraLeft
        {260.0F, 180.0F, 316.0F, 236.0F}, // 8: CameraRight
        {16.0F, 16.0F, 96.0F, 48.0F},   // 9: Upper HUD sprite
    }};
    constexpr uint32_t kSpriteUniformBase = 8U;

    NativeA32Memory memory;
    std::string error;
    Require(memory.MapRegion({"fcram", kFcramGuestBase, kFcramSize, true, false, {}}, &error), error);
    Require(memory.MapRegion({"vram", kVramGuestBase, kVramSize, true, false, {}}, &error), error);

    // 3D vertices (16 vertices x 24 bytes: float3 pos + float3 normal) & 8-bit indices (12).
    std::vector<float> verts3d;
    verts3d.reserve(16U * 6U);
    for (uint32_t i = 0; i < 16U; ++i) {
        verts3d.push_back((i & 1U) ? 0.5F : -0.5F);
        verts3d.push_back((i & 2U) ? 0.5F : -0.5F);
        verts3d.push_back(-2.0F - static_cast<float>(i >> 2U) * 0.25F);
        verts3d.push_back(0.0F);
        verts3d.push_back(0.0F);
        verts3d.push_back(1.0F);
    }
    Require(memory.WriteBytes(
                kFcramGuestBase + kVert3dOffset,
                {reinterpret_cast<const uint8_t*>(verts3d.data()), verts3d.size() * sizeof(float)}),
            "write 3d verts");
    const std::array<uint8_t, 24> idx3d{
        0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7,
        8, 9, 10, 10, 9, 11, 12, 13, 14, 14, 13, 15,
    };
    Require(memory.WriteBytes(kFcramGuestBase + kIdx3dOffset, idx3d), "write 3d indices");

    // 2D sprite vertices (10 sprites x 6 vertices x float3 = corner.xy + sprite index).
    std::vector<float> verts2d;
    verts2d.reserve(kSprites.size() * 6U * 3U);
    constexpr std::array<std::array<float, 2>, 6> kCorners{
        {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}, {0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}}};
    for (uint32_t s = 0; s < kSprites.size(); ++s) {
        for (const auto& c : kCorners) {
            verts2d.push_back(c[0]);
            verts2d.push_back(c[1]);
            verts2d.push_back(static_cast<float>(s));
        }
    }
    Require(memory.WriteBytes(
                kFcramGuestBase + kVert2dOffset,
                {reinterpret_cast<const uint8_t*>(verts2d.data()), verts2d.size() * sizeof(float)}),
            "write 2d verts");

    // 4 synthetic 16x16 RGBA8 textures in VRAM.
    for (uint32_t t = 0; t < 4U; ++t) {
        std::array<uint8_t, 1024> tex{};
        for (size_t i = 0; i < tex.size(); ++i) {
            tex[i] = static_cast<uint8_t>((i * 19U + t * 53U + 7U) & 0xFFU);
        }
        Require(memory.WriteBytes(kVramGuestBase + kTexBaseOffset + t * 0x1000U, tex), "write texture");
    }

    Sm3dlPicaPhysicalMemoryView memView(
        memory,
        {
            Sm3dlPicaPhysicalMemoryRegion{kFcramPhysBase, kFcramGuestBase, kFcramSize},
            Sm3dlPicaPhysicalMemoryRegion{kVramPhysBase, kVramGuestBase, kVramSize},
        });

    Sm3dlNativePicaSubmissionQueue queue(memView, true);
    queue.SetLeanCapture(true);
    queue.SetSubRectDisplayTransfers(false);
    queue.BindGuestWriteObservation(
        [&](uint32_t address, size_t size) { return memory.ObserveWrites(address, size); });

    CtrSingleScreenComposer composer(queue, memView);
    composer.SetWidescreenFactor(16.0F / 15.0F);
    composer.SetDropRightEye(true);

    Sm3dlNativePicaFrontend frontend(&composer);
    frontend.SetDiagnosticHistoryEnabled(false);
    frontend.SetInPlaceDrawPackets(true);
    frontend.SetCommandBufferReader(MakeSm3dlPicaCommandBufferReader(memView));
    frontend.SetCommandBufferViewReader(MakeSm3dlPicaCommandBufferViewReader(memView));

    auto appendReg = [](std::vector<uint32_t>& w, uint16_t reg, uint32_t val) {
        w.push_back(val);
        w.push_back(0x000F0000U | reg);
    };
    auto appendRun = [](std::vector<uint32_t>& w, uint16_t reg,
                        std::span<const uint32_t> vals, bool grouped = false) {
        if (vals.empty()) return;
        w.push_back(vals[0]);
        const uint32_t extra = static_cast<uint32_t>(vals.size() - 1U);
        w.push_back((grouped ? 0x80000000U : 0U) | (extra << 20U) | 0x000F0000U | reg);
        for (size_t i = 1; i < vals.size(); ++i) w.push_back(vals[i]);
        if ((w.size() & 1U) != 0U) w.push_back(0U);
    };
    auto appendFloat24Rows = [&](std::vector<uint32_t>& w, uint8_t startRow,
                                 std::span<const std::array<float, 4>> rows) {
        appendReg(w, 0x2C0U, startRow);
        std::vector<uint32_t> packed;
        packed.reserve(rows.size() * 3U);
        for (const auto& r : rows) {
            const auto p = PackFloat24Vec(r[0], r[1], r[2], r[3]);
            packed.insert(packed.end(), p.begin(), p.end());
        }
        appendRun(w, 0x2C1U, packed, false);
    };

    // Build shared shader program containing:
    //   entry 0  (8 words): 3D perspective shader using c86..c89 and c0..c2
    //   entry 16 (7 words): 2D sprite shader using c1, c2, c8+sprite
    const std::array<uint32_t, 11> swizzles{
        Asm::Descriptor("xyzw"),                               // 0
        Asm::Descriptor("xy", "yxyx", "xyzw", "zwzw"),         // 1
        Asm::Descriptor("x", "xyzw", "xyzw"),                  // 2
        Asm::Descriptor("y", "xyzw", "xyzw"),                  // 3
        Asm::Descriptor("z", "xyzw", "xyzw"),                  // 4
        Asm::Descriptor("w", "xyzw", "xyzw"),                  // 5
        Asm::Descriptor("x", "zzzz"),                          // 6
        Asm::Descriptor("xy", "xyzw", "zwzw", "xyzw"),         // 7
        Asm::Descriptor("xy", "yxyx", "xzxz", "ywyw"),         // 8
        Asm::Descriptor("zw"),                                 // 9
        Asm::Descriptor("xyzw"),                               // 10
    };
    std::array<uint32_t, 24> program{};
    program.fill(Asm::F2(Asm::END, 0, 0));
    // Entry 0: perspective 3D (DP4 O(0), C(86..89), R(0))
    program[0] = Asm::F1(Asm::MOV, Asm::R(0), Asm::C(3), 0, 0);
    program[1] = Asm::F1(Asm::MOV, Asm::R(1), Asm::C(4), 0, 0);
    program[2] = Asm::Mad(Asm::R(0), Asm::V(0), Asm::C(4), Asm::R(1), 1);
    program[3] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(86), Asm::R(0), 2);
    program[4] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(87), Asm::R(0), 3);
    program[5] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(88), Asm::R(0), 4);
    program[6] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(89), Asm::R(0), 5);
    program[7] = Asm::F2(Asm::END, 0, 0);
    // Entry 16: 2D sprite (MOVA + MOV + MAD + MAD)
    program[16] = Asm::F1(Asm::MOVA, 0, Asm::V(0), 0, 6);
    program[17] = Asm::F1(Asm::MOV, Asm::R(1), Asm::C(kSpriteUniformBase), 0, 0, Asm::A0X);
    program[18] = Asm::Mad(Asm::R(0), Asm::V(0), Asm::R(1), Asm::R(1), 7);
    program[19] = Asm::F1(Asm::MOV, Asm::R(3), Asm::C(1), 0, 0);
    program[20] = Asm::Mad(Asm::O(0), Asm::R(0), Asm::C(1), Asm::R(3), 8);
    program[21] = Asm::F1(Asm::MOV, Asm::O(0), Asm::C(2), 0, 9);
    program[22] = Asm::F2(Asm::END, 0, 0);

    // Prepare 64-word lighting LUT chunk (256 B) matching profile-w32-b04-copies.txt.
    std::array<uint32_t, 64> lutChunk{};
    for (uint32_t i = 0; i < 64U; ++i) lutChunk[i] = ((i * 16U) & 0xFFFU) | (0x10U << 12U);

    // One-time PICA initialization command list.
    {
        std::vector<uint32_t> init;
        appendReg(init, 0x2CBU, 0U);
        appendRun(init, 0x2CCU, program, false);
        appendReg(init, 0x2D5U, 0U);
        appendRun(init, 0x2D6U, swizzles, false);
        appendReg(init, 0x04FU, 1U);
        appendReg(init, 0x050U, 0x03020100U);
        appendReg(init, 0x2BDU, 1U);
        appendReg(init, 0x2BBU, 0x00000010U);
        // Framebuffer 240x400 in VRAM
        appendReg(init, 0x11DU, (kVramPhysBase + kColorOffset) >> 3U);
        appendReg(init, 0x11CU, (kVramPhysBase + kDepthOffset) >> 3U);
        appendReg(init, 0x11EU, 240U | (399U << 12U) | (1U << 24U));
        appendReg(init, 0x116U, 3U);
        appendReg(init, 0x117U, 0U);
        appendReg(init, 0x113U, 0xFU);
        appendReg(init, 0x115U, 3U);
        appendReg(init, 0x041U, EncodeFloat24Bench(120.0F));
        appendReg(init, 0x043U, EncodeFloat24Bench(200.0F));
        appendReg(init, 0x04DU, EncodeFloat24Bench(-1.0F));
        appendReg(init, 0x068U, 0U);
        appendReg(init, 0x065U, 3U);
        appendReg(init, 0x066U, 0U);
        appendReg(init, 0x067U, 239U | (399U << 16U));
        appendReg(init, 0x100U, 0x00000100U);
        appendReg(init, 0x101U, (6U << 16U) | (7U << 20U) | (6U << 24U) | (7U << 28U));
        appendReg(init, 0x107U, 0x00001F41U);
        appendReg(init, 0x200U, kFcramPhysBase >> 3U);
        appendReg(init, 0x25EU, 0x00000100U);
        // Texture 0 & 1 defaults (VRAM)
        appendReg(init, 0x080U, 3U);
        appendReg(init, 0x082U, (16U << 16U) | 16U);
        appendReg(init, 0x085U, (kVramPhysBase + kTexBaseOffset) >> 3U);
        appendReg(init, 0x08EU, 0U);
        appendReg(init, 0x092U, (16U << 16U) | 16U);
        appendReg(init, 0x095U, (kVramPhysBase + kTexBaseOffset + 0x1000U) >> 3U);
        appendReg(init, 0x096U, 0U);
        // Lighting setup & initial LUT upload
        appendReg(init, 0x08FU, 1U);
        appendReg(init, 0x1C2U, 1U);
        appendReg(init, 0x1C3U, 0U);
        appendReg(init, 0x1D9U, 0x76543210U);
        for (uint32_t t = 0; t < 4U; ++t) {
            for (uint32_t c = 0; c < 4U; ++c) {
                appendReg(init, 0x1C5U, (t << 8U) | (c * 64U));
                appendRun(init, 0x1C8U, lutChunk, false);
            }
        }
        // Static float uniforms: c1/c2 (2D), c3/c4 (3D), c8..c17 (sprites), c86..c89 (projection)
        std::array<std::array<float, 4>, 4> lowRows{{
            {-1.0F / 120.0F, 1.0F, -1.0F / 160.0F, 1.0F}, // c1
            {0.0F, 0.0F, 0.5F, 1.0F},                     // c2
            {0.0F, 0.0F, -1.5F, 1.0F},                    // c3
            {-0.5F, -0.5F, 0.25F, 0.25F},                 // c4
        }};
        appendFloat24Rows(init, 1U, lowRows);
        std::array<std::array<float, 4>, 10> spriteRows{};
        for (size_t i = 0; i < kSprites.size(); ++i) {
            spriteRows[i] = {kSprites[i].Left, kSprites[i].Top,
                             kSprites[i].Right - kSprites[i].Left,
                             kSprites[i].Bottom - kSprites[i].Top};
        }
        appendFloat24Rows(init, kSpriteUniformBase, spriteRows);
        std::array<std::array<float, 4>, 4> projRows{{
            {1.5F, 0.0F, 0.0F, 0.0F},
            {0.0F, 1.5F, 0.0F, 0.0F},
            {0.0F, 0.0F, -0.5F, 0.0F},
            {0.0F, 0.0F, -1.0F, 0.0F},
        }};
        appendFloat24Rows(init, 86U, projRows);

        Sm3dlGspCommandPacket cmd{};
        cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::SubmitCommandList);
        cmd.Parameters[0] = kFcramGuestBase + 0x8000U;
        cmd.Parameters[1] = static_cast<uint32_t>(init.size() * sizeof(uint32_t));
        Require(frontend.SubmitGspCommand(cmd, init, &error), error);
    }

    // Build reusable CMDBUF_JUMP0 targets in FCRAM:
    //   0..3 : 3D lit+textured draw (4 float24 uniform rows, 3x64-word no-op LUT re-uploads,
    //          default attribute, 2 textures, 24-index draw)
    //   4    : 3D skinned draw (12 float24 bone-matrix rows, 24-index draw)
    //   5    : Upper 2D HUD draw (entry 16, orthographic c89, non-indexed 6-vertex sprite)
    //   6..14: Lower 2D Course sprites (sprites 0..8, viewport 160)
    struct JumpTarget {
        uint32_t PhysAddr = 0;
        uint32_t SizeWords = 0;
    };
    uint32_t nextJumpOffset = kJumpBaseOffset;
    auto uploadJump = [&](const std::vector<uint32_t>& words) -> JumpTarget {
        Require((words.size() & 1U) == 0U, "jump buffer must be 8-byte aligned");
        const uint32_t byteSize = static_cast<uint32_t>(words.size() * sizeof(uint32_t));
        Require(nextJumpOffset + byteSize <= kLeftFbOffsets[0], "jump area overflow");
        Require(memory.WriteBytes(
                    kFcramGuestBase + nextJumpOffset,
                    {reinterpret_cast<const uint8_t*>(words.data()), byteSize}),
                "write jump target");
        JumpTarget target{kFcramPhysBase + nextJumpOffset, static_cast<uint32_t>(words.size())};
        nextJumpOffset += (byteSize + 63U) & ~63U;
        return target;
    };

    const std::array<std::array<float, 4>, 1> perspWRow{{{0.0F, 0.0F, -1.0F, 0.0F}}};
    const std::array<std::array<float, 4>, 1> orthoWRow{{{0.0F, 0.0F, 0.0F, 1.0F}}};

    std::array<JumpTarget, 4> jump3dLit{};
    for (uint32_t variant = 0; variant < 4U; ++variant) {
        std::vector<uint32_t> w;
        appendReg(w, 0x043U, EncodeFloat24Bench(200.0F));
        appendReg(w, 0x2BAU, 0U);
        appendReg(w, 0x2B9U, 1U);
        appendReg(w, 0x201U, 0x000000AAU);
        appendReg(w, 0x202U, 1U << 28U);
        appendReg(w, 0x203U, kVert3dOffset);
        appendReg(w, 0x204U, 0x00000010U);
        appendReg(w, 0x205U, (24U << 16U) | (2U << 28U));
        appendReg(w, 0x227U, kIdx3dOffset);
        appendReg(w, 0x228U, 24U);
        appendReg(w, 0x080U, 3U);
        appendReg(w, 0x085U, (kVramPhysBase + kTexBaseOffset + variant * 0x1000U) >> 3U);
        appendReg(w, 0x095U, (kVramPhysBase + kTexBaseOffset + ((variant + 1U) & 3U) * 0x1000U) >> 3U);
        appendReg(w, 0x0C3U, 0xFF406080U + variant * 0x11U);
        // Default attribute grouped command (0x232..0x235)
        const auto attrPack = PackFloat24Vec(1.0F, 1.0F, 1.0F, 1.0F);
        const std::array<uint32_t, 4> defAttr{2U, attrPack[0], attrPack[1], attrPack[2]};
        appendRun(w, 0x232U, defAttr, true);
        appendFloat24Rows(w, 89U, perspWRow);
        // 4 float24 uniform rows (c20..c23)
        const float v = static_cast<float>(variant) * 0.125F;
        const std::array<std::array<float, 4>, 4> modelRows{{
            {1.0F, 0.0F, 0.0F, v},
            {0.0F, 1.0F, 0.0F, -v},
            {0.0F, 0.0F, 1.0F, 0.5F},
            {0.0F, 0.0F, 0.0F, 1.0F},
        }};
        appendFloat24Rows(w, 20U, modelRows);
        // 3 x 64-word (256 B) identical lighting LUT re-uploads (matches 3.16/draw in W3-2)
        for (uint32_t c = 0; c < 3U; ++c) {
            appendReg(w, 0x1C5U, (variant << 8U) | (c * 64U));
            appendRun(w, 0x1C8U, lutChunk, false);
        }
        appendReg(w, 0x22FU, 1U);
        jump3dLit[variant] = uploadJump(w);
    }

    JumpTarget jump3dSkinned{};
    {
        std::vector<uint32_t> w;
        appendReg(w, 0x043U, EncodeFloat24Bench(200.0F));
        appendReg(w, 0x2BAU, 0U);
        appendReg(w, 0x2B9U, 1U);
        appendReg(w, 0x201U, 0x000000AAU);
        appendReg(w, 0x202U, 1U << 28U);
        appendReg(w, 0x203U, kVert3dOffset);
        appendReg(w, 0x204U, 0x00000010U);
        appendReg(w, 0x205U, (24U << 16U) | (2U << 28U));
        appendReg(w, 0x227U, kIdx3dOffset);
        appendReg(w, 0x228U, 24U);
        appendReg(w, 0x080U, 1U);
        appendFloat24Rows(w, 89U, perspWRow);
        std::array<std::array<float, 4>, 12> boneRows{};
        for (size_t i = 0; i < 12U; ++i) {
            boneRows[i] = {(i % 3U == 0U) ? 1.0F : 0.0F,
                           (i % 3U == 1U) ? 1.0F : 0.0F,
                           (i % 3U == 2U) ? 1.0F : 0.0F,
                           static_cast<float>(i) * 0.05F};
        }
        appendFloat24Rows(w, 32U, boneRows);
        appendReg(w, 0x22FU, 1U);
        jump3dSkinned = uploadJump(w);
    }

    auto make2dJump = [&](uint32_t spriteIdx, bool upper) -> JumpTarget {
        std::vector<uint32_t> w;
        appendReg(w, 0x043U, EncodeFloat24Bench(upper ? 200.0F : 160.0F));
        appendReg(w, 0x2BAU, 16U);
        appendReg(w, 0x2B9U, 0U);
        appendReg(w, 0x201U, 0x0000000BU);
        appendReg(w, 0x202U, 0U);
        appendReg(w, 0x203U, kVert2dOffset);
        appendReg(w, 0x204U, 0U);
        appendReg(w, 0x205U, (12U << 16U) | (1U << 28U));
        appendReg(w, 0x228U, 6U);
        appendReg(w, 0x22AU, spriteIdx * 6U);
        appendReg(w, 0x080U, 1U);
        appendReg(w, 0x085U, (kVramPhysBase + kTexBaseOffset) >> 3U);
        appendFloat24Rows(w, 89U, orthoWRow);
        appendReg(w, 0x22EU, 1U);
        return uploadJump(w);
    };
    const JumpTarget jumpUpper2d = make2dJump(9U, true);
    std::array<JumpTarget, 9> jumpLower2d{};
    for (uint32_t s = 0; s < 9U; ++s) jumpLower2d[s] = make2dJump(s, false);

    auto kickJump = [&](const JumpTarget& target) {
        const std::array<uint32_t, 6> kick{
            static_cast<uint32_t>((target.SizeWords * sizeof(uint32_t)) / 8U), 0x000F0238U,
            target.PhysAddr >> 3U, 0x000F023AU,
            1U, 0x000F023CU,
        };
        Sm3dlGspCommandPacket cmd{};
        cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::SubmitCommandList);
        cmd.Parameters[0] = kFcramGuestBase + 0x6000U;
        cmd.Parameters[1] = static_cast<uint32_t>(kick.size() * sizeof(uint32_t));
        Require(frontend.SubmitGspCommand(cmd, kick, &error), error);
    };
    auto submitFill = [&]() {
        Sm3dlGspCommandPacket cmd{};
        cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::MemoryFill);
        cmd.Parameters[0] = kVramGuestBase + kColorOffset;
        cmd.Parameters[1] = 0x11223344U;
        cmd.Parameters[2] = kVramGuestBase + kColorOffset + kTargetBytes;
        cmd.Parameters[3] = kVramGuestBase + kDepthOffset;
        cmd.Parameters[4] = 0x00FFFFFFU;
        cmd.Parameters[5] = kVramGuestBase + kDepthOffset + kTargetBytes;
        cmd.Parameters[6] = 0x0201U | (0x0201U << 16U);
        bool deferred = false;
        Require(frontend.SubmitGspCommand(cmd, {}, &error, nullptr, nullptr, &deferred), error);
    };
    auto submitTransfer = [&](uint32_t inGuest, uint32_t outGuest, uint32_t size) {
        Sm3dlGspCommandPacket cmd{};
        cmd.Control = static_cast<uint32_t>(Sm3dlGspCommandId::DisplayTransfer);
        cmd.Parameters[0] = inGuest;
        cmd.Parameters[1] = outGuest;
        cmd.Parameters[2] = size;
        cmd.Parameters[3] = size;
        cmd.Parameters[4] = 0U;
        bool deferred = false;
        bool suppressed = false;
        Require(frontend.SubmitGspCommand(cmd, {}, &error, &deferred, &suppressed), error);
    };

    std::vector<Sm3dlPicaDrawSubmission> drainedDraws;
    std::vector<Sm3dlPicaCompletionSubmission> drainedCompletions;
    std::vector<Sm3dlPicaDisplayTransferSubmission> drainedTransfers;
    std::vector<Sm3dlPicaMemoryFillSubmission> drainedFills;
    uint64_t sink = 0;

    auto runOneFrame = [&](size_t frameIdx) -> size_t {
        submitFill();
        for (size_t d = 0; d < 60U; ++d) kickJump(jump3dLit[(d + frameIdx) & 3U]);
        for (size_t d = 0; d < 15U; ++d) kickJump(jump3dSkinned);
        for (size_t d = 0; d < 16U; ++d) kickJump(jumpUpper2d);
        submitTransfer(kVramGuestBase + kColorOffset,
                       kFcramGuestBase + kLeftFbOffsets[frameIdx & 1U],
                       kUpperTransferSize);
        submitFill();
        for (size_t s = 0; s < 9U; ++s) kickJump(jumpLower2d[s]);
        submitTransfer(kVramGuestBase + kLowerInputOffset,
                       kFcramGuestBase + kLowerFbOffset,
                       kLowerTransferSize);
        queue.TakePendingAll(drainedDraws, drainedCompletions, drainedTransfers, drainedFills);
        const size_t count = drainedDraws.size();
        for (const auto& sub : drainedDraws) {
            sink ^= sub.Id ^ sub.Packet.Registers[0x0C3U] ^
                    static_cast<uint64_t>(sub.Resources.size());
        }
        drainedDraws.clear();
        drainedCompletions.clear();
        drainedTransfers.clear();
        drainedFills.clear();
        return count;
    };

    // Warmup 4 frames so composer enters Composed Course scene and caches settle.
    for (size_t f = 0; f < 4U; ++f) (void)runOneFrame(f);
    Require(composer.Stats().ComposedFrames > 0U, "gx benchmark did not compose frames");
    Require(composer.Stats().RelocatedDraws > 0U, "gx benchmark did not relocate lower draws");
    Require(composer.Stats().HiddenDraws > 0U, "gx benchmark did not hide lower backdrop");

    constexpr size_t kQueuedPerFrame = 99U;
    const size_t framesCount = std::max<size_t>((totalDraws + kQueuedPerFrame - 1U) / kQueuedPerFrame, 4U);

    WaitForCopyCallersIfEnabled();
    frontend.ResetPagedStateCopyBytes();
    const auto start = Clock::now();
    size_t queuedDraws = 0;
    for (size_t f = 0; f < framesCount; ++f) {
        queuedDraws += runOneFrame(f + 4U);
    }
    const auto elapsedNs =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start)
            .count();
    const auto& stats = composer.Stats();
    const double invDraws = 1.0 / static_cast<double>(queuedDraws);
    std::printf("gx_worker                    %8.1f ns/draw  (%zu draws across %zu frames, slab_B/draw=%.1f [reg=%.1f vtx=%.1f geom=%.1f], composed=%llu, relocated=%llu, hidden=%llu, sizeof(Packet)=%zu, sizeof(Sub)=%zu, sink=%llx)\n",
                static_cast<double>(elapsedNs) * invDraws,
                queuedDraws, framesCount,
                static_cast<double>(frontend.PagedStateCopyBytes()) * invDraws,
                static_cast<double>(frontend.PagedRegisterCopyBytes()) * invDraws,
                static_cast<double>(frontend.PagedVertexFloatCopyBytes()) * invDraws,
                static_cast<double>(frontend.PagedGeometryFloatCopyBytes()) * invDraws,
                static_cast<unsigned long long>(stats.ComposedFrames),
                static_cast<unsigned long long>(stats.RelocatedDraws),
                static_cast<unsigned long long>(stats.HiddenDraws),
                sizeof(Sm3dlPicaDrawPacket), sizeof(Sm3dlPicaDrawSubmission),
                static_cast<unsigned long long>(sink & 0xFFFFULL));
}

void RunRigidInterpBenchmark(size_t totalDraws) {
    // Disable default half-lead so alpha=0.5 actually samples halfway between frames.
    setenv("SM3DL_FPS60_LEAD", "0", 1);
    SetSm3dlPicaVisualNw4cViewMatrixUniforms(true);
    auto makeTrs = [](std::array<float, 3> axis, float angleDeg,
                      std::array<float, 3> scale, std::array<float, 3> trans) {
        const double len = std::sqrt(double{axis[0]} * axis[0] +
                                     double{axis[1]} * axis[1] +
                                     double{axis[2]} * axis[2]);
        const double ux = axis[0] / len, uy = axis[1] / len, uz = axis[2] / len;
        const double rad = static_cast<double>(angleDeg) * 3.14159265358979323846 / 180.0;
        const double c = std::cos(rad), s = std::sin(rad), ic = 1.0 - c;
        const double r[3][3] = {
            {c + ux * ux * ic, ux * uy * ic - uz * s, ux * uz * ic + uy * s},
            {uy * ux * ic + uz * s, c + uy * uy * ic, uy * uz * ic - ux * s},
            {uz * ux * ic - uy * s, uz * uy * ic + ux * s, c + uz * uz * ic},
        };
        std::array<std::array<float, 4>, 3> out{};
        for (size_t row = 0; row < 3U; ++row) {
            for (size_t col = 0; col < 3U; ++col) {
                out[row][col] = static_cast<float>(r[row][col] * scale[col]);
            }
            out[row][3] = trans[row];
        }
        return out;
    };

    auto makeProgram = [](bool indexed, uint32_t baseRow) {
        auto program = std::make_shared<Sm3dlPicaTemporalVertexProgram>();
        program->UsesWorldProjectionRows = true;
        program->UsesAddressRegister = indexed;
        const uint32_t addrBits = indexed ? (1U << 19U) : 0U;
        std::vector<uint32_t> words{
            (0x02U << 26U) | addrBits | ((0x20U + baseRow) << 12U),
            (0x02U << 26U) | addrBits | ((0x20U + baseRow + 1U) << 12U),
            (0x02U << 26U) | addrBits | ((0x20U + baseRow + 2U) << 12U),
            (0x02U << 26U) | ((0x20U + 86U) << 12U),
            0x22U << 26U,
        };
        program->ProgramWords = std::make_shared<const std::vector<uint32_t>>(std::move(words));
        return program;
    };

    auto benchCase = [&](const char* label, bool indexed, size_t matrixCount, uint32_t baseRow) {
        constexpr size_t kDrawsInFrame = 32U;
        const auto prog = makeProgram(indexed, baseRow);
        Sm3dlPicaVisualFrame f0, f1;
        f0.Sequence = 1U;
        f1.Sequence = 2U;
        for (size_t d = 0; d < kDrawsInFrame; ++d) {
            auto makePlan = [&](uint64_t subId, float angleOffset, float shift) {
                Sm3dlPicaVulkanDrawPlan plan;
                plan.SubmissionId = subId;
                plan.CompositionDomain = Sm3dlPicaCompositionDomain::Scene;
                plan.Composition.Layer = Sm3dlPicaCompositionLayer::OpaqueWorld;
                plan.VertexShader.StateKey = 500U + d;
                plan.FragmentShader.StateKey = 1500U + d;
                plan.VertexShader.TemporalProgram = prog;
                plan.State.Framebuffer.ColorPhysicalAddress = 0x18000000U;
                plan.State.Framebuffer.DepthPhysicalAddress = 0x18100000U;
                plan.State.Framebuffer.Width = 240U;
                plan.State.Framebuffer.Height = 400U;
                plan.State.Viewport.HalfWidth = 120.0F;
                plan.State.Viewport.HalfHeight = 200.0F;
                plan.State.Viewport.DepthRange = 1.0F;
                plan.State.VertexInput.AttributeCount = 8U;
                plan.VertexCount = 120U + static_cast<uint32_t>(d);
                for (size_t m = 0; m < matrixCount; ++m) {
                    const auto trs = makeTrs(
                        {0.2F * static_cast<float>(m & 3U), 1.0F, 0.3F * static_cast<float>((m + 1U) & 3U)},
                        angleOffset + static_cast<float>(m) * 7.0F,
                        {1.0F, 1.0F, 1.0F},
                        {static_cast<float>(m) + shift, 2.0F, -3.0F});
                    for (size_t r = 0; r < 3U; ++r) {
                        plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                    }
                }
                return plan;
            };
            f0.Draws.push_back(makePlan(d + 1U, 0.0F, 0.0F));
            f1.Draws.push_back(makePlan(1000U + d + 1U, 150.0F, 0.5F));
        }
        Sm3dlPicaPreparedVisualTransition transition;
        Sm3dlPicaVisualTransitionOptions options;
        options.ExactStep = true;
        transition.SetOptions(options);
        Require(transition.Prepare(f0, f1), "rigid bench transition prepare failed");

        const size_t iters = std::max<size_t>(1U, totalDraws / kDrawsInFrame);
        const size_t measuredDraws = iters * kDrawsInFrame;
        Sm3dlPicaVisualFrameViewSample sample;
        for (int rigidOn = 0; rigidOn <= 1; ++rigidOn) {
            SetSm3dlPicaVisualRigidMatrixBlendOverride(rigidOn);
            for (size_t w = 0; w < 8U; ++w) {
                Require(transition.Sample(f0, f1, 0.5F, sample), "rigid bench warmup failed");
            }
            Require(sample.InterpolatedDraws == kDrawsInFrame,
                    "rigid bench expected all draws to interpolate");
            Require(sample.Draws[0].VertexUniforms.has_value(),
                    "rigid bench expected VertexUniforms override");
            const auto& r0 = sample.Draws[0].VertexUniforms->Floats[baseRow];
            const float rowLen = std::sqrt(r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2]);
            if (rigidOn == 0) {
                Require(rowLen < 0.5F, "rigid=0 bench expected shrunken 150-deg linear row");
            } else {
                Require(std::fabs(rowLen - 1.0F) < 0.01F, "rigid=1 bench expected unit row length");
            }
            float sink = 0.0F;
            const auto start = Clock::now();
            for (size_t i = 0; i < iters; ++i) {
                Require(transition.Sample(f0, f1, 0.5F, sample), "rigid bench sample failed");
                sink += sample.Draws[0].VertexUniforms->Floats[baseRow][0];
            }
            const auto elapsedNs =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            std::printf("interp_rigid %-18s rigid=%d  %8.1f ns/draw  (%zu paired draws, %zu matrices/draw, row_len=%.3f, sink=%.3f)\n",
                        label, rigidOn,
                        static_cast<double>(elapsedNs) / static_cast<double>(measuredDraws),
                        measuredDraws, matrixCount, rowLen, sink);
        }
        SetSm3dlPicaVisualRigidMatrixBlendOverride(-1);
    };

    benchCase("skinned_16bones", true, 16U, 25U);
    benchCase("skinned_2bones", true, 2U, 25U);
    benchCase("rigid_1matrix", false, 1U, 25U);

    // Realistic World 3-2 cases:
    // 1. Shared palette (4 characters x 8 submeshes = 32 draws sharing 4 palettes, 150-deg turn).
    // 2. Unique moving rigid bones (32 distinct draws x 16 unique bones turning 10 deg each).
    // 3. Mixed rigid + sheared/polar + unchanged scaled/sheared + zero slots (32 distinct draws).
    // 4. Unique single-matrix rigid world draws (32 distinct draws x 1 unique matrix).
    auto benchRealistic = [&](const char* label, int variant) {
        constexpr size_t kDrawsInFrame = 32U;
        const bool indexed = (variant != 3);
        const uint32_t baseRow = 25U;
        const auto prog = makeProgram(indexed, baseRow);
        Sm3dlPicaVisualFrame f0, f1;
        f0.Sequence = 10U + static_cast<uint64_t>(variant) * 2U;
        f1.Sequence = f0.Sequence + 1U;
        auto makeSheared = [&](float angleDeg, std::array<float, 3> scale, float shearDeg,
                               std::array<float, 3> trans) {
            const auto r1 = makeTrs({0.0F, 1.0F, 0.0F}, angleDeg, {1.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 0.0F});
            const auto r2 = makeTrs({0.0F, 0.0F, 1.0F}, shearDeg, {1.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 0.0F});
            std::array<std::array<float, 4>, 3> out{};
            for (size_t r = 0; r < 3U; ++r) {
                for (size_t c = 0; c < 3U; ++c) {
                    float v = 0.0F;
                    for (size_t k = 0; k < 3U; ++k) {
                        v += r1[r][k] * scale[k] * r2[k][c];
                    }
                    out[r][c] = v;
                }
                out[r][3] = trans[r];
            }
            return out;
        };
        for (size_t d = 0; d < kDrawsInFrame; ++d) {
            const size_t group = (variant == 0) ? (d / 8U) : d;
            auto makePlan = [&](uint64_t subId, bool second) {
                Sm3dlPicaVulkanDrawPlan plan;
                plan.SubmissionId = subId;
                plan.CompositionDomain = Sm3dlPicaCompositionDomain::Scene;
                plan.Composition.Layer = Sm3dlPicaCompositionLayer::OpaqueWorld;
                plan.VertexShader.StateKey = 600U + static_cast<uint64_t>(variant) * 64U + d;
                plan.FragmentShader.StateKey = 1600U + static_cast<uint64_t>(variant) * 64U + d;
                plan.VertexShader.TemporalProgram = prog;
                plan.State.Framebuffer.ColorPhysicalAddress = 0x18000000U;
                plan.State.Framebuffer.DepthPhysicalAddress = 0x18100000U;
                plan.State.Framebuffer.Width = 240U;
                plan.State.Framebuffer.Height = 400U;
                plan.State.Viewport.HalfWidth = 120.0F;
                plan.State.Viewport.HalfHeight = 200.0F;
                plan.State.Viewport.DepthRange = 1.0F;
                plan.State.VertexInput.AttributeCount = 8U;
                plan.VertexCount = 120U + static_cast<uint32_t>(d);
                const float gOff = static_cast<float>(group) * 3.7F;
                if (variant == 0) {
                    // 4 characters x 8 submeshes, 16 bones turning 150 deg cleanly in root frame.
                    const float ang = second ? (150.0F + gOff) : gOff;
                    const float shift = second ? 0.5F : 0.0F;
                    for (size_t m = 0; m < 16U; ++m) {
                        const auto trs = makeTrs(
                            {0.0F, 1.0F, 0.0F}, ang + static_cast<float>(m) * 4.0F,
                            {1.0F, 1.0F, 1.0F},
                            {static_cast<float>(m) + shift + gOff * 0.1F, 2.0F, -3.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                        }
                    }
                    // Different trailing material uniform per submesh (past active bones).
                    plan.VertexShader.Uniforms.Floats[80] = {static_cast<float>(d), 0.5F, 0.25F, 1.0F};
                } else if (variant == 1) {
                    // 32 unique draws x 16 unique moving rigid bones (4-deg step, per-bone path).
                    const float ang = second ? (4.0F + gOff) : gOff;
                    const float shift = second ? 0.4F : 0.0F;
                    for (size_t m = 0; m < 16U; ++m) {
                        const auto trs = makeTrs(
                            {0.2F * static_cast<float>((m + group) & 3U), 1.0F,
                             0.3F * static_cast<float>((m + 1U) & 3U)},
                            ang + static_cast<float>(m) * 5.0F,
                            {1.0F, 1.0F, 1.0F},
                            {static_cast<float>(m) + shift, static_cast<float>(group) * 0.1F, -3.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                        }
                    }
                } else if (variant == 2) {
                    // Mixed: 6 moving rigid + 4 moving sheared/polar + 6 unchanged scaled/sheared.
                    const float delta = second ? 4.0F : 0.0F;
                    const float shift = second ? 0.3F : 0.0F;
                    for (size_t m = 0; m < 6U; ++m) {
                        const auto trs = makeTrs(
                            {0.1F * static_cast<float>(m), 1.0F, 0.2F},
                            gOff + delta + static_cast<float>(m) * 6.0F,
                            {1.0F, 1.0F, 1.0F},
                            {static_cast<float>(m) + shift, 1.0F, -2.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                        }
                    }
                    for (size_t m = 6U; m < 10U; ++m) {
                        const auto sh = makeSheared(
                            gOff + delta + static_cast<float>(m) * 5.0F,
                            {1.2F, 0.7F, 1.1F}, 25.0F + static_cast<float>(m) * 3.0F,
                            {static_cast<float>(m) + shift, 0.5F, -1.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = sh[r];
                        }
                    }
                    for (size_t m = 10U; m < 16U; ++m) {
                        const auto sh = makeSheared(
                            gOff + static_cast<float>(m) * 7.0F,
                            {1.3F, 0.65F, 1.0F}, 30.0F,
                            {static_cast<float>(m), 0.0F, 0.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = sh[r];
                        }
                    }
                } else {
                    // 32 unique single-matrix rigid world draws.
                    const float ang = second ? (20.0F + gOff) : gOff;
                    const auto trs = makeTrs(
                        {0.1F * static_cast<float>(group & 7U), 1.0F, 0.2F},
                        ang, {1.0F, 1.0F, 1.0F},
                        {static_cast<float>(group), second ? 1.0F : 0.0F, -5.0F});
                    for (size_t r = 0; r < 3U; ++r) {
                        plan.VertexShader.Uniforms.Floats[baseRow + r] = trs[r];
                    }
                }
                return plan;
            };
            f0.Draws.push_back(makePlan(d + 1U, false));
            f1.Draws.push_back(makePlan(1000U + d + 1U, true));
        }
        Sm3dlPicaPreparedVisualTransition transition;
        Sm3dlPicaVisualTransitionOptions options;
        options.ExactStep = true;
        transition.SetOptions(options);
        Require(transition.Prepare(f0, f1), "rigid realistic bench prepare failed");

        const size_t iters = std::max<size_t>(1U, totalDraws / kDrawsInFrame);
        const size_t measuredDraws = iters * kDrawsInFrame;
        Sm3dlPicaVisualFrameViewSample sample;
        SetSm3dlPicaVisualRigidMatrixBlendOverride(1);
        for (size_t w = 0; w < 4U; ++w) {
            Require(transition.Sample(f0, f1, 0.5F, sample), "rigid realistic bench warmup failed");
        }
        // Checksum ALL interpolated rows across all 32 draws for exact bit-equality verification.
        uint64_t hash = 0xcbf29ce484222325ULL;
        for (const auto& draw : sample.Draws) {
            if (!draw.VertexUniforms.has_value()) continue;
            const auto* bytes = reinterpret_cast<const uint8_t*>(draw.VertexUniforms->Floats.data());
            const size_t n = 86U * 16U;
            for (size_t i = 0; i < n; ++i) {
                hash = (hash ^ bytes[i]) * 0x100000001b3ULL;
            }
        }
        float sink = 0.0F;
        const auto start = Clock::now();
        for (size_t i = 0; i < iters; ++i) {
            Require(transition.Sample(f0, f1, 0.5F, sample), "rigid realistic bench sample failed");
            sink += sample.Draws[0].VertexUniforms->Floats[baseRow][0];
        }
        const auto elapsedNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        std::printf("interp_rigid %-18s rigid=1  %8.1f ns/draw  (%zu draws, hash=%016llx, sink=%.3f)\n",
                    label, static_cast<double>(elapsedNs) / static_cast<double>(measuredDraws),
                    measuredDraws, static_cast<unsigned long long>(hash), sink);
        SetSm3dlPicaVisualRigidMatrixBlendOverride(-1);
    };

    benchRealistic("w32_mario_shared", 0);
    benchRealistic("w32_unique_rigid", 1);
    benchRealistic("w32_mixed_polar", 2);
    benchRealistic("w32_unique_1mat", 3);

    // Advancing-step realistic cases: each step advances every bone to a brand-new
    // pose (step N's 'after' becomes step N+1's 'before'), so palette-level caches
    // get 0% cross-frame hits on unique characters while 1-step matrix reuse (50%)
    // matches real 30->60fps gameplay.
    auto benchAdvancing = [&](const char* label, bool mixedPolar) {
        constexpr size_t kDrawsInFrame = 32U;
        constexpr size_t kSteps = 48U;
        const uint32_t baseRow = 25U;
        const auto prog = makeProgram(true, baseRow);
        auto makeSheared = [&](float angleDeg, std::array<float, 3> scale, float shearDeg,
                               std::array<float, 3> trans) {
            const auto r1 = makeTrs({0.0F, 1.0F, 0.0F}, angleDeg, {1.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 0.0F});
            const auto r2 = makeTrs({0.0F, 0.0F, 1.0F}, shearDeg, {1.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 0.0F});
            std::array<std::array<float, 4>, 3> out{};
            for (size_t r = 0; r < 3U; ++r) {
                for (size_t c = 0; c < 3U; ++c) {
                    float v = 0.0F;
                    for (size_t k = 0; k < 3U; ++k) {
                        v += r1[r][k] * scale[k] * r2[k][c];
                    }
                    out[r][c] = v;
                }
                out[r][3] = trans[r];
            }
            return out;
        };
        std::vector<Sm3dlPicaVisualFrame> frames(kSteps + 1U);
        for (size_t s = 0; s <= kSteps; ++s) {
            frames[s].Sequence = 100U + s;
            for (size_t d = 0; d < kDrawsInFrame; ++d) {
                Sm3dlPicaVulkanDrawPlan plan;
                plan.SubmissionId = s * 100U + d + 1U;
                plan.CompositionDomain = Sm3dlPicaCompositionDomain::Scene;
                plan.Composition.Layer = Sm3dlPicaCompositionLayer::OpaqueWorld;
                plan.VertexShader.StateKey = 900U + (mixedPolar ? 64U : 0U) + d;
                plan.FragmentShader.StateKey = 1900U + (mixedPolar ? 64U : 0U) + d;
                plan.VertexShader.TemporalProgram = prog;
                plan.State.Framebuffer.ColorPhysicalAddress = 0x18000000U;
                plan.State.Framebuffer.DepthPhysicalAddress = 0x18100000U;
                plan.State.Framebuffer.Width = 240U;
                plan.State.Framebuffer.Height = 400U;
                plan.State.Viewport.HalfWidth = 120.0F;
                plan.State.Viewport.HalfHeight = 200.0F;
                plan.State.Viewport.DepthRange = 1.0F;
                plan.State.VertexInput.AttributeCount = 8U;
                plan.VertexCount = 120U + static_cast<uint32_t>(d);
                const float baseAng = static_cast<float>(d) * 4.3F + static_cast<float>(s) * 3.5F;
                const float shift = static_cast<float>(s) * 0.25F;
                if (!mixedPolar) {
                    for (size_t m = 0; m < 16U; ++m) {
                        const auto trs = makeTrs(
                            {0.2F * static_cast<float>((m + d) & 3U), 1.0F,
                             0.3F * static_cast<float>((m + 1U) & 3U)},
                            baseAng + static_cast<float>(m) * 5.0F,
                            {1.0F, 1.0F, 1.0F},
                            {static_cast<float>(m) + shift, static_cast<float>(d) * 0.1F, -3.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                        }
                    }
                } else {
                    for (size_t m = 0; m < 6U; ++m) {
                        const auto trs = makeTrs(
                            {0.1F * static_cast<float>(m), 1.0F, 0.2F},
                            baseAng + static_cast<float>(m) * 6.0F,
                            {1.0F, 1.0F, 1.0F},
                            {static_cast<float>(m) + shift, 1.0F, -2.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = trs[r];
                        }
                    }
                    for (size_t m = 6U; m < 10U; ++m) {
                        const auto sh = makeSheared(
                            baseAng + static_cast<float>(m) * 5.0F,
                            {1.2F, 0.7F, 1.1F}, 25.0F + static_cast<float>(m) * 3.0F,
                            {static_cast<float>(m) + shift, 0.5F, -1.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = sh[r];
                        }
                    }
                    for (size_t m = 10U; m < 16U; ++m) {
                        // Unchanged sheared bones across steps (57% of W3-2 polar checks).
                        const auto sh = makeSheared(
                            static_cast<float>(d) * 4.3F + static_cast<float>(m) * 7.0F,
                            {1.3F, 0.65F, 1.0F}, 30.0F,
                            {static_cast<float>(m), 0.0F, 0.0F});
                        for (size_t r = 0; r < 3U; ++r) {
                            plan.VertexShader.Uniforms.Floats[baseRow + 3U * m + r] = sh[r];
                        }
                    }
                }
                frames[s].Draws.push_back(std::move(plan));
            }
        }
        std::vector<Sm3dlPicaPreparedVisualTransition> transitions(kSteps);
        Sm3dlPicaVisualTransitionOptions options;
        options.ExactStep = true;
        for (size_t s = 0; s < kSteps; ++s) {
            transitions[s].SetOptions(options);
            Require(transitions[s].Prepare(frames[s], frames[s + 1U]), "advancing rigid prepare failed");
        }
        Sm3dlPicaVisualFrameViewSample sample;
        SetSm3dlPicaVisualRigidMatrixBlendOverride(1);
        uint64_t hash = 0xcbf29ce484222325ULL;
        const size_t passes = std::max<size_t>(1U, totalDraws / (kSteps * kDrawsInFrame));
        const size_t measuredDraws = passes * kSteps * kDrawsInFrame;
        float sink = 0.0F;
        const auto start = Clock::now();
        for (size_t p = 0; p < passes; ++p) {
            for (size_t s = 0; s < kSteps; ++s) {
                Require(transitions[s].Sample(frames[s], frames[s + 1U], 0.5F, sample),
                        "advancing rigid sample failed");
                sink += sample.Draws[0].VertexUniforms->Floats[baseRow][0];
                if (p == 0U && s == kSteps - 1U) {
                    for (const auto& draw : sample.Draws) {
                        if (!draw.VertexUniforms.has_value()) continue;
                        const auto* bytes =
                            reinterpret_cast<const uint8_t*>(draw.VertexUniforms->Floats.data());
                        for (size_t i = 0; i < 86U * 16U; ++i) {
                            hash = (hash ^ bytes[i]) * 0x100000001b3ULL;
                        }
                    }
                }
            }
        }
        const auto elapsedNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        std::printf("interp_rigid %-18s rigid=1  %8.1f ns/draw  (%zu draws, hash=%016llx, sink=%.3f)\n",
                    label, static_cast<double>(elapsedNs) / static_cast<double>(measuredDraws),
                    measuredDraws, static_cast<unsigned long long>(hash), sink);
        SetSm3dlPicaVisualRigidMatrixBlendOverride(-1);
    };

    benchAdvancing("w32_step_rigid", false);
    benchAdvancing("w32_step_mixed", true);
}

void RunRenderStepBenchmark(size_t totalDraws) {
    constexpr size_t kDrawsPerFrame = 140U;
    constexpr size_t kVariants = 12U;
    const size_t frames = std::max<size_t>(20U, totalDraws / kDrawsPerFrame);

    SharedFixtureAssets assets;
    Sm3dlPicaDrawPacket basePacket;
    basePacket.VertexShader.Program[0] = 0x88000000U;
    basePacket.VertexShader.ProgramWordCount = 1U;
    basePacket.VertexShader.SwizzleWordCount = 1U;

    std::vector<Sm3dlPicaDrawSubmission> templates;
    templates.reserve(kDrawsPerFrame);
    for (size_t d = 0; d < kDrawsPerFrame; ++d) {
        auto sub = MakeSyntheticSubmission(assets, basePacket, d + 1U, true, true);
        const size_t variant = d % kVariants;
        // Distinct valid TEV program + distinct lighting registers across 12 variants
        // (mirrors World 3-2's multi-material scene that thrashes 4-slot caches).
        constexpr std::array<uint32_t, 4> kValidTevSources{0x0U, 0x1U, 0x3U, 0xEU};
        constexpr std::array<uint32_t, 3> kValidTevCombine{0x0U, 0x1U, 0x2U};
        sub.Packet.Registers[0x0C0U] =
            kValidTevSources[variant & 3U] | (0xEU << 4U) | (0xEU << 8U);
        sub.Packet.Registers[0x0C3U] = kValidTevCombine[(variant / 4U) % 3U];
        sub.Packet.Registers[0x0C4U] = 0x10101010U + static_cast<uint32_t>(variant) * 0x01020304U;
        sub.Packet.Registers[0x142U] = 0x00101010U + static_cast<uint32_t>(variant) * 0x00050301U;
        sub.Packet.Registers[0x1C0U] = 0x00202020U + static_cast<uint32_t>(variant) * 0x00010203U;
        // Distinct vertex buffer address per draw so each draw gets a unique strict identity.
        sub.State.VertexInput.PhysicalBaseAddress =
            0x20000000U + static_cast<uint32_t>(d) * 0x100U;
        sub.State.Framebuffer.ColorPhysicalAddress = 0x18200000U;
        sub.Packet.VertexShader.FloatUniforms[0x59U] = {1.0F, 0.0F, 0.0F, 0.0F};
        sub.Packet.VertexShader.FloatUniforms[0x5AU] = {0.0F, 1.0F, 0.0F, 0.0F};
        sub.Packet.VertexShader.FloatUniforms[0x5BU] = {0.0F, 0.0F, 1.0F, -10.0F};
        sub.Packet.VertexShader.FloatUniforms[0x04U] = {1.0F, 0.0F, 0.0F, static_cast<float>(d)};
        sub.Packet.VertexShader.FloatUniforms[0x05U] = {0.0F, 1.0F, 0.0F, 0.0F};
        sub.Packet.VertexShader.FloatUniforms[0x06U] = {0.0F, 0.0F, 1.0F, 0.0F};
        templates.push_back(std::move(sub));
    }

    Sm3dlPicaVulkanShaderSourceCache shaderCache;
    shaderCache.UberFragments = true;
    Sm3dlPicaDeferredPlanBuilder planBuilder(shaderCache);
    planBuilder.Configure(true, true);
    Sm3dlPicaVisualFrameAccumulator accumulator;
    accumulator.SetMoveFreeFinish(true);
    Sm3dlPicaPreparedVisualTransition transition;
    Sm3dlPicaVisualTransitionOptions options;
    options.ExactStep = true;
    transition.SetOptions(options);
    Sm3dlPicaVisualFrameViewSample sample;
    NullRenderBackend backend;
    std::string error;

    uint64_t workerWaitNs = 0;
    uint64_t resolveNs = 0;
    uint64_t prepareNs = 0;
    uint64_t sampleNs = 0;
    uint64_t submitNs = 0;
    uint64_t destroyNs = 0;
    Sm3dlPicaVisualInterpolationTiming interpTiming{};

    auto buildOneFrame = [&](size_t frameIdx, bool measure) -> Sm3dlPicaVisualFrame {
        std::vector<Sm3dlPicaDrawSubmission> subs;
        subs.reserve(kDrawsPerFrame);
        for (size_t d = 0; d < kDrawsPerFrame; ++d) {
            auto sub = templates[d];
            sub.Id = frameIdx * 1000U + d + 1U;
            sub.Packet.VertexShader.FloatUniforms[0x04U][3] =
                static_cast<float>(d) + static_cast<float>(frameIdx) * 0.5F;
            subs.push_back(std::move(sub));
        }
        auto batch = planBuilder.BeginBatch(subs);
        for (size_t d = 0; d < kDrawsPerFrame; ++d) {
            planBuilder.FillDeferredPlan(batch, d, accumulator.EmplaceDraw());
        }
        const uint64_t beforeWorker = planBuilder.Stats().WorkerBuilds;
        const auto tWorkerStart = Clock::now();
        planBuilder.Publish(std::move(batch));
        // Wait for the background worker to finish all slots so resolve measures
        // purely the render-thread resolution path (not consumer builds).
        while (planBuilder.Stats().WorkerBuilds < beforeWorker + kDrawsPerFrame) {
            std::this_thread::yield();
        }
        const auto tWorkerEnd = Clock::now();
        if (measure) {
            workerWaitNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(tWorkerEnd - tWorkerStart)
                    .count());
        }
        Sm3dlPicaDisplayTransferSubmission top{};
        top.CompletionId = frameIdx + 1U;
        top.AfterDrawSubmissionId = frameIdx * 1000U + kDrawsPerFrame + 10U;
        top.InputPhysicalAddress = 0x18200000U;
        top.OutputPhysicalAddress = 0x18400000U;
        auto closed = accumulator.FinishFrames(top, {});
        Require(closed.size() == 1U, "render_step expected one closed frame");
        const auto tResolveStart = Clock::now();
        Require(ResolveSm3dlPicaDeferredVisualFrame(closed[0], &error), error);
        const auto tResolveEnd = Clock::now();
        if (measure) {
            resolveNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(tResolveEnd - tResolveStart)
                    .count());
        }
        return std::move(closed[0]);
    };

    // Warmup caches and pools.
    Sm3dlPicaVisualFrame prevFrame = buildOneFrame(0U, false);
    for (size_t w = 1U; w <= 3U; ++w) {
        Sm3dlPicaVisualFrame cur = buildOneFrame(w, false);
        Require(transition.Prepare(prevFrame, cur), "render_step warmup prepare failed");
        Require(transition.Sample(prevFrame, cur, 0.5F, sample), "render_step warmup sample failed");
        for (const auto& d : cur.Draws) {
            Require(SubmitSm3dlPicaVulkanDrawPlan(backend, d, &error), error);
        }
        prevFrame = std::move(cur);
    }

    const uint64_t workerBefore = planBuilder.Stats().WorkerBuildNanoseconds;
    const uint64_t consumerBefore = planBuilder.Stats().ConsumerBuilds;
    for (size_t f = 0; f < frames; ++f) {
        Sm3dlPicaVisualFrame cur = buildOneFrame(10U + f, true);
        const auto tPrepStart = Clock::now();
        Require(transition.Prepare(prevFrame, cur, &interpTiming), "render_step prepare failed");
        const auto tPrepEnd = Clock::now();
        Require(transition.Sample(prevFrame, cur, 0.5F, sample, &interpTiming),
                "render_step sample failed");
        const auto tSampEnd = Clock::now();
        for (const auto& d : cur.Draws) {
            Require(SubmitSm3dlPicaVulkanDrawPlan(backend, d, &error), error);
        }
        const auto tSubEnd = Clock::now();
        {
            Sm3dlPicaVisualFrame doomed = std::move(prevFrame);
            prevFrame = std::move(cur);
            const auto tDestStart = Clock::now();
            doomed = {};
            const auto tDestEnd = Clock::now();
            destroyNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(tDestEnd - tDestStart)
                    .count());
        }
        prepareNs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(tPrepEnd - tPrepStart).count());
        sampleNs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(tSampEnd - tPrepEnd).count());
        submitNs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(tSubEnd - tSampEnd).count());
    }
    const auto stats = planBuilder.Stats();
    const uint64_t workerBuildNs = stats.WorkerBuildNanoseconds - workerBefore;
    Require(stats.ConsumerBuilds == consumerBefore, "render_step expected zero consumer builds");
    planBuilder.StopWorker();

    const double invFramesUs = 1.0 / (static_cast<double>(frames) * 1000.0);
    const double invDrawsNs = 1.0 / static_cast<double>(frames * kDrawsPerFrame);
    std::printf("render_step (140 draws x %zu frames, %zu variants, sink=%u):\n",
                frames, kVariants, static_cast<unsigned>(backend.Sink));
    std::printf("  worker_build    %7.1f us/frame  (%6.1f ns/draw)\n",
                static_cast<double>(workerBuildNs) * invFramesUs,
                static_cast<double>(workerBuildNs) * invDrawsNs);
    std::printf("  resolve_rt      %7.1f us/frame  (%6.1f ns/draw)\n",
                static_cast<double>(resolveNs) * invFramesUs,
                static_cast<double>(resolveNs) * invDrawsNs);
    std::printf("  prepare_total   %7.1f us/frame  (match=%6.1f  analysis=%6.1f)\n",
                static_cast<double>(prepareNs) * invFramesUs,
                static_cast<double>(interpTiming.MatchingNanoseconds) * invFramesUs,
                static_cast<double>(interpTiming.AnalysisNanoseconds) * invFramesUs);
    std::printf("  sample_interp   %7.1f us/frame  (%6.1f ns/draw)\n",
                static_cast<double>(sampleNs) * invFramesUs,
                static_cast<double>(sampleNs) * invDrawsNs);
    std::printf("  bridge_submit   %7.1f us/frame  (%6.1f ns/draw)\n",
                static_cast<double>(submitNs) * invFramesUs,
                static_cast<double>(submitNs) * invDrawsNs);
    std::printf("  destroy_frame   %7.1f us/frame  (%6.1f ns/draw)\n",
                static_cast<double>(destroyNs) * invFramesUs,
                static_cast<double>(destroyNs) * invDrawsNs);
    (void)workerWaitNs;
}

void RunMeasureNdcBenchmark(size_t totalDraws) {
    namespace Asm = PicaVertexProgramTestAssembler;
    setenv("SM3DL_SINGLE_SCREEN_CLIP", "0", 1);
    setenv("SM3DL_WITHHOLD_RAW_COPIES", "0", 1);

    constexpr uint32_t kGuestBase = 0x14000000U;
    constexpr uint32_t kPhysBase = 0x20000000U;
    constexpr uint32_t kMemSize = 0x00800000U;
    constexpr uint32_t kVtxBaseOffset = 0x00010000U;
    constexpr uint32_t kIdxBaseOffset = 0x00080000U;
    constexpr uint32_t kTexOffset = 0x000C0000U;
    constexpr uint32_t kColorOffset = 0x00100000U;
    constexpr uint32_t kDepthOffset = 0x00180000U;
    constexpr uint32_t kLowerTransferInOffset = kColorOffset + 80U * 240U * 4U;
    constexpr uint32_t kLeftFbOffset = 0x00400000U;
    constexpr uint32_t kLowerFbOffset = 0x00600000U;
    constexpr uint32_t kTargetBytes = 240U * 400U * 4U;
    constexpr uint32_t kUpperTransferSize = 240U | (400U << 16U);
    constexpr uint32_t kLowerTransferSize = 240U | (320U << 16U);

    NativeA32Memory memory;
    std::string error;
    Require(memory.MapRegion({"fcram", kGuestBase, kMemSize, true, false}, &error), error);
    const std::vector<uint8_t> texBytes(8U * 8U * 4U, 0xFFU);
    Require(memory.WriteBytes(kGuestBase + kTexOffset, texBytes), "write tex");

    // 4 vertex programs reading 10, 20, 30, and 40 float uniform rows (c20..c20+R-1)
    // plus c1/c2 for 2D clip placement.
    constexpr std::array<uint32_t, 4> kReadRowCounts{10U, 20U, 30U, 40U};
    std::array<Sm3dlPicaShaderState, 4> programs{};
    for (size_t p = 0; p < programs.size(); ++p) {
        auto& sh = programs[p];
        sh.Swizzles[0] = Asm::Descriptor("xyzw");
        sh.Swizzles[1] = Asm::Descriptor("xy", "yxyx", "xzxz", "ywyw");
        sh.Swizzles[2] = Asm::Descriptor("zw");
        sh.Swizzles[3] = Asm::Descriptor("x", "xxxx");
        sh.SwizzleWordCount = 4U;
        size_t pc = 0U;
        // Accumulate R uniform rows (c20..c(20+R-1)) into r2; scaled by c3 (=0)
        // so clip bounds stay strictly inside the target Course HUD regions
        // while every uniform row is genuinely read and tracked.
        // PICA Format 1 requires 7-bit C(...) in src1 and 5-bit R/V in src2.
        if (p == 3U) {
            sh.Program[pc++] = Asm::F1(Asm::MOVA, 0, Asm::C(3), 0, 3);
            sh.Program[pc++] = Asm::F1(Asm::MOV, Asm::R(2), Asm::C(20U), 0, 0, Asm::A0X);
        } else {
            sh.Program[pc++] = Asm::F1(Asm::MOV, Asm::R(2), Asm::C(20U), 0, 0);
        }
        for (uint32_t r = 1U; r < kReadRowCounts[p]; ++r) {
            sh.Program[pc++] = Asm::F1(Asm::ADD, Asm::R(2), Asm::C(20U + r), Asm::R(2), 0);
        }
        // Fold v1 and v2 so active input registers are genuinely live.
        sh.Program[pc++] = Asm::F1(Asm::ADD, Asm::R(2), Asm::R(2), Asm::V(1), 0);
        sh.Program[pc++] = Asm::F1(Asm::ADD, Asm::R(2), Asm::R(2), Asm::V(2), 0);
        sh.Program[pc++] = Asm::F1(Asm::MUL, Asm::R(2), Asm::C(3), Asm::R(2), 0);
        sh.Program[pc++] = Asm::F1(Asm::ADD, Asm::R(3), Asm::C(1), Asm::R(2), 0);
        sh.Program[pc++] = Asm::Mad(Asm::O(0), Asm::V(0), Asm::C(1), Asm::R(3), 1);
        sh.Program[pc++] = Asm::F1(Asm::MOV, Asm::O(0), Asm::C(2), 0, 2);
        sh.Program[pc++] = Asm::F2(Asm::END, 0, 0);
        sh.ProgramWordCount = pc;
        sh.FloatUniforms[1] = {-1.0F / 120.0F, 1.0F, -1.0F / 160.0F, 1.0F};
        sh.FloatUniforms[2] = {0.0F, 0.0F, 0.5F, 1.0F};
        sh.FloatUniforms[3] = {0.0F, 0.0F, 0.0F, 0.0F};
        for (uint32_t r = 0U; r < 40U; ++r) {
            sh.FloatUniforms[20U + r] = {
                static_cast<float>(r + 1U) * 0.01F,
                static_cast<float>(p + 1U) * 0.02F,
                0.5F,
                1.0F,
            };
        }
    }

    // Build 30 distinct lower HUD sprites: 6..36 vertices, 2 or 3 active
    // input registers, mix of indexed 16-bit and non-indexed, reading 10..40
    // uniform rows. Place sprites across Course HUD regions so the composer
    // recognizes Course scene and relocates them.
    constexpr size_t kSpritesPerFrame = 30U;
    struct Rect { float Left, Top, Right, Bottom; };
    constexpr std::array<Rect, 8> kCourseAnchors{{
        {0.0F, 0.0F, 320.0F, 240.0F},     // Backdrop
        {0.0F, 0.0F, 320.0F, 43.0F},      // StripBackground
        {10.0F, 8.0F, 95.0F, 36.0F},      // LevelLabel
        {112.0F, 6.0F, 205.0F, 38.0F},    // StarMedals
        {220.0F, 6.0F, 312.0F, 38.0F},    // Lives
        {78.0F, 49.0F, 242.0F, 215.0F},   // ReserveBox
        {4.0F, 180.0F, 60.0F, 236.0F},    // CameraLeft
        {260.0F, 180.0F, 316.0F, 236.0F}, // CameraRight
    }};

    struct SpriteDraw {
        std::array<uint32_t, 0x300> Registers{};
        Sm3dlPicaRegisterFile PagedRegisters;
        Sm3dlPicaShaderState Shader;
        std::array<std::array<float, 4>, 96> FlatFloats{};
        std::array<std::array<float, 4>, 16> DefaultAttrs{};
        Sm3dlPicaFogLutState FogLut;
        Sm3dlPicaProcTexLutState ProcTexLuts;
        std::shared_ptr<const Sm3dlPicaLightingLutState> LightingLuts;
        bool Indexed = false;
    };

    auto lightingLuts = std::make_shared<Sm3dlPicaLightingLutState>();
    lightingLuts->ContentHash = ComputeSm3dlPicaLightingLutContentHash(*lightingLuts);
    lightingLuts->ContentHashAvailable = true;

    auto makeSprite = [&](size_t idx, bool upper) -> SpriteDraw {
        SpriteDraw s;
        s.LightingLuts = lightingLuts;
        for (auto& a : s.DefaultAttrs) a = {0.0F, 0.0F, 0.0F, 1.0F};
        const Rect rect = upper ? Rect{0.0F, 0.0F, 320.0F, 240.0F}
                                : kCourseAnchors[idx < 8U ? idx : (2U + (idx % 3U))];
        const uint32_t vtxCount = upper ? 6U : static_cast<uint32_t>(6U * (1U + (idx % 6U))); // 6..36
        const bool threeAttrs = !upper && ((idx & 1U) != 0U);
        const bool useDefaultAttr = !upper && ((idx % 5U) == 4U);
        s.Indexed = !upper && ((idx % 3U) != 0U);

        // Stride: attr0 float3 (12B) + attr1 float4 (16B) + optional attr2 float4 (16B)
        const uint32_t stride = threeAttrs && !useDefaultAttr ? 44U : 28U;
        const uint32_t vtxOffset = kVtxBaseOffset + static_cast<uint32_t>(idx) * 0x1000U;
        const uint32_t idxOffset = kIdxBaseOffset + static_cast<uint32_t>(idx) * 0x200U;
        std::vector<uint8_t> vb(static_cast<size_t>(vtxCount) * stride, 0U);
        const std::array<std::array<float, 2>, 6> corners{{
            {rect.Left, rect.Top},
            {rect.Right, rect.Top},
            {rect.Left, rect.Bottom},
            {rect.Left, rect.Bottom},
            {rect.Right, rect.Top},
            {rect.Right, rect.Bottom},
        }};
        for (uint32_t v = 0U; v < vtxCount; ++v) {
            const auto& c = corners[v % 6U];
            const float x = c[0] + static_cast<float>(v / 6U) * 0.25F;
            const float y = c[1];
            uint8_t* dst = vb.data() + static_cast<size_t>(v) * stride;
            const std::array<float, 3> pos{x, y, 0.0F};
            const std::array<float, 4> uv{static_cast<float>(v) * 0.1F, 0.25F, 0.5F, 1.0F};
            std::memcpy(dst, pos.data(), 12U);
            std::memcpy(dst + 12U, uv.data(), 16U);
            if (stride == 44U) {
                const std::array<float, 4> extra{1.0F, 0.5F, 0.25F, 1.0F};
                std::memcpy(dst + 28U, extra.data(), 16U);
            }
        }
        Require(memory.WriteBytes(kGuestBase + vtxOffset, vb), "write sprite vb");
        if (s.Indexed) {
            std::vector<uint16_t> ib(vtxCount);
            for (uint32_t v = 0U; v < vtxCount; ++v) ib[v] = static_cast<uint16_t>(v);
            Require(memory.WriteBytes(
                        kGuestBase + idxOffset,
                        {reinterpret_cast<const uint8_t*>(ib.data()), ib.size() * sizeof(uint16_t)}),
                    "write sprite ib");
        }

        auto& r = s.Registers;
        r[0x041U] = EncodeFloat24Bench(120.0F);
        r[0x042U] = 0U;
        r[0x043U] = EncodeFloat24Bench(upper ? 200.0F : 160.0F);
        r[0x044U] = 0U;
        r[0x04FU] = 1U;
        r[0x050U] = 0x03020100U;
        r[0x080U] = 1U;
        r[0x082U] = (8U << 16U) | 8U;
        r[0x085U] = (kPhysBase + kTexOffset) >> 3U;
        r[0x08EU] = 0U;
        r[0x113U] = 0xFU;
        r[0x115U] = 3U;
        r[0x116U] = 3U;
        r[0x117U] = 0U;
        r[0x11CU] = (kPhysBase + kDepthOffset) >> 3U;
        r[0x11DU] = (kPhysBase + kColorOffset) >> 3U;
        r[0x11EU] = 240U | (399U << 12U) | (1U << 24U);
        r[0x200U] = kPhysBase >> 3U;
        // attr0: Float x 3 (0xB), attr1: Float x 4 (0xF), attr2: Float x 4 (0xF)
        r[0x201U] = threeAttrs ? 0x00000FFBU : 0x000000FBU;
        const uint32_t attrCountMinus1 = threeAttrs ? 2U : 1U;
        const uint32_t defaultMask = (threeAttrs && useDefaultAttr) ? (1U << 2U) : 0U;
        r[0x202U] = (attrCountMinus1 << 28U) | (defaultMask << 16U);
        r[0x203U] = vtxOffset;
        r[0x204U] = (stride == 44U) ? 0x00000210U : 0x00000010U;
        const uint32_t loaderComps = (stride == 44U) ? 3U : 2U;
        r[0x205U] = (stride << 16U) | (loaderComps << 28U);
        r[0x227U] = s.Indexed ? (0x80000000U | idxOffset) : 0U;
        r[0x228U] = vtxCount;
        r[0x22AU] = 0U;
        r[0x25EU] = 0U;
        r[0x2B9U] = attrCountMinus1;
        r[0x2BAU] = 0U;
        r[0x2BBU] = threeAttrs ? 0x00000210U : 0x00000010U;
        r[0x2BDU] = 1U;
        s.PagedRegisters = r;
        s.Shader = programs[idx % programs.size()];
        // Give each sprite slightly distinct uniform values in c20.w so entries
        // are distinct per sprite.
        s.Shader.FloatUniforms[20] = {
            static_cast<float>(idx + 1U) * 0.01F,
            0.02F,
            0.5F,
            static_cast<float>(idx + 1U),
        };
        s.Shader.FloatUniforms.CopyTo(s.FlatFloats);
        return s;
    };

    const SpriteDraw upperDraw = makeSprite(31U, true);
    std::vector<SpriteDraw> lowerDraws;
    lowerDraws.reserve(kSpritesPerFrame);
    for (size_t i = 0; i < kSpritesPerFrame; ++i) {
        lowerDraws.push_back(makeSprite(i, false));
    }

    auto runCase = [&](const char* label, bool withMoving) {
        Sm3dlPicaPhysicalMemoryView physView(
            memory, {Sm3dlPicaPhysicalMemoryRegion{kPhysBase, kGuestBase, kMemSize}});
        Sm3dlNativePicaSubmissionQueue queue(physView, true);
        queue.SetLeanCapture(true);
        CtrSingleScreenComposer composer(queue, physView);
        composer.SetDropRightEye(true);

        auto submitSprite = [&](const SpriteDraw& s) {
            Sm3dlPicaDrawPacketSource src{};
            src.Indexed = s.Indexed;
            src.Registers = &s.Registers;
            src.PagedRegisters = &s.PagedRegisters;
            src.VertexShader = &s.Shader;
            src.VertexFloatUniforms = &s.FlatFloats;
            src.GeometryShader = &s.Shader;
            src.FogLut = &s.FogLut;
            src.ProcTexLuts = &s.ProcTexLuts;
            src.LightingLuts = s.LightingLuts;
            src.DefaultAttributes = &s.DefaultAttrs;
            Require(composer.SubmitDrawPacketSource(src, &error), error);
        };
        auto submitFill = [&]() {
            Sm3dlPicaMemoryFillCommand fill{};
            fill.Fills[0] = {kGuestBase + kColorOffset, kGuestBase + kColorOffset + kTargetBytes, 0x11223344U, 0x0201U};
            fill.Fills[1] = {kGuestBase + kDepthOffset, kGuestBase + kDepthOffset + kTargetBytes, 0x00FFFFFFU, 0x0201U};
            bool deferred = false;
            Require(composer.SubmitMemoryFill(fill, &deferred, &error), error);
        };
        auto submitTransfer = [&](uint32_t inGuest, uint32_t outGuest, uint32_t size) {
            bool deferred = false;
            bool suppressed = false;
            Require(composer.SubmitDisplayTransfer({inGuest, outGuest, size, size, 0U, 0U},
                                                   &deferred, &error, &suppressed),
                    error);
        };

        std::vector<Sm3dlPicaDrawSubmission> drainedDraws;
        std::vector<Sm3dlPicaCompletionSubmission> drainedCompletions;
        std::vector<Sm3dlPicaDisplayTransferSubmission> drainedTransfers;
        std::vector<Sm3dlPicaMemoryFillSubmission> drainedFills;
        uint64_t sink = 0U;

        auto runFrame = [&](size_t frameIdx) -> size_t {
            submitFill();
            submitSprite(upperDraw);
            submitTransfer(kGuestBase + kColorOffset, kGuestBase + kLeftFbOffset, kUpperTransferSize);
            submitFill();
            for (size_t i = 0; i < kSpritesPerFrame; ++i) {
                if (withMoving && i >= kSpritesPerFrame - 3U) {
                    const float val = 10.0F + static_cast<float>(frameIdx) * 0.001F + static_cast<float>(i);
                    lowerDraws[i].FlatFloats[20][0] = val;
                    lowerDraws[i].Shader.FloatUniforms[20] = lowerDraws[i].FlatFloats[20];
                }
                submitSprite(lowerDraws[i]);
            }
            submitTransfer(kGuestBase + kLowerTransferInOffset, kGuestBase + kLowerFbOffset, kLowerTransferSize);
            queue.TakePendingAll(drainedDraws, drainedCompletions, drainedTransfers, drainedFills);
            for (const auto& d : drainedDraws) {
                uint32_t v0 = 0U;
                std::memcpy(&v0, &d.State.Viewport.HalfWidth, 4U);
                sink = (sink * 1315423911ULL) ^ v0 ^ static_cast<uint64_t>(d.State.Viewport.CornerX) ^
                       (static_cast<uint64_t>(d.State.Viewport.CornerY) << 16U);
            }
            drainedDraws.clear();
            drainedCompletions.clear();
            drainedTransfers.clear();
            drainedFills.clear();
            return kSpritesPerFrame;
        };

        // Warmup 4 frames so Course scene is learned and memo entries settle.
        for (size_t f = 0; f < 4U; ++f) (void)runFrame(f);
        Require(composer.Stats().ComposedFrames > 0U && composer.Stats().RelocatedDraws > 0U,
                "measure_ndc benchmark did not compose/relocate Course HUD draws");

        const size_t frames = std::max<size_t>((totalDraws + kSpritesPerFrame - 1U) / kSpritesPerFrame, 10U);
        const auto start = Clock::now();
        size_t measuredSprites = 0U;
        for (size_t f = 0; f < frames; ++f) {
            measuredSprites += runFrame(f + 4U);
        }
        const auto elapsedNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        std::printf("%-28s %8.1f ns/sprite  (%zu lower sprites across %zu frames, relocated=%llu, sink=%llx)\n",
                    label,
                    static_cast<double>(elapsedNs) / static_cast<double>(measuredSprites),
                    measuredSprites, frames,
                    static_cast<unsigned long long>(composer.Stats().RelocatedDraws),
                    static_cast<unsigned long long>(sink & 0xFFFFFFFFULL));
    };

    runCase("measure_ndc_composer_hits", false);
    runCase("measure_ndc_composer_27_3", true);

    // Direct MeasureNdc loop (isolates MeasureNdc hit/miss cost without queue submission).
    auto runDirectCase = [&](const char* label, bool withMoving) {
        Sm3dlPicaPhysicalMemoryView physView(
            memory, {Sm3dlPicaPhysicalMemoryRegion{kPhysBase, kGuestBase, kMemSize}});
        Sm3dlNativePicaSubmissionQueue queue(physView, true);
        CtrSingleScreenComposer composer(queue, physView);

        std::vector<Sm3dlPicaDecodedDrawState> states(kSpritesPerFrame);
        for (size_t i = 0; i < kSpritesPerFrame; ++i) {
            Require(DecodeSm3dlPicaDrawState(lowerDraws[i].Registers, lowerDraws[i].Indexed, states[i], &error),
                    error);
        }

        auto callSprite = [&](size_t i, size_t frameIdx) -> uint64_t {
            if (withMoving && i >= kSpritesPerFrame - 3U) {
                const float val = 10.0F + static_cast<float>(frameIdx) * 0.001F + static_cast<float>(i);
                lowerDraws[i].FlatFloats[20][0] = val;
            }
            const auto bounds = CtrSingleScreenMeasureTestHook::MeasureNdc(
                composer, lowerDraws[i].Registers, lowerDraws[i].Shader, lowerDraws[i].FlatFloats,
                lowerDraws[i].DefaultAttrs, lowerDraws[i].Indexed, states[i], false);
            Require(bounds.Known, "direct measure_ndc bounds not known");
            uint32_t x0 = 0U, y0 = 0U, x1 = 0U, y1 = 0U;
            std::memcpy(&x0, &bounds.MinX, 4U);
            std::memcpy(&y0, &bounds.MinY, 4U);
            std::memcpy(&x1, &bounds.MaxX, 4U);
            std::memcpy(&y1, &bounds.MaxY, 4U);
            return (uint64_t{x0} ^ (uint64_t{y0} << 16U)) + (uint64_t{x1} ^ (uint64_t{y1} << 24U));
        };

        // Warmup 4 frames so all 30 sprites enter the memo.
        for (size_t f = 0; f < 4U; ++f) {
            CtrSingleScreenMeasureTestHook::AdvanceFrame(composer);
            for (size_t i = 0; i < kSpritesPerFrame; ++i) (void)callSprite(i, f);
        }

        const uint64_t hitsBefore = CtrSingleScreenMeasureTestHook::Hits(composer);
        const uint64_t missesBefore = CtrSingleScreenMeasureTestHook::Misses(composer);
        const size_t frames = std::max<size_t>((totalDraws + kSpritesPerFrame - 1U) / kSpritesPerFrame, 10U);
        uint64_t sink = 0U;
        const auto start = Clock::now();
        for (size_t f = 0; f < frames; ++f) {
            CtrSingleScreenMeasureTestHook::AdvanceFrame(composer);
            for (size_t i = 0; i < kSpritesPerFrame; ++i) {
                sink = (sink * 1315423911ULL) ^ callSprite(i, f + 4U);
            }
        }
        const auto elapsedNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        const size_t totalCalls = frames * kSpritesPerFrame;
        std::printf("%-28s %8.1f ns/call    (%zu calls across %zu frames, hits=%llu, misses=%llu, sink=%llx)\n",
                    label,
                    static_cast<double>(elapsedNs) / static_cast<double>(totalCalls),
                    totalCalls, frames,
                    static_cast<unsigned long long>(CtrSingleScreenMeasureTestHook::Hits(composer) - hitsBefore),
                    static_cast<unsigned long long>(CtrSingleScreenMeasureTestHook::Misses(composer) - missesBefore),
                    static_cast<unsigned long long>(sink & 0xFFFFFFFFULL));
    };

    runDirectCase("measure_ndc_direct_hits", false);
    runDirectCase("measure_ndc_direct_27_3", true);

    // Moving lower-screen sprite miss sub-benchmarks (every call changes a
    // position uniform, matching the World 3-2 24-vertex and 6-vertex lower-
    // screen misses with one active input register).
    auto runMovingMissCase = [&](const char* label, uint32_t vtxCount, uint32_t stride,
                                 uint32_t fmt0, const std::vector<float>& vbFloats,
                                 const Sm3dlPicaShaderState& sh,
                                 std::array<std::array<float, 4>, 96> floats,
                                 uint32_t moveRow, uint32_t moveLane = 0U) {
        constexpr uint32_t kMissVtxOff = 0x00070000U;
        Require(memory.WriteBytes(kGuestBase + kMissVtxOff,
                                  {reinterpret_cast<const uint8_t*>(vbFloats.data()),
                                   vbFloats.size() * sizeof(float)}),
                "write moving-miss vb");
        Sm3dlPicaPhysicalMemoryView physView(
            memory, {Sm3dlPicaPhysicalMemoryRegion{kPhysBase, kGuestBase, kMemSize}});
        Sm3dlNativePicaSubmissionQueue queue(physView, true);
        CtrSingleScreenComposer composer(queue, physView);
        std::array<uint32_t, 0x300> regs{};
        regs[0x041U] = EncodeFloat24Bench(120.0F);
        regs[0x043U] = EncodeFloat24Bench(160.0F);
        regs[0x04FU] = 1U;
        regs[0x050U] = 0x03020100U;
        regs[0x200U] = kPhysBase >> 3U;
        regs[0x201U] = fmt0;
        regs[0x202U] = 0U;
        regs[0x203U] = kMissVtxOff;
        regs[0x204U] = 0U;
        regs[0x205U] = (stride << 16U) | (1U << 28U);
        regs[0x228U] = vtxCount;
        regs[0x22AU] = 0U;
        regs[0x2B9U] = 0U;
        regs[0x2BAU] = 0U;
        regs[0x2BBU] = 0U;
        regs[0x2BDU] = 1U;
        Sm3dlPicaDecodedDrawState state;
        Require(DecodeSm3dlPicaDrawState(regs, false, state, &error), error);
        std::array<std::array<float, 4>, 16> defs{};
        for (auto& d : defs) d = {0.0F, 0.0F, 0.0F, 1.0F};

        // Warmup shader decode & memo slot.
        for (size_t w = 0U; w < 8U; ++w) {
            CtrSingleScreenMeasureTestHook::AdvanceFrame(composer);
            floats[moveRow][moveLane] = 0.5F + static_cast<float>(w) * 0.01F;
            const auto b = CtrSingleScreenMeasureTestHook::MeasureNdc(
                composer, regs, sh, floats, defs, false, state, false, false);
            Require(b.Known, "moving-miss warmup bounds not known");
        }

        const size_t iters = std::max<size_t>(totalDraws / 2U, 1000U);
        const uint64_t missesBefore = CtrSingleScreenMeasureTestHook::Misses(composer);
        const uint64_t evalsBefore = CtrSingleScreenMeasureTestHook::MeasureEvaluations(composer);
        uint64_t sink = 0U;
        const auto start = Clock::now();
        for (size_t i = 0U; i < iters; ++i) {
            CtrSingleScreenMeasureTestHook::AdvanceFrame(composer);
            floats[moveRow][moveLane] = 0.1F + static_cast<float>(i) * 0.0005F;
            const auto b = CtrSingleScreenMeasureTestHook::MeasureNdc(
                composer, regs, sh, floats, defs, false, state, false, false);
            uint32_t x0 = 0U, y0 = 0U, x1 = 0U, y1 = 0U;
            std::memcpy(&x0, &b.MinX, 4U);
            std::memcpy(&y0, &b.MinY, 4U);
            std::memcpy(&x1, &b.MaxX, 4U);
            std::memcpy(&y1, &b.MaxY, 4U);
            sink = (sink * 1315423911ULL) ^ (uint64_t{x0} ^ (uint64_t{y0} << 16U)) ^
                   (uint64_t{x1} ^ (uint64_t{y1} << 24U));
        }
        const auto elapsedNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        const uint64_t misses = CtrSingleScreenMeasureTestHook::Misses(composer) - missesBefore;
        const uint64_t evals = CtrSingleScreenMeasureTestHook::MeasureEvaluations(composer) - evalsBefore;
        std::printf("%-28s %8.1f ns/miss    (%zu misses, %.1f evals/miss, sink=%llx)\n",
                    label,
                    static_cast<double>(elapsedNs) / static_cast<double>(iters),
                    static_cast<size_t>(misses),
                    static_cast<double>(evals) / static_cast<double>(std::max<uint64_t>(misses, 1U)),
                    static_cast<unsigned long long>(sink & 0xFFFFFFFFULL));
    };

    // 1. 24v 4-quad MOVA sprite (MakeDraw shape, 16 distinct corners across 4 quads)
    {
        std::vector<float> vb;
        constexpr std::array<std::array<float, 2>, 6> c6{
            {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}, {0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}}};
        for (uint32_t q = 0U; q < 4U; ++q) {
            for (const auto& c : c6) {
                vb.push_back(c[0]);
                vb.push_back(c[1]);
                vb.push_back(static_cast<float>(q));
            }
        }
        Sm3dlPicaShaderState sh;
        sh.Swizzles[0] = Asm::Descriptor("x", "zzzz");
        sh.Swizzles[1] = Asm::Descriptor("xyzw");
        sh.Swizzles[2] = Asm::Descriptor("xy", "xyzw", "zwzw", "xyzw");
        sh.Swizzles[3] = Asm::Descriptor("xy", "yxyx", "xzxz", "ywyw");
        sh.Swizzles[4] = Asm::Descriptor("zw");
        sh.SwizzleWordCount = 5U;
        sh.Program[0] = Asm::F1(Asm::MOVA, 0, Asm::V(0), 0, 0);
        sh.Program[1] = Asm::F1(Asm::MOV, Asm::R(1), Asm::C(8), 0, 1, Asm::A0X);
        sh.Program[2] = Asm::Mad(Asm::R(0), Asm::V(0), Asm::R(1), Asm::R(1), 2);
        sh.Program[3] = Asm::F1(Asm::MOV, Asm::R(3), Asm::C(1), 0, 1);
        sh.Program[4] = Asm::Mad(Asm::O(0), Asm::R(0), Asm::C(1), Asm::R(3), 3);
        sh.Program[5] = Asm::F1(Asm::MOV, Asm::O(0), Asm::C(2), 0, 4);
        sh.Program[6] = Asm::F2(Asm::END, 0, 0);
        sh.ProgramWordCount = 7U;
        std::array<std::array<float, 4>, 96> fl{};
        fl[1] = {-1.0F / 120.0F, 1.0F, -1.0F / 160.0F, 1.0F};
        fl[2] = {0.0F, 0.0F, 0.5F, 1.0F};
        for (uint32_t q = 0U; q < 4U; ++q) {
            fl[8U + q] = {10.0F + static_cast<float>(q) * 40.0F, 20.0F, 32.0F, 32.0F};
        }
        runMovingMissCase("miss_24v_mova_4quad", 24U, 12U, 0xBU, vb, sh, fl, 8U, 0U);
        std::vector<float> vb6(vb.begin(), vb.begin() + 18);
        runMovingMissCase("miss_6v_mova_sprite", 6U, 12U, 0xBU, vb6, sh, fl, 8U, 0U);
    }

    // 2. 24v 1-register 16-selector MOVA sprite (16 distinct uniform indices 0..15)
    {
        std::vector<float> vb;
        for (uint32_t q = 0U; q < 4U; ++q) {
            const uint32_t b = q * 4U;
            for (const uint32_t idx : {b, b + 1U, b + 2U, b + 2U, b + 1U, b + 3U}) {
                vb.push_back(static_cast<float>(idx));
                vb.push_back(0.0F);
                vb.push_back(0.0F);
                vb.push_back(1.0F);
            }
        }
        Sm3dlPicaShaderState sh;
        sh.Swizzles[0] = Asm::Descriptor("x", "xxxx");
        sh.Swizzles[1] = Asm::Descriptor("xyzw");
        sh.Swizzles[2] = Asm::Descriptor("zw");
        sh.SwizzleWordCount = 3U;
        sh.Program[0] = Asm::F1(Asm::MOVA, 0, Asm::V(0), 0, 0);
        sh.Program[1] = Asm::F1(Asm::MOV, Asm::R(0), Asm::C(10), 0, 1, Asm::A0X);
        sh.Program[2] = Asm::F1(Asm::ADD, Asm::O(0), Asm::C(1), Asm::R(0), 1);
        sh.Program[3] = Asm::F1(Asm::MOV, Asm::O(0), Asm::C(2), 0, 2);
        sh.Program[4] = Asm::F2(Asm::END, 0, 0);
        sh.ProgramWordCount = 5U;
        std::array<std::array<float, 4>, 96> fl{};
        fl[1] = {0.0F, 0.0F, 0.0F, 0.0F};
        fl[2] = {0.0F, 0.0F, 0.5F, 1.0F};
        for (uint32_t k = 0U; k < 16U; ++k) {
            fl[10U + k] = {-0.8F + static_cast<float>(k) * 0.1F, -0.5F, 0.0F, 1.0F};
        }
        runMovingMissCase("miss_24v_mova_16sel", 24U, 16U, 0xFU, vb, sh, fl, 1U, 0U);
    }

    // 3. 24v 4-quad DP4 ortho sprite (axis-aligned & rotated) + 24v LOOP + dead-IFC ubershader
    {
        std::vector<float> vb;
        for (uint32_t q = 0U; q < 4U; ++q) {
            const float x0 = 10.0F + static_cast<float>(q) * 50.0F;
            const float y0 = 20.0F + static_cast<float>(q) * 18.0F;
            const std::array<std::array<float, 2>, 6> pts{
                {{x0, y0}, {x0 + 30.0F, y0}, {x0, y0 + 24.0F},
                 {x0, y0 + 24.0F}, {x0 + 30.0F, y0}, {x0 + 30.0F, y0 + 24.0F}}};
            for (const auto& p : pts) {
                vb.push_back(p[0]);
                vb.push_back(p[1]);
                vb.push_back(0.5F);
                vb.push_back(1.0F);
            }
        }
        Sm3dlPicaShaderState dp4;
        dp4.Swizzles[0] = Asm::Descriptor("x", "xyzw", "xyzw");
        dp4.Swizzles[1] = Asm::Descriptor("y", "xyzw", "xyzw");
        dp4.Swizzles[2] = Asm::Descriptor("z", "xyzw", "xyzw");
        dp4.Swizzles[3] = Asm::Descriptor("w", "xyzw", "xyzw");
        dp4.SwizzleWordCount = 4U;
        dp4.Program[0] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(4), Asm::V(0), 0);
        dp4.Program[1] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(5), Asm::V(0), 1);
        dp4.Program[2] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(6), Asm::V(0), 2);
        dp4.Program[3] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(7), Asm::V(0), 3);
        dp4.Program[4] = Asm::F2(Asm::END, 0, 0);
        dp4.ProgramWordCount = 5U;
        std::array<std::array<float, 4>, 96> fl{};
        fl[4] = {0.0F, -1.0F / 120.0F, 0.0F, 1.0F};
        fl[5] = {-1.0F / 160.0F, 0.0F, 0.0F, 1.0F};
        fl[6] = {0.0F, 0.0F, 1.0F, 0.0F};
        fl[7] = {0.0F, 0.0F, 0.0F, 1.0F};
        fl[10] = {1.0F, 2.0F, 0.0F, 0.0F};
        fl[11] = {-0.5F, 1.5F, 0.0F, 0.0F};
        fl[12] = {0.25F, -0.75F, 0.0F, 0.0F};
        runMovingMissCase("miss_24v_dp4_ortho", 24U, 16U, 0xFU, vb, dp4, fl, 4U, 3U);
        runMovingMissCase("miss_24v_dp4_rotated", 24U, 16U, 0xFU, vb, dp4, fl, 4U, 0U);

        Sm3dlPicaShaderState uber;
        uber.Swizzles[0] = Asm::Descriptor("xyzw");
        uber.Swizzles[1] = Asm::Descriptor("x", "xyzw", "xyzw");
        uber.Swizzles[2] = Asm::Descriptor("y", "xyzw", "xyzw");
        uber.Swizzles[3] = Asm::Descriptor("z", "xyzw", "xyzw");
        uber.Swizzles[4] = Asm::Descriptor("w", "xyzw", "xyzw");
        uber.SwizzleWordCount = 5U;
        uber.IntegerUniforms[0] = {2U, 0U, 1U, 0U};
        size_t pc = 0U;
        uber.Program[pc++] = Asm::F1(Asm::MOV, Asm::R(0), Asm::V(0), 0, 0);
        uber.Program[pc++] = Asm::F3(Asm::LOOP, 3U, 0U, 0U);
        uber.Program[pc++] = Asm::F1(Asm::ADD, Asm::R(0), Asm::C(10), Asm::R(0), 0, 3);
        uber.Program[pc++] = Asm::F2(Asm::NOP, 0, 0);
        uber.Program[pc++] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(4), Asm::R(0), 1);
        uber.Program[pc++] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(5), Asm::R(0), 2);
        uber.Program[pc++] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(6), Asm::R(0), 3);
        uber.Program[pc++] = Asm::F1(Asm::DP4, Asm::O(0), Asm::C(7), Asm::R(0), 4);
        uber.Program[pc++] = Asm::Cmp(Asm::C(10), Asm::V(0), Asm::LT, Asm::EQ, 0);
        uber.Program[pc++] = Asm::F2(Asm::IFC, 11U, 1U, Asm::CondX, true, false);
        uber.Program[pc++] = Asm::F1(Asm::MOV, Asm::O(1), Asm::C(10), 0, 0);
        uber.Program[pc++] = Asm::F1(Asm::MOV, Asm::O(1), Asm::C(11), 0, 0);
        uber.Program[pc++] = Asm::F2(Asm::END, 0, 0);
        uber.ProgramWordCount = pc;
        runMovingMissCase("miss_24v_loop_ifc_uber", 24U, 16U, 0xFU, vb, uber, fl, 10U, 0U);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string_view mode = "both";
    size_t plans = 10000U;
    bool canonicalStateIds = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg.starts_with("--mode=")) {
            mode = arg.substr(7U);
        } else if (arg.starts_with("--plans=")) {
            plans = static_cast<size_t>(std::strtoull(arg.substr(8U).data(), nullptr, 10));
        } else if (arg.starts_with("--canonical-state-ids=")) {
            canonicalStateIds = arg.substr(22U) != "0";
        } else {
            Fail("unknown argument: " + std::string(arg));
        }
    }
    if (plans == 0U) Fail("--plans must be positive");
    // Match the console configuration (copy_callers.c: SM3DL_CANONICAL_STATE_IDS=0).
    SetSm3dlPicaCanonicalStateIdsEnabled(canonicalStateIds);
    const bool copyCallersMode = std::getenv("MM_OUT") != nullptr;

    if (mode == "plan") {
        RunPlanBenchmark(plans, copyCallersMode);
    } else if (mode == "pipeline") {
        RunPipelineBenchmark(plans);
    } else if (mode == "gx") {
        RunGxWorkerBenchmark(plans);
    } else if (mode == "measure_ndc") {
        RunMeasureNdcBenchmark(plans);
    } else if (mode == "rigid") {
        RunRigidInterpBenchmark(plans);
    } else if (mode == "render_step") {
        RunRenderStepBenchmark(plans);
    } else if (mode == "both") {
        RunPlanBenchmark(plans, copyCallersMode);
        RunPipelineBenchmark(plans);
    } else if (mode == "all") {
        RunPlanBenchmark(plans, copyCallersMode);
        RunPipelineBenchmark(plans);
        RunGxWorkerBenchmark(plans);
        RunMeasureNdcBenchmark(plans);
        RunRigidInterpBenchmark(plans);
        RunRenderStepBenchmark(plans);
    } else {
        Fail("unknown --mode (expected plan, pipeline, gx, measure_ndc, rigid, render_step, both or all)");
    }
    return 0;
}
