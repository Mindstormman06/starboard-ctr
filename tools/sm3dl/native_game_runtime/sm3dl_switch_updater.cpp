#include "sm3dl_switch_updater.h"

#include "sm3dl/sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

#if defined(__SWITCH__) && defined(SM3DL_ENABLE_SWITCH_UPDATER_CURL)
#include <curl/curl.h>
#include <mutex>
#include <switch.h>
#endif

namespace Sm3dlNativeGame {
namespace {

constexpr uint32_t kSupportedSchemaVersion = 1U;
constexpr uint64_t kMinNroSize = 0x80U;
constexpr uint64_t kMaxNroSize = 64ULL * 1024ULL * 1024ULL;
constexpr size_t kNroMagicOffset = 0x10U;
constexpr size_t kNroSizeOffset = 0x18U;

bool SetError(std::string* error, std::string_view message) {
    if (error != nullptr) {
        *error = std::string(message);
    }
    return false;
}

bool ParseUint32Strict(std::string_view text, uint32_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    uint64_t value = 0U;
    for (char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10U + static_cast<uint64_t>(ch - '0');
        if (value > std::numeric_limits<uint32_t>::max()) {
            return false;
        }
    }
    out = static_cast<uint32_t>(value);
    return true;
}

bool IsValidSha256Hex(std::string_view hex, std::string& normalizedLower) {
    if (hex.size() != 64U) {
        return false;
    }
    normalizedLower.resize(64U);
    for (size_t i = 0U; i < 64U; ++i) {
        const unsigned char c = static_cast<unsigned char>(hex[i]);
        if (!std::isxdigit(c)) {
            return false;
        }
        normalizedLower[i] = static_cast<char>(std::tolower(c));
    }
    return true;
}

uint32_t ReadU32Le(std::span<const uint8_t> bytes, size_t offset) noexcept {
    uint32_t value = 0U;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

} // namespace

bool ParseSwitchSemver(std::string_view text, SwitchSemver& out) noexcept {
    out = SwitchSemver{};
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
        text.remove_prefix(1U);
    }
    if (text.empty()) {
        return false;
    }
    const size_t plusPos = text.find('+');
    if (plusPos != std::string_view::npos) {
        text = text.substr(0U, plusPos);
    }
    std::string_view core = text;
    std::string_view pre;
    const size_t dashPos = text.find('-');
    if (dashPos != std::string_view::npos) {
        core = text.substr(0U, dashPos);
        pre = text.substr(dashPos + 1U);
        if (pre.empty()) {
            return false;
        }
    }
    const size_t dot1 = core.find('.');
    if (dot1 == std::string_view::npos) {
        return false;
    }
    const size_t dot2 = core.find('.', dot1 + 1U);
    if (dot2 == std::string_view::npos || core.find('.', dot2 + 1U) != std::string_view::npos) {
        return false;
    }
    if (!ParseUint32Strict(core.substr(0U, dot1), out.Major) ||
        !ParseUint32Strict(core.substr(dot1 + 1U, dot2 - dot1 - 1U), out.Minor) ||
        !ParseUint32Strict(core.substr(dot2 + 1U), out.Patch)) {
        return false;
    }
    out.PreRelease = std::string(pre);
    return true;
}

int CompareSwitchSemver(const SwitchSemver& a, const SwitchSemver& b) noexcept {
    if (a.Major != b.Major) {
        return a.Major < b.Major ? -1 : 1;
    }
    if (a.Minor != b.Minor) {
        return a.Minor < b.Minor ? -1 : 1;
    }
    if (a.Patch != b.Patch) {
        return a.Patch < b.Patch ? -1 : 1;
    }
    const bool aPre = !a.PreRelease.empty();
    const bool bPre = !b.PreRelease.empty();
    if (aPre != bPre) {
        return aPre ? -1 : 1;
    }
    if (a.PreRelease == b.PreRelease) {
        return 0;
    }
    return a.PreRelease < b.PreRelease ? -1 : 1;
}

bool ValidateSwitchReleaseUrl(std::string_view url) noexcept {
    if (url.size() < 24U || url.size() > 1024U) {
        return false;
    }
    constexpr std::string_view kAllowedPrefixes[] = {
        "https://github.com/",
        "https://objects.githubusercontent.com/",
        "https://release-assets.githubusercontent.com/",
    };
    bool prefixOk = false;
    for (std::string_view prefix : kAllowedPrefixes) {
        if (url.starts_with(prefix) && url.size() > prefix.size()) {
            prefixOk = true;
            break;
        }
    }
    if (!prefixOk) {
        return false;
    }
    for (unsigned char c : url) {
        if (c <= 0x20U || c >= 0x7FU || c == '\\') {
            return false;
        }
    }
    if (url.find("..") != std::string_view::npos) {
        return false;
    }
    return true;
}

std::string ComputeSha256Hex(std::span<const uint8_t> bytes) {
    const auto digest = sm3dl::module::detail::Sha256(bytes);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64U, '0');
    for (size_t i = 0U; i < digest.size(); ++i) {
        out[i * 2U] = kHex[(digest[i] >> 4U) & 0x0FU];
        out[i * 2U + 1U] = kHex[digest[i] & 0x0FU];
    }
    return out;
}

