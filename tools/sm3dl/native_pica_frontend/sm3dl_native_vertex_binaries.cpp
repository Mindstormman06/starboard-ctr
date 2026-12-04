// Generated translated SM3DL title vertex SPIR-V. Not title-neutral code.
// Source: original SHBIN interfaces + maintained GLSL wrapper and translated body.
// Citra/Azahar translator donor: GPL-2.0-or-later; preserve donor notices.
// Regenerate sm3dl_native_vertex.spvpack with
// tools/renderer/tev_program/build_vertex_artifacts (see the provenance JSON).
#include "sm3dl_native_vertex_binaries.h"
#include "fast/renderer/spirv_pack.h"

namespace Sm3dlNativeGame {
namespace {
SM3DL_SPIRV_PACK_EMBED_BEGIN
alignas(16) const unsigned char kPack[] = {
#if SM3DL_SPIRV_PACK_EMBED
#embed "sm3dl_native_vertex.spvpack"
#else
#include "sm3dl_native_vertex.spvpack.inc"
#endif
};
SM3DL_SPIRV_PACK_EMBED_END
const std::vector<Fast::Renderer::SpirvPackEntry>& Entries() {
    static const auto entries = Fast::Renderer::ReadSpirvPack(kPack);
    return entries;
}
} // namespace

std::span<const Fast::Renderer3ds::PicaVertexArtifact> TitleVertexArtifacts() {
    static const auto artifacts = Fast::Renderer3ds::PicaVertexArtifactsFromPack(Entries());
    return artifacts;
}
std::span<const Fast::Renderer::PassShaderArtifact> TitlePassArtifacts() {
    static const auto artifacts = Fast::Renderer::PassShaderArtifactsFromPack(Entries());
    return artifacts;
}
} // namespace Sm3dlNativeGame
