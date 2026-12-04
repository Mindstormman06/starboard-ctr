#pragma once

#include "fast/sm3dl/graphics_settings_window.h"
#include "sm3dl_native_control_config.h"
#include "sm3dl_top_screen_config.h"

#include <memory>

namespace Sm3dlNativeGame {

std::shared_ptr<Fast::Sm3dl::GraphicsSettingsPanelTab>
CreateNativeControlsSettingsPanel(
    std::shared_ptr<NativeControlConfigRuntime> controls,
    std::shared_ptr<TopScreenUiConfigRuntime> topScreen);

} // namespace Sm3dlNativeGame