bool ParseSwitchReleaseManifestJson(std::string_view jsonText,
                                    SwitchReleaseManifest& out,
                                    std::string* error) {
    out = SwitchReleaseManifest{};
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    } catch (const std::exception& ex) {
        return SetError(error, std::string("invalid release manifest JSON: ") + ex.what());
    }
    if (!root.is_object()) {
        return SetError(error, "release manifest root must be a JSON object");
    }

    auto readUint = [&](const char* key, uint64_t& dst) -> bool {
        if (!root.contains(key) || !root[key].is_number_unsigned()) {
            return SetError(error, std::string("missing or invalid unsigned field: ") + key);
        }
        dst = root[key].get<uint64_t>();
        return true;
    };
    auto readString = [&](const char* key, std::string& dst, bool required) -> bool {
        if (!root.contains(key)) {
            if (required) {
                return SetError(error, std::string("missing required string field: ") + key);
            }
            dst.clear();
            return true;
        }
        if (!root[key].is_string()) {
            return SetError(error, std::string("invalid string field: ") + key);
        }
        dst = root[key].get<std::string>();
        if (required && dst.empty()) {
            return SetError(error, std::string("empty required string field: ") + key);
        }
        return true;
    };

    uint64_t schema = 0U;
    uint64_t pluginAbi = 0U;
    uint64_t writeObsAbi = 0U;
    if (!readUint("schema_version", schema) ||
        !readString("version", out.Version, true) ||
        !readString("tag", out.Tag, false) ||
        !readString("commit", out.Commit, false) ||
        !readString("published_at", out.PublishedAt, false) ||
        !readUint("title_plugin_abi", pluginAbi) ||
        !readUint("memory_write_obs_abi", writeObsAbi) ||
        !readString("nro_url", out.NroUrl, true) ||
        !readString("nro_sha256", out.NroSha256, true) ||
        !readUint("nro_size", out.NroSize) ||
        !readString("notes", out.Notes, false)) {
        return false;
    }

    if (schema != kSupportedSchemaVersion) {
        return SetError(error, "unsupported release manifest schema_version");
    }
    SwitchSemver parsed{};
    if (!ParseSwitchSemver(out.Version, parsed)) {
        return SetError(error, "invalid semantic version in release manifest");
    }
    if (pluginAbi == 0U || pluginAbi > std::numeric_limits<uint32_t>::max() ||
        writeObsAbi == 0U || writeObsAbi > std::numeric_limits<uint32_t>::max()) {
        return SetError(error, "invalid ABI version in release manifest");
    }
    if (!ValidateSwitchReleaseUrl(out.NroUrl)) {
        return SetError(error, "release manifest nro_url is not an allowed GitHub HTTPS URL");
    }
    std::string lowerSha;
    if (!IsValidSha256Hex(out.NroSha256, lowerSha)) {
        return SetError(error, "release manifest nro_sha256 must be 64 hex characters");
    }
    if (out.NroSize < kMinNroSize || out.NroSize > kMaxNroSize) {
        return SetError(error, "release manifest nro_size is out of valid bounds");
    }

    out.SchemaVersion = static_cast<uint32_t>(schema);
    out.TitlePluginAbi = static_cast<uint32_t>(pluginAbi);
    out.MemoryWriteObsAbi = static_cast<uint32_t>(writeObsAbi);
    out.NroSha256 = std::move(lowerSha);
    return true;
}

