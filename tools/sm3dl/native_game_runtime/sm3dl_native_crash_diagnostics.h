#pragma once

#include <filesystem>
#include <string>

namespace Sm3dlNativeGame {

bool InstallWholeAotCrashDiagnostics(const std::filesystem::path& directory,
                                     std::string* error = nullptr);

bool WriteWholeAotDiagnosticMinidump(const std::filesystem::path& path,
                                     std::string* error = nullptr);

} // namespace Sm3dlNativeGame
