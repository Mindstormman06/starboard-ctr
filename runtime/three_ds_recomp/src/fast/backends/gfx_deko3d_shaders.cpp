// deko3d shaders (Switch). See gfx_deko3d_shaders.h.
#if defined(__SWITCH__)
#include "gfx_deko3d_shaders.h"
#include "fast/backends/pica_ab_cycle.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace Fast::Deko3d {
namespace {
constexpr const char* kExactPackPath = "sdmc:/switch/sm3dl/shadercache/deko3d.pack";
// The pack of the fast fragment arithmetic (config/shader_fast, read the same
// way by the fragment emitter: TevExpressions::FragmentFastMath). Its keys
// are those of the fast texts, so the two packs are not interchangeable.
constexpr const char* kFastPackPath = "sdmc:/switch/sm3dl/shadercache/deko3d-fast.pack";
constexpr const char* kFastSwitchPath = "sdmc:/switch/sm3dl/config/shader_fast";
constexpr const char* kMissingDirectory = "sdmc:/switch/sm3dl/logs/deko3d_shaders";

void LoadPack(const char* path, ShaderPackIndex& pack) {
    const auto started = std::chrono::steady_clock::now();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        Log("shaders: %s not found (every program of it will be missing)", path);
        return;
    }
    // One read: the pack predicted from the CMB materials is several MiB, and a
    // per-byte istreambuf_iterator copy over the SD card delays the boot.
    std::vector<uint8_t> bytes(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        Log("shaders: %s could not be read", path);
        return;
    }
    // The card's read speed (MiB/s) also tells how long the homebrew loader
    // took to read the program file before the program started.
    const double readMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    const double mib = static_cast<double>(bytes.size()) / (1024.0 * 1024.0);
    Log("shaders: read %.1f MiB in %.0f ms (%.1f MiB/s)", mib, readMs, readMs > 0.0 ? mib * 1000.0 / readMs : 0.0);
    std::string error;
    if (!pack.Parse(std::move(bytes), &error)) {
        Log("shaders: %s rejected: %s", path, error.c_str());
    }
}

} // namespace

bool ShaderStore::Init(Device& device) {
    mCode = device.MakeBlock(kCodeBytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                             DkMemBlockFlags_Code,
                             "shader code");
    if (mCode == nullptr) {
        return false;
    }
    bool fast = false;
    if (std::ifstream flag(kFastSwitchPath); flag) {
        char first = '1';
        flag.get(first);
        fast = first != '0';
    }
    mFastConfigured = fast;
    const char* const kPackPath = fast ? kFastPackPath : kExactPackPath;
    Log("shaders: fragment arithmetic %s, pack %s", fast ? "fast" : "exact", kPackPath);
    LoadPack(kPackPath, mPack);
    // The comparison cycle (pica_ab_cycle.h) generates texts of the other
    // arithmetic mode while its "shader" variant is active: their stages
    // come from the other pack (the keys of the two packs do not overlap,
    // a key is the hash of the text).
    if (PicaAbCycle::GetConfig().Enabled && PicaAbCycle::GetConfig().UsesShader) {
        const char* const kOtherPath = fast ? kExactPackPath : kFastPackPath;
        LoadPack(kOtherPath, mPackOther);
        Log("shaders: comparison cycle, second pack %s with %zu stages", kOtherPath, mPackOther.Count());
        mPackOtherTried = true;
    }
    mStats.PackEntries = mPack.Count();
    Log("shaders: %zu precompiled stages in the pack", mPack.Count());
    return true;
}

void ShaderStore::Shutdown() noexcept {
    mLoaded.clear();
    if (mCode != nullptr) {
        dkMemBlockDestroy(mCode);
        mCode = nullptr;
    }
    mCodeUsed = 0;
}

const DkShader* ShaderStore::Find(ShaderStage stage, std::string_view text) {
    return FindKey(stage, ShaderTextKey(stage, text), text);
}

