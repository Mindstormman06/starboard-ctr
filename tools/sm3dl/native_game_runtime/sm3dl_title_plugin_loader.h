#pragma once

#include <filesystem>
#include <string>

namespace Sm3dlNativeGame {
// Set once, before the first ABI query. The module stays loaded for process life.
void ConfigureTitlePlugin(const std::filesystem::path& path);
// Non-empty when Switch dynamic title plugin loading failed; empty otherwise.
const std::string& SwitchTitlePluginLoadError() noexcept;
// Where the Switch title plugin was mapped ("base=0x... size=0x... mode=...");
// empty before it loads. Atmosphere crash reports give absolute addresses:
// address - base is the offset in the plugin file's mapped image.
const std::string& SwitchTitlePluginMapping() noexcept;
}
