#include "fast/sm3dl/pica_extension_schedule.h"

namespace Fast::Sm3dl {

::Fast::Renderer::ExtensionPassSchedulePlan
BuildPicaEffectPassSchedulePlan(
    const CompiledEffectGraph& graph, std::string_view passName,
    EffectContractKind expectedContract) noexcept {
    if (!graph.Valid()) {
        return {};
    }
    const auto* pass = graph.FindPass(passName);
    if (pass == nullptr || pass->Contract != expectedContract) {
        return {};
    }
    return ::Fast::Renderer::BuildExtensionPassSchedulePlan(
        ::Fast::Renderer::StableExtensionPassId(pass->Name), pass->Stage, pass->FallbackStage);
}

} // namespace Fast::Sm3dl
