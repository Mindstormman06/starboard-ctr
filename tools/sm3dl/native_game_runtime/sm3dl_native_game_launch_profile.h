#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

inline constexpr const char* kNativeGameLaunchProfileFormat =
    "sm3dl_native_game_launch_profile_v1";

std::filesystem::path DefaultNativeGameLaunchProfilePath(
    const std::filesystem::path& executablePath);

std::vector<std::string> LoadNativeGameLaunchProfile(
    const std::filesystem::path& profilePath);

} // namespace Sm3dlNativeGame