SwitchUpdateEvaluation EvaluateSwitchUpdate(const SwitchInstalledVersion& installed,
                                            const SwitchReleaseManifest& manifest) {
    SwitchSemver cur{};
    SwitchSemver remote{};
    if (!ParseSwitchSemver(installed.Version, cur) ||
        !ParseSwitchSemver(manifest.Version, remote)) {
        return {SwitchUpdateStatus::Invalid, "Invalid version format."};
    }
    if (CompareSwitchSemver(remote, cur) <= 0) {
        return {SwitchUpdateStatus::UpToDate, "Already up to date (" + installed.Version + ")."};
    }
    if (manifest.TitlePluginAbi != installed.TitlePluginAbi ||
        manifest.MemoryWriteObsAbi != installed.MemoryWriteObsAbi) {
        return {
            SwitchUpdateStatus::RequiresPcRebuild,
            "Update " + manifest.Version +
                " changes the title plugin ABI and requires rebuilding sm3dl_title_aot.so on PC."};
    }
    return {
        SwitchUpdateStatus::Available,
        "Update " + manifest.Version + " is available and compatible with your installed title plugin."};
}

bool VerifyNroImageBytes(std::span<const uint8_t> bytes,
                         const SwitchReleaseManifest& manifest,
                         std::string* error) {
    if (bytes.size() < kMinNroSize || bytes.size() != manifest.NroSize) {
        return SetError(error, "downloaded NRO size does not match release manifest");
    }
    if (bytes[kNroMagicOffset + 0U] != 'N' || bytes[kNroMagicOffset + 1U] != 'R' ||
        bytes[kNroMagicOffset + 2U] != 'O' || bytes[kNroMagicOffset + 3U] != '0') {
        return SetError(error, "downloaded file does not contain a valid Switch NRO0 header");
    }
    const uint32_t headerSize = ReadU32Le(bytes, kNroSizeOffset);
    if (headerSize < kMinNroSize || headerSize > bytes.size()) {
        return SetError(error, "NRO0 header reports invalid image size");
    }
    if (headerSize < bytes.size()) {
        if (bytes.size() - headerSize < 4U ||
            bytes[headerSize + 0U] != 'A' || bytes[headerSize + 1U] != 'S' ||
            bytes[headerSize + 2U] != 'E' || bytes[headerSize + 3U] != 'T') {
            return SetError(error, "NRO trailing asset section is missing ASET magic");
        }
    }
    const std::string actualSha = ComputeSha256Hex(bytes);
    if (actualSha != manifest.NroSha256) {
        return SetError(error, "downloaded NRO SHA-256 mismatch (expected " +
                                   manifest.NroSha256 + ", got " + actualSha + ")");
    }
    return true;
}

bool StageAndSwapNroFile(const std::filesystem::path& targetNroPath,
                         std::span<const uint8_t> nroBytes,
                         const SwitchReleaseManifest& manifest,
                         std::string* error) {
    if (targetNroPath.empty()) {
        return SetError(error, "empty target NRO path");
    }
    if (!VerifyNroImageBytes(nroBytes, manifest, error)) {
        return false;
    }

    const std::filesystem::path partPath = targetNroPath.string() + ".part";
    const std::filesystem::path bakPath = targetNroPath.string() + ".bak";
    std::error_code ec;

    if (const auto parent = targetNroPath.parent_path(); !parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return SetError(error, "could not create target directory: " + ec.message());
        }
    }

    // 1. Write staged .part file and flush cleanly.
    {
        std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            return SetError(error, "could not open staged file: " + partPath.string());
        }
        out.write(reinterpret_cast<const char*>(nroBytes.data()),
                  static_cast<std::streamsize>(nroBytes.size()));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(partPath, ec);
            return SetError(error, "failed writing staged NRO file");
        }
    }

    // 2. Re-read staged .part from storage and verify SHA-256 + NRO0 header to catch SD corruption.
    {
        std::ifstream verifyIn(partPath, std::ios::binary | std::ios::ate);
        if (!verifyIn) {
            std::filesystem::remove(partPath, ec);
            return SetError(error, "could not re-open staged NRO for verification");
        }
        const std::streamoff diskSize = verifyIn.tellg();
        if (diskSize < 0 || static_cast<uint64_t>(diskSize) != manifest.NroSize) {
            verifyIn.close();
            std::filesystem::remove(partPath, ec);
            return SetError(error, "staged NRO size mismatch on storage");
        }
        std::vector<uint8_t> diskBytes(static_cast<size_t>(diskSize));
        verifyIn.seekg(0, std::ios::beg);
        if (!verifyIn.read(reinterpret_cast<char*>(diskBytes.data()), diskSize)) {
            verifyIn.close();
            std::filesystem::remove(partPath, ec);
            return SetError(error, "failed re-reading staged NRO from storage");
        }
        if (!VerifyNroImageBytes(diskBytes, manifest, error)) {
            std::filesystem::remove(partPath, ec);
            return false;
        }
    }

    // 3. Swap: remove stale .bak, move current -> .bak, move .part -> target (with rollback).
    std::filesystem::remove(bakPath, ec);
    ec.clear();
    const bool hadExisting = std::filesystem::exists(targetNroPath, ec);
    if (hadExisting) {
        std::filesystem::rename(targetNroPath, bakPath, ec);
        if (ec) {
            std::filesystem::remove(partPath, ec);
            return SetError(error, "could not back up existing NRO before swap");
        }
    }

    std::filesystem::rename(partPath, targetNroPath, ec);
    if (ec) {
        const std::string swapErr = ec.message();
        std::error_code rollbackEc;
        if (hadExisting) {
            std::filesystem::rename(bakPath, targetNroPath, rollbackEc);
        }
        std::filesystem::remove(partPath, rollbackEc);
        return SetError(error, "failed moving staged NRO into place (rolled back): " + swapErr);
    }

    if (hadExisting) {
        std::filesystem::remove(bakPath, ec);
    }
    return true;
}

