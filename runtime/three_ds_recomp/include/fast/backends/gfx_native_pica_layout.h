#pragma once

#include "sm3dl/renderer/ui_presentation_layout.h"

#include <cstdint>

namespace Fast {

using GfxNativePicaPresentationRect =
    ::Sm3dl::Renderer::UiPresentationRect;

inline GfxNativePicaPresentationRect FitNativePicaPresentation(
    uint32_t targetWidth, uint32_t targetHeight, float logicalWidth,
    float logicalHeight) noexcept {
    return ::Sm3dl::Renderer::FitUiPresentation(
        targetWidth, targetHeight, logicalWidth, logicalHeight);
}

} // namespace Fast
