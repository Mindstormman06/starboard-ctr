#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Sm3dlNativeGame {

struct SwitchSemver {
    uint32_t Major = 0U;
    uint32_t Minor = 0U;
    uint32_t Patch = 0U;
    std::string PreRelease;
};

struct SwitchReleaseManifest {
    uint32_t SchemaVersion = 0U;
    std::string Version;
    std::string Tag;
    std::string Commit;
    std::string PublishedAt;
    uint32_t TitlePluginAbi = 0U;
    uint32_t MemoryWriteObsAbi = 0U;
    std::string NroUrl;
    std::string NroSha256;
    uint64_t NroSize = 0U;
    std::string Notes;
};

struct SwitchInstalledVersion {
    std::string Version;
    uint32_t TitlePluginAbi = 0U;
    uint32_t MemoryWriteObsAbi = 0U;
};

enum class SwitchUpdateStatus {
    Invalid,
    UpToDate,
    Available,
    RequiresPcRebuild,
};

struct SwitchUpdateEvaluation {
    SwitchUpdateStatus Status = SwitchUpdateStatus::Invalid;
    std::string Message;
};

// Parses a semantic version string such as "0.2.1", "v1.0.0", or "0.2.0-rc1".
[[nodiscard]] bool ParseSwitchSemver(std::string_view text, SwitchSemver& out) noexcept;

// Returns <0 if a < b, 0 if equal, >0 if a > b (pre-release < stable).
[[nodiscard]] int CompareSwitchSemver(const SwitchSemver& a, const SwitchSemver& b) noexcept;

// Returns true iff url is an HTTPS GitHub Release asset URL with no whitespace or control bytes.
[[nodiscard]] bool ValidateSwitchReleaseUrl(std::string_view url) noexcept;

// Computes lowercase 64-character hex SHA-256 of bytes.
[[nodiscard]] std::string ComputeSha256Hex(std::span<const uint8_t> bytes);

// Parses and validates a sm3dl-switch-release.json v1 manifest.
[[nodiscard]] bool ParseSwitchReleaseManifestJson(std::string_view jsonText,
                                                  SwitchReleaseManifest& out,
                                                  std::string* error = nullptr);

// Decides whether an in-console NRO update can be applied directly, is already
// current, or requires a PC rebuild of the user's title plugin (ABI mismatch).
[[nodiscard]] SwitchUpdateEvaluation EvaluateSwitchUpdate(
    const SwitchInstalledVersion& installed,
    const SwitchReleaseManifest& manifest);

// Verifies that bytes match manifest.NroSize, contain a valid Switch NRO0
// header (magic at +0x10 and valid embedded size at +0x18), and match manifest.NroSha256.
[[nodiscard]] bool VerifyNroImageBytes(std::span<const uint8_t> bytes,
                                       const SwitchReleaseManifest& manifest,
                                       std::string* error = nullptr);

// Atomically stages, re-verifies on disk, and swaps targetNroPath via
// .part/.bak with automatic rollback on rename failure.
[[nodiscard]] bool StageAndSwapNroFile(const std::filesystem::path& targetNroPath,
                                       std::span<const uint8_t> nroBytes,
                                       const SwitchReleaseManifest& manifest,
                                       std::string* error = nullptr);

#if defined(__SWITCH__) && defined(SM3DL_ENABLE_SWITCH_UPDATER_CURL)
using SwitchUpdateProgressCallback = void (*)(uint64_t downloadedBytes,
                                              uint64_t totalBytes,
                                              void* userData);

// Fetches and parses sm3dl-switch-release.json over verified HTTPS (libcurl +
// mbedtls using Horizon OS system root CAs). Strictly opt-in: caller invokes
// only after explicit user action in the Settings menu.
[[nodiscard]] bool FetchSwitchReleaseManifestHttps(std::string_view manifestUrl,
                                                   SwitchReleaseManifest& out,
                                                   std::string* error = nullptr);

// Downloads the NRO referenced by manifest over verified HTTPS, validates NRO0
// header + SHA-256, and atomically swaps targetNroPath via StageAndSwapNroFile.
[[nodiscard]] bool DownloadAndInstallSwitchUpdateHttps(
    const SwitchReleaseManifest& manifest,
    const std::filesystem::path& targetNroPath,
    SwitchUpdateProgressCallback progress = nullptr,
    void* progressUserData = nullptr,
    std::string* error = nullptr);

// Requests that the Switch Homebrew Loader relaunch nroPath when this process exits.
[[nodiscard]] bool ScheduleSwitchNroReload(const char* nroPath,
                                           std::string* error = nullptr) noexcept;
#endif

} // namespace Sm3dlNativeGame
