// Dump-free Switch harness for dynamically loading an AArch64 title AOT plugin
// (test_title_aot.so) via Horizon OS code memory and executing real whole-AOT
// generated ARM32 code, VFP, NativeA32Memory writes, isolated plugin TLS, and
// C++ exception unwinding (ObservableExit) across the dynamic boundary.
//
// Report: sdmc:/switch/sm3dl/logs/jitmod.txt.
#include "sm3dl_native_a32_memory.h"
#include "sm3dl_switch_elf_loader.h"
#include "sm3dl_title_whole_aot_abi.h"

#include <switch.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

using namespace Sm3dlNativeGame;
namespace a32 = sm3dl::recomp::a32;

constexpr uint32_t kMainFnPc = 0x00100000U;
constexpr uint32_t kHelperFnPc = 0x00100030U;
constexpr uint32_t kSvcFnPc = 0x00100040U;
constexpr uint32_t kRamBase = 0x08000000U;
constexpr uint32_t kStoreAddr = 0x08000100U;
constexpr uint32_t kStackTop = 0x08001000U;
constexpr uint32_t kReturnSentinel = 0xDEAD0000U;
constexpr uint64_t kHostCanaryValue = 0xCAFEBABE12345678ULL;

thread_local uint64_t gHostTlsCanary = kHostCanaryValue;

void LogLine(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::fprintf(stderr, "jitmod: %s\n", line);
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/logs/jitmod.txt", "a")) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

struct ObservableExitProbe {
    const Sm3dlWholeAotProgramV2* Program = nullptr;
    bool SawHelperEntry = false;
    bool ExecutionWasActive = false;
};

void OnBlockEntry(uint32_t pc, a32::GuestState& state, a32::MemoryBus&, void* user) {
    auto* probe = static_cast<ObservableExitProbe*>(user);
    if (probe == nullptr || pc != kHelperFnPc) {
        return;
    }
    probe->SawHelperEntry = true;
    probe->ExecutionWasActive = probe->Program->ExecutionActive();
    state.r[0] = 0x4242U;
    // Throws Sm3dlWholeAotObservableExit inside test_title_aot.so and unwinds
    // via the dynamically registered .eh_frame back to Execute().
    probe->Program->ObservableExit(pc, &state);
}

bool RunMainAndVerify(const Sm3dlWholeAotProgramV2* program, const char* tag) {
    NativeA32Memory memory;
    std::string err;
    if (!memory.MapRegion({"ram", kRamBase, 0x4000U, true, false, {}}, &err)) {
        LogLine("FAIL (%s): MapRegion failed: %s", tag, err.c_str());
        return false;
    }
    const uint64_t genBefore = memory.WriteGeneration();

    a32::GuestState state{};
    state.r[0] = 10U;
    state.r[1] = kStoreAddr;
    state.r[3] = 0U; // skip svc_fn branch
    state.r[13] = kStackTop;
    state.r[14] = kReturnSentinel;
    state.r[15] = kMainFnPc;

    a32::ExecutionResult result{};
    Sm3dlWholeAotStats stats{};
    uint32_t consumed = 0U;
    const bool ok = program->Execute(
        kMainFnPc, state, memory, &result, &stats, nullptr,
        64U, &consumed, nullptr, nullptr, nullptr, 0U, nullptr, false, kReturnSentinel);
    if (!ok) {
        LogLine("FAIL (%s): Execute returned false", tag);
        return false;
    }
    // Expected: helper_fn(10) = 10*3 + 7 = 37; + 0x100 = 293 (0x125); VFP r2 = 293 + 293 = 586.
    uint32_t stored = 0U;
    std::array<uint8_t, 4> bytes{};
    if (!memory.ReadBytes(kStoreAddr, bytes)) {
        LogLine("FAIL (%s): ReadBytes at 0x%08x failed", tag, kStoreAddr);
        return false;
    }
    std::memcpy(&stored, bytes.data(), sizeof(stored));
    const uint64_t genAfter = memory.WriteGeneration();
    LogLine("%s: kind=%d pc=0x%08x r0=%u r2=%u stored=%u gen=%llu->%llu consumed=%u",
            tag, static_cast<int>(result.kind), result.pc, state.r[0], state.r[2], stored,
            static_cast<unsigned long long>(genBefore), static_cast<unsigned long long>(genAfter),
            consumed);
    if (result.kind != a32::ExitKind::Branch || result.pc != kReturnSentinel) {
        LogLine("FAIL (%s): unexpected exit kind/pc", tag);
        return false;
    }
    if (state.r[0] != 293U || stored != 293U || state.r[2] != 586U) {
        LogLine("FAIL (%s): expected r0=293 stored=293 r2=586", tag);
        return false;
    }
    if (genAfter <= genBefore) {
        LogLine("FAIL (%s): NativeA32Memory write generation did not advance", tag);
        return false;
    }
    return true;
}

} // namespace