namespace {

std::string FormatSizeMiB(uint64_t bytes) {
    char buf[32];
    const double mib = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mib >= 0.1) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", mib);
    } else {
        const unsigned long long kib =
            static_cast<unsigned long long>((bytes + 1023U) / 1024U);
        std::snprintf(buf, sizeof(buf), "%llu KB", kib);
    }
    return buf;
}

std::string TruncateUiText(std::string_view text, size_t maxChars) {
    if (text.size() <= maxChars) {
        return std::string(text);
    }
    if (maxChars <= 3U) {
        return std::string(text.substr(0U, maxChars));
    }
    return std::string(text.substr(0U, maxChars - 3U)) + "...";
}

bool EndsWithNroInsensitive(std::string_view text) noexcept {
    if (text.size() < 4U) {
        return false;
    }
    const size_t n = text.size();
    return text[n - 4U] == '.' &&
           std::tolower(static_cast<unsigned char>(text[n - 3U])) == 'n' &&
           std::tolower(static_cast<unsigned char>(text[n - 2U])) == 'r' &&
           std::tolower(static_cast<unsigned char>(text[n - 1U])) == 'o';
}

} // namespace

std::string ResolveSwitchSelfNroPath(std::string_view argv0) {
    static constexpr const char* kDefaultNroPath = "sdmc:/switch/sm3dl/sm3dl.nro";
    if (argv0.empty() || argv0.size() > 512U || !EndsWithNroInsensitive(argv0)) {
        return kDefaultNroPath;
    }
    if (argv0.find("..") != std::string_view::npos) {
        return kDefaultNroPath;
    }
    for (unsigned char c : argv0) {
        if (c <= 0x1FU || c >= 0x7FU || c == '\\') {
            return kDefaultNroPath;
        }
    }
    if (argv0.starts_with("sdmc:/") && argv0.size() > 10U) {
        return std::string(argv0);
    }
    if (argv0.starts_with("/") && argv0.size() > 5U) {
        return std::string("sdmc:") + std::string(argv0);
    }
    return kDefaultNroPath;
}

SwitchUpdaterUiController::SwitchUpdaterUiController(SwitchInstalledVersion installed,
                                                     std::string manifestUrl)
    : mInstalled(std::move(installed)), mManifestUrl(std::move(manifestUrl)) {}

void SwitchUpdaterUiController::SetManifestUrl(std::string manifestUrl) {
    std::lock_guard<std::mutex> lock(mMutex);
    mManifestUrl = std::move(manifestUrl);
}

std::string SwitchUpdaterUiController::ManifestUrl() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mManifestUrl;
}

