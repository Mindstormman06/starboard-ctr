#pragma once
#include "fast/sm3dl/pica_surface_coordinates.h"

#ifdef ENABLE_SM3DL_VULKAN

#include "fast/sm3dl/effect_graph_pass_barriers.h"
#include "fast/sm3dl/graphics_settings.h"
#include "fast/sm3dl/hiz_reflection.h"
#include "fast/sm3dl/scene_view_runtime.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <string>

namespace Fast::Sm3dl {

class NriInteropContext;
struct NriEffectGraphTransientImageBinding;

class HiZReflectionPass final {
  public:
    HiZReflectionPass();
    ~HiZReflectionPass();
    HiZReflectionPass(const HiZReflectionPass&) = delete;
    HiZReflectionPass& operator=(const HiZReflectionPass&) = delete;

    bool Initialize(VkPhysicalDevice physicalDevice, VkDevice device,
                    NriInteropContext& interop);
    bool Configure(const NriEffectGraphTransientImageBinding& output,
                   VkImage colorImage, VkFormat colorFormat,
                   VkImage hiZImage, VkFormat hiZFormat,
                   VkImage normalImage, VkFormat normalFormat,
                   VkImage materialImage, VkFormat materialFormat);
    bool Execute(VkCommandBuffer commandBuffer, uint32_t frameSlot,
                 uint32_t hiZMipCount,
                 const PerspectiveViewState& view,
                 const EffectsSettings& settings,
                 const EffectPassBarrierPlan& barrierPlan,
                 std::optional<PicaSurfaceCoordinates> coordinates = std::nullopt,
                 const HiZWaterUniforms& water = {},
                 const Renderer3ds::PicaWaterMap* waterMap = nullptr, uint64_t waterMapVersion = 0);
    void InvalidateScreenResources();
    void Shutdown();

    [[nodiscard]] bool Available() const;
    [[nodiscard]] VkImage OutputImage() const;
    [[nodiscard]] VkImageView OutputView() const;
    [[nodiscard]] bool OutputsOwnedByNri() const;
    [[nodiscard]] bool ComputeOwnedByNri() const;
    [[nodiscard]] bool BarriersOwnedByNri() const;
    [[nodiscard]] const EffectPassBarrierExecution& LastBarrierExecution()
        const;
    [[nodiscard]] const std::string& UnavailableReason() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};

} // namespace Fast::Sm3dl

#endif
