#include "fast/sm3dl/nri_ngx_vulkan_requirements.h"

#include "fast/sm3dl/dlss_module_loader.h"

#include <array>

namespace Fast::Sm3dl {

const NriNgxVulkanRequirements& GetNriNgxVulkanRequirements() {
    static const NriNgxVulkanRequirements requirements = [] {
        NriNgxVulkanRequirements result;
        // NGX is the DLSS module's (sm3dl/dlss_module.h); the runtime
        // links nothing of it.
        const Sm3dlDlssModule* module = DlssModule();
        if (module == nullptr) {
            result.RuntimeVersion = "unknown";
            result.Reason = DlssModuleUnavailableReason();
            return result;
        }
        result.RuntimeVersion = module->RuntimeVersion != nullptr ? module->RuntimeVersion : "unknown";
        Sm3dlDlssVulkanRequirements extensions{};
        std::array<char, 256> reason{};
        if (module->VulkanRequirements(&extensions, reason.data(), reason.size()) == 0) {
            result.Reason = reason.data();
            return result;
        }
        for (uint32_t index = 0; index < extensions.InstanceExtensionCount; ++index)
            result.InstanceExtensions.emplace_back(extensions.InstanceExtensions[index]);
        for (uint32_t index = 0; index < extensions.DeviceExtensionCount; ++index)
            result.DeviceExtensions.emplace_back(extensions.DeviceExtensions[index]);
        result.Available = true;
        return result;
    }();
    return requirements;
}

} // namespace Fast::Sm3dl
