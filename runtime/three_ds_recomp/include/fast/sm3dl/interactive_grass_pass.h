#pragma once

#ifdef ENABLE_SM3DL_VULKAN

#include "fast/sm3dl/effect_geometry_provider_plan.h"
#include "fast/sm3dl/grass_interaction_field.h"
#include "fast/sm3dl/grass_placement_cache.h"
#include "fast/sm3dl/pica_attachment_contract.h"
#include "fast/sm3dl/toon_surface_response.h"
#include "fast/renderer3ds/pica_resolved_draw_stream.h"
#include "fast/renderer3ds/pica_scene_payloads.h"
#include "fast/renderer/shaderc_compiler.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <array>
#include <memory>
#include <filesystem>
#include <string>

namespace Fast {
class Sm3dlVulkanGpuProfiler;
}
namespace Fast::Sm3dl {

struct NriDirectionalShadowHistorySnapshot;

class InteractiveGrassPass final {
  public:
    InteractiveGrassPass();
    ~InteractiveGrassPass();
    InteractiveGrassPass(const InteractiveGrassPass&) = delete;
    InteractiveGrassPass& operator=(const InteractiveGrassPass&) = delete;

    bool Initialize(VkPhysicalDevice physicalDevice, VkDevice device,
                    Renderer::CachedPassShaderCompiler& shaders,
                    VkRenderPass canonicalRenderPass,
                    VkRenderPass instrumentedRenderPass,
                    VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    bool dynamicRendering = false,
                    VkFormat depthFormat = VK_FORMAT_UNDEFINED,
                    // The device's persisted pipeline cache (optional).
                    VkPipelineCache pipelineCache = VK_NULL_HANDLE);
    bool Prepare(VkCommandBuffer commandBuffer, uint32_t width, uint32_t height,
                 const ::Fast::Renderer3ds::PicaPerspectiveCameraState& view, const InteractiveGrassSettings& settings,
                 const ToonSurfaceParameters& toon, ::Fast::Renderer3ds::PicaResolvedDrawStreamView scene,
                 uint64_t frameId, uint64_t renderTargetNamespace, uint32_t framebufferColorPhysicalAddress,
                 uint32_t frameSlot, const EffectGeometryProviderPlan& providerPlan,
                 const NriDirectionalShadowHistorySnapshot& shadowHistory,
                 const std::array<float, 2>& jitterPixels = {}, bool temporalJitter = false,
                 bool temporalMotion = false, Fast::Sm3dlVulkanGpuProfiler* profiler = nullptr);
    bool DrawPrepared(VkCommandBuffer commandBuffer, uint32_t width,
                      uint32_t height,
                      const EffectGeometryProviderPlan& providerPlan,
                      const PicaAttachmentRequirements& attachments);
    void SetCacheDirectory(std::filesystem::path directory);
    void ResetTemporalState();
    void Shutdown();

    [[nodiscard]] uint32_t LastBladeCount() const;
    [[nodiscard]] uint32_t LastMotionBladeCount() const;
    [[nodiscard]] const std::string& UnavailableReason() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};

} // namespace Fast::Sm3dl

#endif
