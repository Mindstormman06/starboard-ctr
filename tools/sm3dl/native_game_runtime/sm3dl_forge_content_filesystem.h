#pragma once

#include "sm3dl/rooted_filesystem_backend.h"

#include <filesystem>
#include <memory>
#include <string>

namespace Sm3dlNativeGame {

std::unique_ptr<sm3dl::module::RootedFilesystemBackendV1>
CreateSm3dlForgeContentFilesystem(
    const std::filesystem::path& contentIndexPath,
    const std::filesystem::path& saveRootOverride = {},
    std::string* error = nullptr);

} // namespace Sm3dlNativeGame
