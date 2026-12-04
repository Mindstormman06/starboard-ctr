#pragma once

#ifdef ENABLE_SM3DL_VULKAN

#include "fast/sm3dl/renderer_validation_telemetry.h"

#include <vulkan/vulkan.h>

#include <vector>

namespace Fast {

// Owns the optional Vulkan debug messenger and its instance-creation
// contract. Validation is enabled only by SM3DL_VULKAN_VALIDATION=1.
class Sm3dlVulkanValidation final {
  public:
    Sm3dlVulkanValidation() = default;
    ~Sm3dlVulkanValidation();
    Sm3dlVulkanValidation(const Sm3dlVulkanValidation&) = delete;
    Sm3dlVulkanValidation& operator=(
        const Sm3dlVulkanValidation&) = delete;

    void ConfigureFromEnvironment(
        std::vector<const char*>& instanceExtensions,
        Sm3dl::RendererValidationTelemetry& telemetry);
    void ApplyTo(VkInstanceCreateInfo& createInfo);
    void Initialize(VkInstance instance);
    void Shutdown();

    [[nodiscard]] bool Enabled() const;

  private:
    static VKAPI_ATTR VkBool32 VKAPI_CALL Callback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT types,
        const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
        void* userData);

    Sm3dl::RendererValidationTelemetry* mTelemetry = nullptr;
    VkInstance mInstance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT mMessenger = VK_NULL_HANDLE;
    VkDebugUtilsMessengerCreateInfoEXT mCreateInfo{};
    std::vector<const char*> mLayers;
    bool mEnabled = false;
};

} // namespace Fast

#endif