SwitchUpdaterUiAction SwitchUpdaterUiController::Activate(
    SwitchReleaseManifest* outManifestToInstall) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mPhase == SwitchUpdaterUiPhase::Checking ||
        mPhase == SwitchUpdaterUiPhase::Downloading) {
        return SwitchUpdaterUiAction::None;
    }
    if (mPhase == SwitchUpdaterUiPhase::InstalledReadyToRestart) {
        return SwitchUpdaterUiAction::RestartApp;
    }
    if (mPhase == SwitchUpdaterUiPhase::UpdateAvailable && mHasPendingManifest) {
        mPhase = SwitchUpdaterUiPhase::Downloading;
        mDownloadedBytes = 0U;
        mTotalBytes = mPendingManifest.NroSize;
        mProgressPercent = 0U;
        mErrorMessage.clear();
        mManualRelaunchNote = false;
        if (outManifestToInstall != nullptr) {
            *outManifestToInstall = mPendingManifest;
        }
        return SwitchUpdaterUiAction::StartDownloadAndInstall;
    }
    if (!ValidateSwitchReleaseUrl(mManifestUrl)) {
        mPhase = SwitchUpdaterUiPhase::Error;
        mHasPendingManifest = false;
        mErrorMessage = mManifestUrl.empty()
                            ? "No update URL configured (config/update_url)"
                            : "Update URL is not an allowed GitHub HTTPS URL";
        return SwitchUpdaterUiAction::None;
    }
    mPhase = SwitchUpdaterUiPhase::Checking;
    mHasPendingManifest = false;
    mManualRelaunchNote = false;
    mErrorMessage.clear();
    return SwitchUpdaterUiAction::StartCheck;
}

void SwitchUpdaterUiController::OnCheckCompleted(bool ok,
                                                 const SwitchReleaseManifest& manifest,
                                                 std::string_view error) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!ok) {
        mPhase = SwitchUpdaterUiPhase::Error;
        mHasPendingManifest = false;
        mErrorMessage = error.empty() ? "Could not reach GitHub Releases" : std::string(error);
        return;
    }
    const SwitchUpdateEvaluation eval = EvaluateSwitchUpdate(mInstalled, manifest);
    switch (eval.Status) {
    case SwitchUpdateStatus::UpToDate:
        mPhase = SwitchUpdaterUiPhase::UpToDate;
        mPendingManifest = manifest;
        mHasPendingManifest = false;
        mErrorMessage.clear();
        break;
    case SwitchUpdateStatus::Available:
        mPhase = SwitchUpdaterUiPhase::UpdateAvailable;
        mPendingManifest = manifest;
        mHasPendingManifest = true;
        mErrorMessage.clear();
        break;
    case SwitchUpdateStatus::RequiresPcRebuild:
        mPhase = SwitchUpdaterUiPhase::RequiresPcRebuild;
        mPendingManifest = manifest;
        mHasPendingManifest = false;
        mErrorMessage.clear();
        break;
    case SwitchUpdateStatus::Invalid:
        mPhase = SwitchUpdaterUiPhase::Error;
        mHasPendingManifest = false;
        mErrorMessage = eval.Message;
        break;
    }
}

void SwitchUpdaterUiController::OnDownloadProgress(uint64_t downloadedBytes,
                                                   uint64_t totalBytes) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mPhase != SwitchUpdaterUiPhase::Downloading) {
        return;
    }
    mDownloadedBytes = downloadedBytes;
    if (totalBytes > 0U) {
        mTotalBytes = totalBytes;
        const uint64_t pct =
            downloadedBytes >= totalBytes ? 100U : (downloadedBytes * 100U) / totalBytes;
        mProgressPercent = static_cast<uint8_t>(std::min<uint64_t>(100U, pct));
    }
}

void SwitchUpdaterUiController::OnInstallCompleted(bool ok, std::string_view error) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!ok) {
        mPhase = SwitchUpdaterUiPhase::Error;
        mErrorMessage = error.empty() ? "Update install failed" : std::string(error);
        return;
    }
    mInstalled.Version = mPendingManifest.Version;
    mPhase = SwitchUpdaterUiPhase::InstalledReadyToRestart;
    mProgressPercent = 100U;
    mManualRelaunchNote = false;
    mErrorMessage.clear();
}

void SwitchUpdaterUiController::OnReloadUnavailable(std::string_view detail) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mPhase != SwitchUpdaterUiPhase::InstalledReadyToRestart) {
        return;
    }
    mManualRelaunchNote = true;
    mErrorMessage = std::string(detail);
}

