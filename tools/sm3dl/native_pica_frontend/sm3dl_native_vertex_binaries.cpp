// Title-specific precompiled vertex SPIR-V artifacts.
// No title-derived vertex binaries are embedded in the repository; PICA vertex
// programs are translated at runtime from the player's own title data.
#include "sm3dl_native_vertex_binaries.h"

namespace Sm3dlNativeGame {

std::span<const Fast::Renderer3ds::PicaVertexArtifact> TitleVertexArtifacts() {
    return {};
}

std::span<const Fast::Renderer::PassShaderArtifact> TitlePassArtifacts() {
    return {};
}

} // namespace Sm3dlNativeGame
