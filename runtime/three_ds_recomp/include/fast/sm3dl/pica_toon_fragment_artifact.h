#pragma once
#include "fast/renderer3ds/pica_fragment_artifact.h"

namespace Fast::Sm3dl {
// Keep generated program data private to the toon module, out of backend TUs.
std::span<const Renderer3ds::PicaFragmentArtifact> ToonFragmentArtifacts();
}
