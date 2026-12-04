#pragma once

#include <filesystem>

namespace Sm3dlNativeGame {

struct Sm3dlRuntimePathOverrides {
  std::filesystem::path ExecutablePath;
  std::filesystem::path DataRoot;
  std::filesystem::path ActiveTitleState;
  std::filesystem::path TitleDirectory;
  std::filesystem::path ModulePath;
  std::filesystem::path CacheDirectory;
  std::filesystem::path ContentIndexPath;
  std::filesystem::path ResourceRoot;
  std::filesystem::path ControlConfigPath;
  std::filesystem::path ConfigurationPath;
};

struct Sm3dlRuntimeLayout {
  std::filesystem::path DataRoot;
  std::filesystem::path TitleDirectory;
  std::filesystem::path ModulePath;
  std::filesystem::path CacheDirectory;
  std::filesystem::path ContentIndexPath;
  std::filesystem::path ResourceRoot;
  std::filesystem::path ControlConfigPath;
  std::filesystem::path ConfigurationPath;
};

std::filesystem::path DefaultSm3dlDataRoot(
    const std::filesystem::path &executablePath);
std::filesystem::path DefaultSm3dlActiveTitleState(
    const std::filesystem::path &executablePath);

Sm3dlRuntimeLayout ResolveSm3dlRuntimeLayout(
    const Sm3dlRuntimePathOverrides &overrides);

} // namespace Sm3dlNativeGame