SwitchUpdaterUiSnapshot SwitchUpdaterUiController::Snapshot() const {
    std::lock_guard<std::mutex> lock(mMutex);
    SwitchUpdaterUiSnapshot snap;
    snap.Phase = mPhase;
    snap.ProgressPercent = mProgressPercent;
    snap.HasPendingManifest = mHasPendingManifest;
    snap.PendingManifest = mPendingManifest;
    switch (mPhase) {
    case SwitchUpdaterUiPhase::Idle:
        snap.ChipText = "check";
        snap.NoteText = "Current " + mInstalled.Version + " - press A to check GitHub Releases";
        break;
    case SwitchUpdaterUiPhase::Checking:
        snap.ChipText = "checking";
        snap.NoteText = "Checking GitHub Releases...";
        break;
    case SwitchUpdaterUiPhase::UpToDate:
        snap.ChipText = "current";
        snap.NoteText = "Already up to date (" + mInstalled.Version + ") - press A to check again";
        break;
    case SwitchUpdaterUiPhase::UpdateAvailable:
        snap.ChipText = "install";
        snap.NoteText = "Version " + mPendingManifest.Version + " (" +
                        FormatSizeMiB(mPendingManifest.NroSize) + ") - press A to install";
        break;
    case SwitchUpdaterUiPhase::RequiresPcRebuild:
        snap.ChipText = "PC build";
        snap.NoteText =
            "Version " + mPendingManifest.Version + " needs a PC rebuild of sm3dl_title_aot.so";
        break;
    case SwitchUpdaterUiPhase::Downloading:
        if (mProgressPercent >= 100U) {
            snap.ChipText = "verifying";
            snap.NoteText = "Verifying and installing " + mPendingManifest.Version + "...";
        } else {
            snap.ChipText = std::to_string(mProgressPercent) + "%";
            snap.NoteText = "Downloading " + mPendingManifest.Version + " (" +
                            std::to_string(mProgressPercent) + "%)...";
        }
        break;
    case SwitchUpdaterUiPhase::InstalledReadyToRestart:
        snap.ChipText = "restart";
        snap.NoteText = mManualRelaunchNote
                            ? "Updated to " + mInstalled.Version +
                                  " - close and reopen from Homebrew Menu"
                            : "Updated to " + mInstalled.Version + " - press A to restart now";
        break;
    case SwitchUpdaterUiPhase::Error:
        snap.ChipText = "retry";
        snap.NoteText = "Update error: " + TruncateUiText(mErrorMessage, 68U);
        break;
    }
    return snap;
}

#if defined(__SWITCH__) && defined(SM3DL_ENABLE_SWITCH_UPDATER_CURL)
namespace {

constexpr uint64_t kMaxManifestBytes = 64ULL * 1024ULL;

struct CurlBufferState {
    std::vector<uint8_t>* Buffer = nullptr;
    uint64_t MaxBytes = 0U;
    uint64_t ExpectedTotal = 0U;
    SwitchUpdateProgressCallback Progress = nullptr;
    void* ProgressUser = nullptr;
    bool Overflowed = false;
};

size_t CurlWriteBytesCallback(char* ptr, size_t size, size_t nmemb, void* userdata) noexcept {
    auto* state = static_cast<CurlBufferState*>(userdata);
    if (state == nullptr || state->Buffer == nullptr) {
        return 0U;
    }
    if (size != 0U && nmemb > std::numeric_limits<size_t>::max() / size) {
        state->Overflowed = true;
        return 0U;
    }
    const size_t chunk = size * nmemb;
    if (chunk > state->MaxBytes || state->Buffer->size() > state->MaxBytes - chunk) {
        state->Overflowed = true;
        return 0U;
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(ptr);
    try {
        state->Buffer->insert(state->Buffer->end(), bytes, bytes + chunk);
    } catch (...) {
        state->Overflowed = true;
        return 0U;
    }
    if (state->Progress != nullptr) {
        state->Progress(static_cast<uint64_t>(state->Buffer->size()),
                        state->ExpectedTotal, state->ProgressUser);
    }
    return chunk;
}

struct ScopedSwitchSockets {
    bool Active = false;
    ScopedSwitchSockets() noexcept {
        Active = R_SUCCEEDED(socketInitializeDefault());
    }
    ~ScopedSwitchSockets() noexcept {
        if (Active) {
            socketExit();
        }
    }
};

bool FetchGitHubHttpsBytes(std::string_view url,
                           uint64_t maxBytes,
                           uint64_t expectedTotal,
                           std::vector<uint8_t>& out,
                           SwitchUpdateProgressCallback progress,
                           void* progressUser,
                           std::string* error) {
    out.clear();
    if (!ValidateSwitchReleaseUrl(url)) {
        return SetError(error, "URL is not an allowed GitHub HTTPS release URL");
    }
    ScopedSwitchSockets sockets;
    if (!sockets.Active) {
        return SetError(error, "could not initialise Switch network sockets (is Wi-Fi connected?)");
    }
    static std::once_flag curlInitOnce;
    static CURLcode curlInitResult = CURLE_FAILED_INIT;
    std::call_once(curlInitOnce, []() {
        curlInitResult = curl_global_init(CURL_GLOBAL_DEFAULT);
    });
    if (curlInitResult != CURLE_OK) {
        return SetError(error, "curl_global_init failed");
    }
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        return SetError(error, "curl_easy_init failed");
    }
    if (expectedTotal > 0U && expectedTotal <= maxBytes) {
        out.reserve(static_cast<size_t>(expectedTotal));
    }
    CurlBufferState state{&out, maxBytes, expectedTotal, progress, progressUser, false};
    const std::string urlStr(url);
    curl_easy_setopt(curl, CURLOPT_URL, urlStr.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "sm3dl-switch-updater/1");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteBytesCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);

