#pragma once

#ifdef ENABLE_SM3DL_VULKAN

#include "fast/sm3dl/cacao_settings_profile.h"
#include "fast/sm3dl/effect_graph_pass_barriers.h"
#include "fast/sm3dl/pica_surface_coordinates.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace Fast::Sm3dl {

class NriInteropContext;
struct NriEffectGraphTransientImageBinding;

class CacaoPass final {
  public:
    CacaoPass();
    ~CacaoPass();
    CacaoPass(const CacaoPass&) = delete;
    CacaoPass& operator=(const CacaoPass&) = delete;

    bool Initialize(VkPhysicalDevice physicalDevice, VkDevice device,
                    NriInteropContext& interop);
    bool Configure(const NriEffectGraphTransientImageBinding& output,
                   VkImageView depthView,
                   VkImageView picaNormalGuideView,
                   const CacaoSettings& settings);
    bool Execute(VkCommandBuffer commandBuffer,
                 const std::array<float, 16>& projection,
                 const EffectPassBarrierPlan& barrierPlan,
                 std::optional<PicaSurfaceCoordinates> coordinates = std::nullopt);
    void InvalidateScreenResources();
    void Shutdown();

    [[nodiscard]] bool Available() const;
    [[nodiscard]] VkImage OutputImage() const;
    [[nodiscard]] VkImageView OutputView() const;
    [[nodiscard]] bool OutputOwnedByNri() const;
    [[nodiscard]] CacaoNormalSource NormalSource() const;
    [[nodiscard]] bool UsesPicaNormalGuide() const;
    [[nodiscard]] const EffectPassBarrierExecution& LastBarrierExecution()
        const;
    [[nodiscard]] const std::string& UnavailableReason() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};

} // namespace Fast::Sm3dl

#endif
