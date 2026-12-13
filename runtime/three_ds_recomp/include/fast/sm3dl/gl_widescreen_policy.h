#pragma once

#include "fast/sm3dl/scene_presentation_policy.h"
#if defined(__SWITCH__)
#include "fast/backends/gfx_deko3d.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>

namespace Fast::Sm3dl {

// Widescreen of the OpenGL backend (Switch and desktop GL).
//
// The PC Vulkan backend already renders the top-screen target in the window format, and the
// projection hook (ResolveScenePresentationPolicy) widens the frustum in the same
// proportion. GL renders the native 400x240 target (x scale N) and presents it in
// 5:3 with bars; with this option on, it widens only the horizontally presented axis of the
// top-screen target (480x400 stored rotated), to the
// window proportion, and the hook widens the FOV by the same ratio. With it
// off, the hook must use the native aspect, otherwise the scene comes out squeezed
// inside the 5:3.
//
// Read once: on the Switch from sdmc:/switch/sm3dl/config/widescreen ("1" enables,
// "0" disables; without the file the console default applies, on); elsewhere from the
// variable SM3DL_GL_WIDESCREEN (without it, off).
[[nodiscard]] inline bool ParseGlWidescreenSetting(const std::string& text,
                                                   bool fallback) noexcept {
    for (const char c : text) {
        if (c == '1' || c == 'y' || c == 'Y' || c == 't' || c == 'T')
            return true;
        if (c == '0' || c == 'n' || c == 'N' || c == 'f' || c == 'F')
            return false;
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
    }
    return fallback;
}

[[nodiscard]] inline bool GlWidescreenEnabled() {
    static const bool enabled = [] {
#if defined(__SWITCH__)
        constexpr bool kConsoleDefault = true;
        std::ifstream file(Fast::Deko3d::SwitchPath("config/widescreen"));
        std::string text;
        if (!file || !std::getline(file, text))
            return kConsoleDefault;
        return ParseGlWidescreenSetting(text, kConsoleDefault);
#else
        const char* value = std::getenv("SM3DL_GL_WIDESCREEN");
        return value != nullptr && ParseGlWidescreenSetting(value, false);
#endif
    }();
    return enabled;
}

// How much the presented horizontal axis of the top screen grows relative to the
// native 400 to fill an output of `width`x`height` (1 = no widening).
// It only widens (outputs narrower than 5:3 keep the bars), and at most
// up to 21:9 so the target does not overflow.
[[nodiscard]] inline float GlWidescreenFactor(std::uint32_t width,
                                              std::uint32_t height) noexcept {
    if (width == 0U || height == 0U)
        return 1.0F;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    if (!std::isfinite(aspect) || aspect <= kNativeTopScreenAspect + 1.0e-4F)
        return 1.0F;
    return std::min(aspect / kNativeTopScreenAspect, (21.0F / 9.0F) / kNativeTopScreenAspect);
}

} // namespace Fast::Sm3dl