const DkShader* ShaderStore::FindKey(ShaderStage stage, uint64_t key, std::string_view textForRecord) {
    if (const auto found = mLoaded.find(key); found != mLoaded.end()) {
        return found->second.get();
    }
    ShaderStage packedStage = stage;
    auto dksh = mPack.Find(key, &packedStage);
    if (dksh.empty() && !mPackOtherTried &&
        (PicaAbCycle::gState.MenuTouched.load(std::memory_order_relaxed) & PicaAbCycle::kShader) != 0U) {
        // The settings menu turned the arithmetic mode: the texts of the
        // other mode come from the other pack, read once now (a pause of
        // about a second while the SD card is read).
        mPackOtherTried = true;
        const char* const otherPath = mFastConfigured ? kExactPackPath : kFastPackPath;
        LoadPack(otherPath, mPackOther);
        Log("shaders: settings menu, second pack %s with %zu stages", otherPath, mPackOther.Count());
    }
    if (dksh.empty() && mPackOther.Count() != 0U) {
        dksh = mPackOther.Find(key, &packedStage);
    }
    if (dksh.empty() || packedStage != stage) {
        RecordMissing(stage, key, textForRecord);
        return nullptr;
    }
    return Load(key, dksh);
}

const DkShader* ShaderStore::Embedded(uint64_t key, std::span<const uint8_t> dksh) {
    if (const auto found = mLoaded.find(key); found != mLoaded.end()) {
        return found->second.get();
    }
    return Load(key, dksh);
}

// The whole DKSH (control section first) goes to code memory and the maker
// gets no separate control pointer, as Aurora's renderer loads them.
const DkShader* ShaderStore::Load(uint64_t key, std::span<const uint8_t> dksh) {
    // A shader using more scratch than the queue has takes the GPU down.
    const auto scratch = DkshPerWarpScratchBytes(dksh);
    if (!scratch.has_value() || *scratch > kPerWarpScratchBytes) {
        if (mStats.LoadFailures++ < 10U) {
            Log("shaders: %016llx needs %d bytes of scratch per warp (queue has %u): refused",
                static_cast<unsigned long long>(key), scratch.has_value() ? static_cast<int>(*scratch) : -1,
                kPerWarpScratchBytes);
        }
        return nullptr;
    }
    const uint32_t at = AlignUp(mCodeUsed, DK_SHADER_CODE_ALIGNMENT);
    if (static_cast<uint64_t>(at) + dksh.size() > kCodeBytes - DK_SHADER_CODE_UNUSABLE_SIZE) {
        if (mStats.LoadFailures++ < 10U) {
            Log("shaders: code memory full (%u KiB used)", mCodeUsed >> 10);
        }
        return nullptr;
    }
    std::memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(mCode)) + at, dksh.data(), dksh.size());
    auto shader = std::make_unique<DkShader>();
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, mCode, at);
    dkShaderInitialize(shader.get(), &maker);
    if (!dkShaderIsValid(shader.get())) {
        if (mStats.LoadFailures++ < 10U) {
            Log("shaders: %016llx (%zu bytes) is not a valid shader", static_cast<unsigned long long>(key),
                dksh.size());
        }
        return nullptr;
    }
    mCodeUsed = at + static_cast<uint32_t>(dksh.size());
    mStats.CodeBytes = mCodeUsed;
    ++mStats.Loaded;
    mCodeWritten = true;
    return mLoaded.emplace(key, std::move(shader)).first->second.get();
}

void ShaderStore::RecordMissing(ShaderStage stage, uint64_t key, std::string_view text) {
    if (!mMissing.insert(key).second) {
        return;
    }
    ++mStats.Missing;
    if (text.empty()) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(kMissingDirectory, error);
    char name[64];
    std::snprintf(name, sizeof(name), "/%s_%016llx.glsl", stage == ShaderStage::Vertex ? "vert" : "frag",
                  static_cast<unsigned long long>(key));
    const std::string path = std::string(kMissingDirectory) + name;
    if (std::filesystem::exists(path, error)) {
        return;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (mStats.Missing <= 20U) {
        Log("shaders: %s %016llx not in the pack (saved for offline compilation)",
            stage == ShaderStage::Vertex ? "vertex" : "fragment", static_cast<unsigned long long>(key));
    }
}

} // namespace Fast::Deko3d
#endif
