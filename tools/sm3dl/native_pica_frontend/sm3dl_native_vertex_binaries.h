#pragma once
// Generated translated SM3DL title vertex SPIR-V. Not title-neutral code.
// Source: original SHBIN interfaces + maintained GLSL wrapper and translated body.
// Citra/Azahar translator donor: GPL-2.0-or-later; preserve donor notices.
// Regenerate sm3dl_native_vertex.spvpack with
// tools/renderer/tev_program/build_vertex_artifacts (see the provenance JSON).
#include "fast/renderer3ds/pica_vertex_artifact.h"
#include "fast/renderer/pass_shader_artifact.h"

namespace Sm3dlNativeGame {
std::span<const Fast::Renderer3ds::PicaVertexArtifact> TitleVertexArtifacts();
std::span<const Fast::Renderer::PassShaderArtifact> TitlePassArtifacts();
} // namespace Sm3dlNativeGame
