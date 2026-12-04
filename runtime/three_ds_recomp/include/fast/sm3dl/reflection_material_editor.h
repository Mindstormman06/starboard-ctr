#pragma once

#include "fast/sm3dl/graphics_settings.h"
#include "fast/sm3dl/texture_catalog_runtime.h"

namespace Fast::Sm3dl {

// Draws profile parameters for the reflection rule assigned to the exact
// catalog identity.
// Catalog browsing and assignment are owned by the shared texture viewer.
bool DrawReflectionMaterialControls(
    const TextureCatalogEntry& texture,
    EffectsSettings& effects);

} // namespace Fast::Sm3dl