int main() {
    std::remove("sdmc:/switch/sm3dl/logs/jitmod.txt");
    gHostTlsCanary = kHostCanaryValue;
    LogLine("start own_proc=%d svc73=%d svc4B=%d",
            envGetOwnProcessHandle() != INVALID_HANDLE ? 1 : 0,
            envIsSyscallHinted(0x73) ? 1 : 0,
            envIsSyscallHinted(0x4B) ? 1 : 0);

    const char* kPluginPath = "sdmc:/switch/sm3dl/test_title_aot.so";
    SwitchElfModule module;
    std::string error;
    if (!module.LoadFromFile(kPluginPath, DefaultSwitchElfHostImports(), &error)) {
        LogLine("FAIL: LoadFromFile(%s): %s", kPluginPath, error.c_str());
        return 1;
    }
    LogLine("loaded mode=%s base=0x%llx eh_frame=%d isolated_tls=%d",
            module.MappingMode(),
            static_cast<unsigned long long>(module.BaseAddress()),
            module.EhFrameRegistered() ? 1 : 0,
            module.HasIsolatedTls() ? 1 : 0);

    using QueryFn = const Sm3dlWholeAotProgramV2* (*)(uint32_t) noexcept;
    auto* query = reinterpret_cast<QueryFn>(module.FindSymbol("sm3dl_title_whole_aot_query"));
    if (query == nullptr) {
        LogLine("FAIL: sm3dl_title_whole_aot_query symbol not found");
        return 1;
    }
    const Sm3dlWholeAotProgramV2* program = query(kSm3dlWholeAotPluginAbiV2);
    if (program == nullptr) {
        LogLine("FAIL: sm3dl_title_whole_aot_query(v2) returned nullptr");
        return 1;
    }
    LogLine("abi=%u size=%u entries=%zu write_obs_abi=%u",
            program->AbiVersion, program->StructSize, program->EntryPointCount,
            program->MemoryWriteObservationVersion);
    if (program->AbiVersion != kSm3dlWholeAotPluginAbiV2 ||
        program->StructSize < sizeof(Sm3dlWholeAotProgramV2) ||
        program->MemoryWriteObservationVersion != NativeA32Memory::WriteObservationAbiVersion() ||
        program->EntryPointCount < 3U) {
        LogLine("FAIL: ABI metadata validation failed");
        return 1;
    }

    // Case 1: arithmetic + direct BL + NativeA32Memory store + native AArch64 VFP.
    if (!RunMainAndVerify(program, "case1_exec")) {
        return 1;
    }

    // Case 2: SVC exit.
    {
        NativeA32Memory memory;
        std::string err;
        if (!memory.MapRegion({"ram", kRamBase, 0x4000U, true, false, {}}, &err)) {
            LogLine("FAIL (case2_svc): MapRegion failed: %s", err.c_str());
            return 1;
        }
        a32::GuestState state{};
        state.r[13] = kStackTop;
        state.r[14] = kReturnSentinel;
        state.r[15] = kSvcFnPc;
        a32::ExecutionResult result{};
        Sm3dlWholeAotStats stats{};
        uint32_t consumed = 0U;
        const bool ok = program->Execute(
            kSvcFnPc, state, memory, &result, &stats, nullptr,
            64U, &consumed, nullptr, nullptr, nullptr, 0U, nullptr, false, kReturnSentinel);
        LogLine("case2_svc: ok=%d kind=%d detail=0x%x pc=0x%08x",
                ok ? 1 : 0, static_cast<int>(result.kind), result.detail, result.pc);
        if (!ok || result.kind != a32::ExitKind::Svc || result.detail != 0x21U) {
            LogLine("FAIL (case2_svc): expected SVC #0x21");
            return 1;
        }
    }

    // Case 3: ObservableExit (C++ exception unwind + isolated plugin TLS snapshot).
    {
        if (program->ExecutionActive()) {
            LogLine("FAIL (case3_unwind): ExecutionActive unexpectedly true before Execute");
            return 1;
        }
        NativeA32Memory memory;
        std::string err;
        if (!memory.MapRegion({"ram", kRamBase, 0x4000U, true, false, {}}, &err)) {
            LogLine("FAIL (case3_unwind): MapRegion failed: %s", err.c_str());
            return 1;
        }
        a32::GuestState state{};
        state.r[0] = 10U;
        state.r[1] = kStoreAddr;
        state.r[3] = 0U;
        state.r[13] = kStackTop;
        state.r[14] = kReturnSentinel;
        state.r[15] = kMainFnPc;

        ObservableExitProbe probe{program, false, false};
        const uint32_t hookPcs[] = {kHelperFnPc};
        Sm3dlAotBlockEntryFilter filter{};
        filter.Insert(kHelperFnPc);

        a32::ExecutionResult result{};
        Sm3dlWholeAotStats stats{};
        uint32_t consumed = 0U;
        const bool ok = program->Execute(
            kMainFnPc, state, memory, &result, &stats, nullptr,
            64U, &consumed, OnBlockEntry, &probe, hookPcs, 1U, &filter, false, kReturnSentinel);
        const bool activeAfter = program->ExecutionActive();
        LogLine("case3_unwind: ok=%d saw=%d active_in=%d active_after=%d kind=%d pc=0x%08x r0=0x%x",
                ok ? 1 : 0, probe.SawHelperEntry ? 1 : 0, probe.ExecutionWasActive ? 1 : 0,
                activeAfter ? 1 : 0, static_cast<int>(result.kind), result.pc, state.r[0]);
        if (!ok || !probe.SawHelperEntry || !probe.ExecutionWasActive || activeAfter ||
            result.kind != a32::ExitKind::Branch || result.pc != kHelperFnPc ||
            state.r[0] != 0x4242U) {
            LogLine("FAIL (case3_unwind): ObservableExit unwind or TLS snapshot mismatch");
            return 1;
        }
    }

    // Case 4: Host TLS canary untouched across all plugin TLS writes.
    if (gHostTlsCanary != kHostCanaryValue) {
        LogLine("FAIL (case4_tls_canary): host TLS corrupted (0x%llx != 0x%llx)",
                static_cast<unsigned long long>(gHostTlsCanary),
                static_cast<unsigned long long>(kHostCanaryValue));
        return 1;
    }
    LogLine("case4_tls_canary: ok (0x%llx intact)", static_cast<unsigned long long>(gHostTlsCanary));

    // Case 5: Clean unload + reload round-trip.
    module.Unload();
    if (module.Loaded()) {
        LogLine("FAIL (case5_reload): module still reported Loaded after Unload");
        return 1;
    }
    if (!module.LoadFromFile(kPluginPath, DefaultSwitchElfHostImports(), &error)) {
        LogLine("FAIL (case5_reload): second LoadFromFile failed: %s", error.c_str());
        return 1;
    }
    auto* query2 = reinterpret_cast<QueryFn>(module.FindSymbol("sm3dl_title_whole_aot_query"));
    const Sm3dlWholeAotProgramV2* program2 = query2 ? query2(kSm3dlWholeAotPluginAbiV2) : nullptr;
    if (program2 == nullptr || !RunMainAndVerify(program2, "case5_reload")) {
        LogLine("FAIL (case5_reload): execution after reload failed");
        return 1;
    }
    module.Unload();

    if (gHostTlsCanary != kHostCanaryValue) {
        LogLine("FAIL: host TLS corrupted after reload");
        return 1;
    }
    LogLine("OK: switch elf title plugin passed (mode=%s)", "verified");
    return 0;
}
