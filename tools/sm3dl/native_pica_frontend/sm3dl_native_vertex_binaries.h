#pragma once
// Optional title-specific precompiled vertex SPIR-V artifacts.
// No title-derived vertex binaries are embedded in the repository.
#include "fast/renderer3ds/pica_vertex_artifact.h"
#include "fast/renderer/pass_shader_artifact.h"

namespace Sm3dlNativeGame {
std::span<const Fast::Renderer3ds::PicaVertexArtifact> TitleVertexArtifacts();
std::span<const Fast::Renderer::PassShaderArtifact> TitlePassArtifacts();
} // namespace Sm3dlNativeGame
