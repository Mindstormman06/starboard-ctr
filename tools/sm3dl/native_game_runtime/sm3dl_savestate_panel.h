#pragma once
#include "fast/sm3dl/graphics_settings_window.h"
#include "sm3dl_savestate_library.h"
#include <memory>
namespace Sm3dlNativeGame {
// F1 "Save states": the F5/Shift+F5 and F8/Shift+F8 actions as buttons, the
// save folder (default beside the executable) and the state F8 loads.
std::shared_ptr<Fast::Sm3dl::GraphicsSettingsPanelTab>
CreateSavestatePanel(std::shared_ptr<SavestateLibrary> library);
} // namespace Sm3dlNativeGame
