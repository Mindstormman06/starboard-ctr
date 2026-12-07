#pragma once

#include <filesystem>
#include <string>

namespace Sm3dlNativeGame {
// Set once, before the first ABI query. The module stays loaded for process life.
void ConfigureTitlePlugin(const std::filesystem::path& path);
// Non-empty when Switch dynamic title plugin loading failed; empty otherwise.
const std::string& SwitchTitlePluginLoadError() noexcept;
}
