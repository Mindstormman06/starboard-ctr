#pragma once
#include "fast/sm3dl/graphics_settings_window.h"
#include <filesystem>
#include <memory>
namespace Sm3dlNativeGame {
// Debug menu tab "Video": resolution (dock and handheld) and frame rate,
// saved to `config` (sm3dl_video_settings.h) for the next start.
std::shared_ptr<Fast::Sm3dl::GraphicsSettingsPanelTab>
CreateVideoSettingsPanel(std::filesystem::path config);
}