    const CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    const char* effectiveUrl = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effectiveUrl);
    const bool effectiveAllowed =
        effectiveUrl != nullptr && ValidateSwitchReleaseUrl(effectiveUrl);
    curl_easy_cleanup(curl);

    if (state.Overflowed) {
        out.clear();
        return SetError(error, "HTTPS response exceeded maximum allowed size");
    }
    if (rc != CURLE_OK) {
        out.clear();
        return SetError(error, std::string("HTTPS request failed: ") + curl_easy_strerror(rc));
    }
    if (httpCode != 200L) {
        out.clear();
        return SetError(error, "HTTPS request returned status " + std::to_string(httpCode));
    }
    if (!effectiveAllowed) {
        out.clear();
        return SetError(error, "HTTPS redirect left allowed GitHub release hosts");
    }
    return true;
}

} // namespace

bool FetchSwitchReleaseManifestHttps(std::string_view manifestUrl,
                                     SwitchReleaseManifest& out,
                                     std::string* error) {
    std::vector<uint8_t> body;
    if (!FetchGitHubHttpsBytes(manifestUrl, kMaxManifestBytes, 0U, body, nullptr, nullptr, error)) {
        return false;
    }
    const std::string_view text(reinterpret_cast<const char*>(body.data()), body.size());
    return ParseSwitchReleaseManifestJson(text, out, error);
}

bool DownloadAndInstallSwitchUpdateHttps(const SwitchReleaseManifest& manifest,
                                         const std::filesystem::path& targetNroPath,
                                         SwitchUpdateProgressCallback progress,
                                         void* progressUserData,
                                         std::string* error) {
    if (manifest.NroSize < kMinNroSize || manifest.NroSize > kMaxNroSize) {
        return SetError(error, "manifest NRO size is out of bounds");
    }
    std::vector<uint8_t> nroBytes;
    if (!FetchGitHubHttpsBytes(manifest.NroUrl, manifest.NroSize, manifest.NroSize,
                               nroBytes, progress, progressUserData, error)) {
        return false;
    }
    return StageAndSwapNroFile(targetNroPath, nroBytes, manifest, error);
}

bool ScheduleSwitchNroReload(const char* nroPath, std::string* error) noexcept {
    if (nroPath == nullptr || nroPath[0] == '\0') {
        return SetError(error, "empty reload NRO path");
    }
    if (!envHasNextLoad()) {
        return SetError(error, "Homebrew Loader does not support automatic relaunch; please reopen manually");
    }
    const Result rc = envSetNextLoad(nroPath, nroPath);
    if (R_FAILED(rc)) {
        return SetError(error, "envSetNextLoad failed");
    }
    return true;
}
#endif

} // namespace Sm3dlNativeGame
