// Host tests for sm3dl_switch_updater.{h,cpp}: semver comparison, release URL
// validation, manifest JSON parsing, ABI compatibility gating, NRO0 + SHA-256
// verification, and atomic SD-card file swap.
#include "sm3dl_switch_updater.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace Sm3dlNativeGame;

int gChecks = 0;

void Require(bool cond, const std::string& msg) {
    ++gChecks;
    if (!cond) {
        throw std::runtime_error(msg);
    }
}

std::vector<uint8_t> BuildFakeNro(size_t size, uint8_t fill) {
    std::vector<uint8_t> buf(size, fill);
    buf[0x10] = 'N';
    buf[0x11] = 'R';
    buf[0x12] = 'O';
    buf[0x13] = '0';
    const uint32_t sz = static_cast<uint32_t>(size);
    std::memcpy(buf.data() + 0x18, &sz, sizeof(sz));
    return buf;
}

} // namespace

int main() {
    try {
        // 1. Semver parsing & ordering.
        SwitchSemver v1{}, v2{}, vPre{};
        Require(ParseSwitchSemver("v0.2.0", v1), "parse v0.2.0");
        Require(ParseSwitchSemver("0.2.1", v2), "parse 0.2.1");
        Require(ParseSwitchSemver("0.2.0-beta.1", vPre), "parse prerelease");
        Require(CompareSwitchSemver(vPre, v1) < 0, "prerelease < stable");
        Require(CompareSwitchSemver(v1, v2) < 0, "0.2.0 < 0.2.1");
        Require(CompareSwitchSemver(v2, v2) == 0, "equal semver");
        SwitchSemver bad{};
        Require(!ParseSwitchSemver("0.2", bad), "reject 2-part version");
        Require(!ParseSwitchSemver("0.2.0-", bad), "reject empty prerelease");
        Require(!ParseSwitchSemver("abc", bad), "reject non-numeric semver");

        // 2. Release URL allowlist.
        Require(ValidateSwitchReleaseUrl("https://github.com/starboard-nx/sm3dl-switch/releases/download/v0.2.0/sm3dl.nro"),
                "allow github.com release asset URL");
        Require(ValidateSwitchReleaseUrl("https://objects.githubusercontent.com/github-production-release-asset/123/sm3dl.nro"),
                "allow objects.githubusercontent.com URL");
        Require(!ValidateSwitchReleaseUrl("http://github.com/starboard-nx/sm3dl-switch/sm3dl.nro"),
                "reject plain HTTP URL");
        Require(!ValidateSwitchReleaseUrl("https://evil.example.com/sm3dl.nro"),
                "reject non-GitHub host");
        Require(!ValidateSwitchReleaseUrl("https://github.com/starboard-nx/../sm3dl.nro"),
                "reject path traversal");
        Require(!ValidateSwitchReleaseUrl("https://github.com/starboard-nx/sm3dl.nro\n"),
                "reject control characters");
        Require(!ValidateSwitchReleaseUrl("https://github.com/starboard-nx\\sm3dl.nro"),
                "reject backslashes in release URL");

        // 3. NIST SHA-256 test vector ("abc").
        const uint8_t abc[] = {'a', 'b', 'c'};
        Require(ComputeSha256Hex(abc) ==
                    "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                "NIST SHA-256('abc') mismatch");

        // 4. Manifest parsing, ABI gating, and NRO verification.
        const auto fakeNro = BuildFakeNro(512U, 0x5AU);
        const std::string nroSha = ComputeSha256Hex(fakeNro);
        const std::string manifestJson =
            std::string("{\"schema_version\":1,\"version\":\"0.3.0\",\"tag\":\"v0.3.0\",") +
            "\"commit\":\"1234abcd\",\"published_at\":\"2026-12-15T00:00:00Z\"," +
            "\"title_plugin_abi\":2,\"memory_write_obs_abi\":3," +
            "\"nro_url\":\"https://github.com/starboard-nx/sm3dl-switch/releases/download/v0.3.0/sm3dl.nro\"," +
            "\"nro_sha256\":\"" + nroSha + "\",\"nro_size\":512,\"notes\":\"Performance update\"}";

        SwitchReleaseManifest manifest{};
        std::string err;
        Require(ParseSwitchReleaseManifestJson(manifestJson, manifest, &err),
                "parse valid manifest: " + err);
        Require(manifest.Version == "0.3.0" && manifest.TitlePluginAbi == 2U &&
                    manifest.MemoryWriteObsAbi == 3U && manifest.NroSize == 512U,
                "manifest fields mismatch");

        // Compatible newer version -> Available.
        const auto evalAvail = EvaluateSwitchUpdate({"0.2.0", 2U, 3U}, manifest);
        Require(evalAvail.Status == SwitchUpdateStatus::Available, "expected Available");

        // Same or newer installed -> UpToDate.
        const auto evalSame = EvaluateSwitchUpdate({"0.3.0", 2U, 3U}, manifest);
        Require(evalSame.Status == SwitchUpdateStatus::UpToDate, "expected UpToDate for same");
        const auto evalNewer = EvaluateSwitchUpdate({"0.4.0", 2U, 3U}, manifest);
        Require(evalNewer.Status == SwitchUpdateStatus::UpToDate, "expected UpToDate for newer");

        // ABI mismatch -> RequiresPcRebuild (never bricks user's working install!).
        const auto evalAbi = EvaluateSwitchUpdate({"0.2.0", 2U, 2U}, manifest);
        Require(evalAbi.Status == SwitchUpdateStatus::RequiresPcRebuild, "expected RequiresPcRebuild");

        // NRO0 + SHA-256 verification.
        Require(VerifyNroImageBytes(fakeNro, manifest, &err), "verify valid NRO: " + err);
        auto asetNro = fakeNro;
        asetNro.insert(asetNro.end(), {'A', 'S', 'E', 'T', 0, 0, 0, 0});
        SwitchReleaseManifest asetManifest = manifest;
        asetManifest.NroSize = asetNro.size();
        asetManifest.NroSha256 = ComputeSha256Hex(asetNro);
        Require(VerifyNroImageBytes(asetNro, asetManifest, &err), "verify NRO with ASET section: " + err);
        auto badAsetNro = asetNro;
        badAsetNro[512] = 'Z';
        asetManifest.NroSha256 = ComputeSha256Hex(badAsetNro);
        Require(!VerifyNroImageBytes(badAsetNro, asetManifest, &err), "reject NRO with bad trailing asset magic");
        auto corruptNro = fakeNro;
        corruptNro[0x80] ^= 0xFFU;
        Require(!VerifyNroImageBytes(corruptNro, manifest, &err), "reject SHA mismatch");
        auto badMagic = fakeNro;
        badMagic[0x10] = 'X';
        SwitchReleaseManifest badMagicManifest = manifest;
        badMagicManifest.NroSha256 = ComputeSha256Hex(badMagic);
        Require(!VerifyNroImageBytes(badMagic, badMagicManifest, &err), "reject non-NRO0 magic");

        // 5. Atomic stage + disk re-verify + swap.
        const auto tmpDir = std::filesystem::temp_directory_path() / "sm3dl_updater_test_dir";
        std::filesystem::remove_all(tmpDir);
        const auto targetPath = tmpDir / "sm3dl.nro";
        const auto oldNro = BuildFakeNro(512U, 0x11U);
        std::filesystem::create_directories(tmpDir);
        {
            std::ofstream f(targetPath, std::ios::binary);
            f.write(reinterpret_cast<const char*>(oldNro.data()), static_cast<std::streamsize>(oldNro.size()));
        }
        Require(StageAndSwapNroFile(targetPath, fakeNro, manifest, &err), "StageAndSwapNroFile: " + err);
        Require(!std::filesystem::exists(targetPath.string() + ".part"), ".part cleaned up");
        Require(!std::filesystem::exists(targetPath.string() + ".bak"), ".bak cleaned up");
        std::vector<uint8_t> swapped(512U, 0U);
        {
            std::ifstream f(targetPath, std::ios::binary);
            f.read(reinterpret_cast<char*>(swapped.data()), static_cast<std::streamsize>(swapped.size()));
        }
        Require(swapped == fakeNro, "swapped file bytes match new NRO");

        // Bad bytes must NOT touch existing installed NRO.
        Require(!StageAndSwapNroFile(targetPath, corruptNro, manifest, &err),
                "corrupt bytes rejected before swap");
        std::vector<uint8_t> stillGood(512U, 0U);
        {
            std::ifstream f(targetPath, std::ios::binary);
            f.read(reinterpret_cast<char*>(stillGood.data()), static_cast<std::streamsize>(stillGood.size()));
        }
        Require(stillGood == fakeNro, "existing NRO intact after rejected update");
        std::filesystem::remove_all(tmpDir);
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "sm3dl_switch_updater_tests: " << gChecks << " checks ok\n";
    return 0;
}
