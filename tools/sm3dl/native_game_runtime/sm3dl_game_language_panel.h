#pragma once
#include "fast/sm3dl/graphics_settings_window.h"
#include "sm3dl_game_language.h"
#include <memory>
namespace Sm3dlNativeGame {
std::shared_ptr<Fast::Sm3dl::GraphicsSettingsPanelTab>
CreateGameLanguagePanel(std::shared_ptr<GameLanguageSettings> settings);
}
