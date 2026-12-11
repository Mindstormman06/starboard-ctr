#pragma once

// The console compiles the stages no pack holds into
// shadercache/compiled/<key>.dksh, keyed by the GLSL text alone. A runtime
// linked with another shader compiler (UAM) would read the binaries the old
// one made: the folder names the compiler that filled it (.compiler) and
// its stages are removed when that changes.

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace Fast::Deko3d {

inline constexpr std::string_view kCompiledCacheStampName = ".compiler";

struct CompiledCacheReset {
    bool Changed = false;
    size_t Removed = 0;
};

// A compiled stage's file name: 16 hex digits and ".dksh".
[[nodiscard]] inline bool IsCompiledStageName(std::string_view name) noexcept {
    return name.size() == 21U && name.substr(16) == ".dksh";
}

// Removes the compiled stages when `dir` was filled by a compiler other than
// `identity` (or by one that left no stamp), then records `identity`. An
// empty identity (a build without UAM) changes nothing.
inline CompiledCacheReset ResetCompiledCacheForCompiler(const std::filesystem::path& dir,
                                                        std::string_view identity) {
    CompiledCacheReset result;
    if (identity.empty()) {
        return result;
    }
    const std::filesystem::path stampPath = dir / kCompiledCacheStampName;
    std::string stamp;
    if (std::ifstream in(stampPath); in) {
        std::getline(in, stamp);
    }
    if (stamp == identity) {
        return result;
    }
    result.Changed = true;
    std::vector<std::filesystem::path> stages;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(dir, error)) {
        if (IsCompiledStageName(entry.path().filename().string())) {
            stages.push_back(entry.path());
        }
    }
    for (const auto& stage : stages) {
        std::error_code removeError;
        if (std::filesystem::remove(stage, removeError)) {
            ++result.Removed;
        }
    }
    // A stamp cut short reads as another compiler: the folder is emptied once more.
    std::ofstream out(stampPath, std::ios::trunc);
    out << identity << '\n';
    return result;
}

} // namespace Fast::Deko3d
