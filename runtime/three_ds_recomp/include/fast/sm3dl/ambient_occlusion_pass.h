#pragma once
#ifdef ENABLE_SM3DL_VULKAN

#include "fast/sm3dl/effect_graph_pass_barriers.h"
#include "fast/sm3dl/graphics_settings.h"
#include "fast/sm3dl/pica_surface_coordinates.h"
#include "fast/sm3dl/scene_view_runtime.h"
#include <vulkan/vulkan.h>
#include <memory>
#include <string>

namespace Fast::Sm3dl {
class NriInteropContext;
struct NriEffectGraphTransientImageBinding;

class AmbientOcclusionPass final {
  public:
    AmbientOcclusionPass();
    ~AmbientOcclusionPass();
    AmbientOcclusionPass(const AmbientOcclusionPass&) = delete;
    AmbientOcclusionPass& operator=(const AmbientOcclusionPass&) = delete;
    bool Initialize(VkPhysicalDevice physicalDevice, VkDevice device, NriInteropContext& interop);
    bool Configure(const NriEffectGraphTransientImageBinding& output, VkImage depth, VkFormat depthFormat,
                   VkImage normal, VkFormat normalFormat);
    bool Execute(uint32_t frameSlot, const PerspectiveViewState& view, bool wBuffer, const EffectsSettings& settings,
                 const EffectPassBarrierPlan& barriers, PicaSurfaceCoordinates coordinates);
    void InvalidateScreenResources();
    void Shutdown();
    [[nodiscard]] bool Available() const;
    [[nodiscard]] VkImage OutputImage() const;
    [[nodiscard]] VkImageView OutputView() const;
    [[nodiscard]] bool OutputOwnedByNri() const;
    [[nodiscard]] const EffectPassBarrierExecution& LastBarrierExecution() const;
    [[nodiscard]] const std::string& UnavailableReason() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};
} // namespace Fast::Sm3dl
#endif
