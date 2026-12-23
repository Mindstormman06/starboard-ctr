// Boot probe for a CTR process: assembles code.bin/ExHeader/RomFS from the process
// manifest (build_process_manifest.py), runs until the first wait and
// delivers VBlanks, and writes the JSON report (SVCs, threads, PICA).
//
// Two builds:
//  - sm3dl_native_a32_boot_probe: translated A32 blocks of SM3DL
//    (sm3dl_a32_generated, generate_aot.py);
//  - ctr_title_boot_probe (SM3DL_BOOT_PROBE_WHOLE_AOT): only the whole-AOT
//    (shards sm3dl_whole_aot_shard_*.cpp of any title), without a block
//    registry. A PC outside the translated functions becomes a "MissingBlock" failure with the PC.
// The title profile (ctr_title_profile.h) comes from the ExHeader program id.
// The frame boundary statistics (ctr_frame_boundary.h) are written to report.json
// ("frame_boundary") and to the stderr summary.
#include "ctr_frame_boundary.h"
#include "ctr_title_profile.h"
#include "ctr_library_natives.h"
#include "sm3dl_native_a32_ctr_host.h"
#include "sm3dl_native_a32_dsp_hle.h"
#include "sm3dl_native_a32_dsp_memory_adapter.h"
#include "sm3dl_native_a32_process_image.h"
#include "sm3dl_native_pica_fragment_shader_gen.h"
#include "sm3dl_native_pica_frontend.h"
#include "sm3dl_native_pica_shader_gen.h"
#include "sm3dl_native_pica_submission.h"
#include "sm3dl_native_pica_vulkan_plan.h"

#if defined(SM3DL_BOOT_PROBE_WHOLE_AOT)
#include "sm3dl_native_a32_memory.h"
#include "sm3dl_native_compiled_functions.h"
#else
#include "sm3dl_a32_generated.h"
#endif

#include <map>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cstdio>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>
#ifdef SM3DL_NATIVE_HAS_SHADERC
#include <shaderc/shaderc.hpp>
#endif

namespace {

struct Arguments {
    std::filesystem::path Manifest;
    std::filesystem::path CodeBin;
    std::filesystem::path Output;
    std::filesystem::path SaveDataDirectory;
    uint32_t VblankCount = 2;
    // auto (program id from the manifest), sm3dl or generic.
    std::string TitleProfile = "auto";
    // --complete-gpu-work: the probe has no GPU; without this, DisplayTransfer,
    // MemoryFill and P3D deferred to the GPU never complete and the game stops at the
    // first frame waiting for the interrupt (PPF/PSC/P3D). When on, before
    // each VBlank the probe completes the pending work (no pixels: only the
    // interrupts, in the order PSC, P3D, PPF) and lets the game continue, to
    // measure the frame boundary. The first 512 draws are kept in the report.
    bool CompleteGpuWork = false;
    // --mash N: taps A every N VBlanks (Start on every eighth tap) and runs the DSP
    // frames, to get past screens that wait for the player. 0 = no input.
    uint32_t MashVblanks = 0;
};

void PrintUsage() {
    std::cerr << "usage: sm3dl_native_a32_boot_probe --manifest <process.json> "
                 "[--code-bin <code.bin>] [--output <report.json>] "
                 "[--save-data <directory>] [--vblanks <count>] "
                 "[--title-profile auto|sm3dl|generic] "
                 "[--complete-gpu-work] [--mash <vblanks>]\n";
}

std::optional<Arguments> ParseArguments(int argc, char** argv) {
    Arguments result;
    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        if (option == "--complete-gpu-work") {
            result.CompleteGpuWork = true;
            continue;
        }
        if (index + 1 >= argc) {
            return std::nullopt;
        }
        const std::filesystem::path value = argv[++index];
        if (option == "--manifest") {
            result.Manifest = value;
        } else if (option == "--code-bin") {
            result.CodeBin = value;
        } else if (option == "--output") {
            result.Output = value;
        } else if (option == "--title-profile") {
            result.TitleProfile = value.string();
            if (result.TitleProfile != "auto" &&
                result.TitleProfile != "sm3dl" &&
                result.TitleProfile != "generic") {
                return std::nullopt;
            }
        } else if (option == "--save-data") {
            result.SaveDataDirectory = value;
        } else if (option == "--vblanks") {
            const auto count = std::stoul(value.string());
            if (count > 108000U) {
                return std::nullopt;
            }
            result.VblankCount = static_cast<uint32_t>(count);
        } else if (option == "--mash") {
            result.MashVblanks =
                static_cast<uint32_t>(std::stoul(value.string()));
        } else {
            return std::nullopt;
        }
    }
    return result.Manifest.empty() ? std::nullopt
                                   : std::optional<Arguments>(result);
}

const char* RunKindName(Sm3dlNativeGame::NativeA32ProcessRunKind kind) {
    switch (kind) {
    case Sm3dlNativeGame::NativeA32ProcessRunKind::Yielded:
        return "yielded";
    case Sm3dlNativeGame::NativeA32ProcessRunKind::Waiting:
        return "waiting";
    case Sm3dlNativeGame::NativeA32ProcessRunKind::Terminated:
        return "terminated";
    case Sm3dlNativeGame::NativeA32ProcessRunKind::Faulted:
        return "faulted";
    }
    return "unknown";
}

const char* ThreadStatusName(Sm3dlNativeGame::NativeA32ThreadStatus status) {
    switch (status) {
    case Sm3dlNativeGame::NativeA32ThreadStatus::Empty:
        return "empty";
    case Sm3dlNativeGame::NativeA32ThreadStatus::Ready:
        return "ready";
    case Sm3dlNativeGame::NativeA32ThreadStatus::Running:
        return "running";
    case Sm3dlNativeGame::NativeA32ThreadStatus::Waiting:
        return "waiting";
    case Sm3dlNativeGame::NativeA32ThreadStatus::Terminated:
        return "terminated";
    case Sm3dlNativeGame::NativeA32ThreadStatus::Faulted:
        return "faulted";
    }
    return "unknown";
}

Sm3dlNativeGame::NativeA32ProcessRunResult RunUntilGuestWait(
    Sm3dlNativeGame::NativeA32Process& process) {
    auto result = process.Run();
    while (result.Kind ==
           Sm3dlNativeGame::NativeA32ProcessRunKind::Yielded) {
        result = process.Run();
    }
    return result;
}

void AdvanceGuestClockTo(
    Sm3dlNativeGame::NativeA32Process& process,
    Sm3dlNativeGame::NativeA32CtrHostServices& hostServices,
    Sm3dlNativeGame::NativeA32ProcessRunResult& result,
    uint64_t deadline) {
    if (hostServices.SystemTicks() > deadline) {
        throw std::runtime_error(
            "native CTR clock advanced beyond the probe deadline");
    }
    while (result.Kind !=
           Sm3dlNativeGame::NativeA32ProcessRunKind::Terminated) {
        const auto wakeTick = hostServices.NextSleepWakeTick();
        if (!wakeTick.has_value() || *wakeTick > deadline) {
            break;
        }
        hostServices.AdvanceSystemTicks(*wakeTick - hostServices.SystemTicks());
        result = RunUntilGuestWait(process);
        if (result.Kind ==
            Sm3dlNativeGame::NativeA32ProcessRunKind::Faulted) {
            return;
        }
    }
    if (hostServices.SystemTicks() < deadline) {
        hostServices.AdvanceSystemTicks(deadline - hostServices.SystemTicks());
    }
}

struct GpuWorkCompletionStats {
    uint64_t Rounds = 0;
    uint64_t Draws = 0;
    uint64_t MemoryFills = 0;
    uint64_t Completions = 0;
    uint64_t DisplayTransfers = 0;
    uint64_t InterruptsSignaled = 0;
};

// SM3DL_PROBE_DRAW_LOG=<folder>: one line per fill, draw, copy and transfer of
// the last rounds, in submission order, and the fragment shader of every state.
class DrawLog {
public:
    DrawLog() {
        if (const char* folder = std::getenv("SM3DL_PROBE_DRAW_LOG"); folder != nullptr && *folder != '\0') {
            mFolder = folder;
            std::filesystem::create_directories(mFolder);
            mStream.open(mFolder / "draws.txt");
        }
        if (const char* first = std::getenv("SM3DL_PROBE_DRAW_LOG_FROM"); first != nullptr) {
            mFirstRound = std::strtoull(first, nullptr, 10);
        }
        if (const char* every = std::getenv("SM3DL_PROBE_DRAW_LOG_EVERY"); every != nullptr) {
            mEvery = std::max<uint64_t>(1U, std::strtoull(every, nullptr, 10));
        }
    }

    void Record(uint64_t round, const Sm3dlNativeGame::Sm3dlPicaSubmissionBatch& batch) {
        if (!mStream || !mStream.is_open() || round < mFirstRound || round % mEvery != 0U) {
            return;
        }
        std::vector<std::pair<uint64_t, std::string>> lines;
        char text[1024];
        for (const auto& fill : batch.MemoryFills) {
            std::snprintf(text, sizeof(text), "FILL %08x-%08x value=%08x control=%04x", fill.StartPhysicalAddress,
                          fill.EndPhysicalAddress, fill.Value, fill.Control);
            lines.emplace_back(fill.BeforeDrawSubmissionId * 4U, text);
        }
        for (const auto& draw : batch.Draws) {
            const auto& state = draw.State;
            const auto& om = state.OutputMerger;
            Sm3dlNativeGame::Sm3dlPicaGeneratedFragmentShader shader;
            std::string error;
            const bool generated =
                Sm3dlNativeGame::GenerateSm3dlPicaFragmentShader(draw.Packet, draw.State, shader, &error);
            int used = std::snprintf(
                text, sizeof(text),
                "DRAW n=%u fb=%08x/%08x %ux%u cf=%u df=%u cw=%d dw=%d mask=%x mode=%u cull=%u topo=%u "
                "depth=%d/%d/%u sten=%d cmp=%u ref=%02x rm=%02x wm=%02x ops=%u%u%u "
                "blend=%d eq=%u/%u %u,%u,%u,%u k=%.2f,%.2f,%.2f,%.2f logic=%u vp=%.0fx%.0f+%d+%d vs=%04x geo=%d fs=%s",
                state.VertexInput.VertexCount, state.Framebuffer.ColorPhysicalAddress,
                state.Framebuffer.DepthPhysicalAddress, state.Framebuffer.Width, state.Framebuffer.Height,
                state.Framebuffer.ColorFormat, state.Framebuffer.DepthFormat, state.Framebuffer.ColorWriteEnabled,
                state.Framebuffer.DepthStencilWriteEnabled, om.ColorWriteMask, om.FragmentOperationMode,
                static_cast<unsigned>(state.CullMode), static_cast<unsigned>(state.Topology), om.Depth.TestEnabled,
                om.Depth.WriteEnabled, static_cast<unsigned>(om.Depth.Compare), om.Stencil.Enabled,
                static_cast<unsigned>(om.Stencil.Compare), om.Stencil.Reference, om.Stencil.CompareMask,
                om.Stencil.WriteMask, static_cast<unsigned>(om.Stencil.Fail),
                static_cast<unsigned>(om.Stencil.DepthFail), static_cast<unsigned>(om.Stencil.Pass), om.Blend.Enabled,
                static_cast<unsigned>(om.Blend.ColorEquation), static_cast<unsigned>(om.Blend.AlphaEquation),
                static_cast<unsigned>(om.Blend.SourceColor), static_cast<unsigned>(om.Blend.DestinationColor),
                static_cast<unsigned>(om.Blend.SourceAlpha), static_cast<unsigned>(om.Blend.DestinationAlpha),
                om.Blend.ConstantColor[0], om.Blend.ConstantColor[1], om.Blend.ConstantColor[2],
                om.Blend.ConstantColor[3], static_cast<unsigned>(om.LogicOperation), state.Viewport.HalfWidth * 2.0F,
                state.Viewport.HalfHeight * 2.0F, state.Viewport.CornerX, state.Viewport.CornerY,
                state.ShaderInterface.VertexMainOffset, state.ShaderInterface.GeometryShaderEnabled,
                generated ? std::to_string(shader.StateKey).c_str() : error.c_str());
            for (size_t unit = 0; unit < state.Textures.size() && used > 0 && used < 960; ++unit) {
                const auto& texture = state.Textures[unit];
                if (texture.Enabled) {
                    used += std::snprintf(text + used, sizeof(text) - static_cast<size_t>(used),
                                          " t%zu=%08x:%ux%u/f%u/y%u", unit, texture.PhysicalAddress, texture.Width,
                                          texture.Height, texture.Format, texture.Type);
                }
            }
            std::string line = text;
            if (generated) {
                line += " tev";
                for (const auto& constant : shader.Uniforms.TevConstants) {
                    std::snprintf(text, sizeof(text), " %.3f,%.3f,%.3f,%.3f", constant[0], constant[1], constant[2],
                                  constant[3]);
                    line += text;
                }
            }
            for (const auto& resource : draw.Resources) {
                if (resource.PhysicalAddress < 0x18000000U || resource.PhysicalAddress >= 0x18600000U) {
                    continue;
                }
                const auto& bytes = resource.SharedBytes != nullptr ? *resource.SharedBytes : resource.Bytes;
                std::map<uint32_t, size_t> words;
                for (size_t at = 0; at + 4U <= bytes.size(); at += 4U) {
                    uint32_t word = 0;
                    std::memcpy(&word, bytes.data() + at, sizeof(word));
                    if (words.size() < 64U || words.contains(word)) {
                        ++words[word];
                    }
                }
                std::snprintf(text, sizeof(text), " mem%u@%08x size=%zu refs=%zu words=%zu", resource.Slot,
                              resource.PhysicalAddress, bytes.size(), resource.CopyReferences.size(), words.size());
                line += text;
                for (auto it = words.begin(); it != words.end() && std::distance(words.begin(), it) < 4; ++it) {
                    std::snprintf(text, sizeof(text), " %08x*%zu", it->first, it->second);
                    line += text;
                }
            }
            lines.emplace_back(draw.Id * 4U + 1U, line);
            if (generated && mShaders.insert(shader.StateKey).second) {
                std::ofstream(mFolder / (std::to_string(shader.StateKey) + ".frag"))
                    << "// " << shader.StateKey << '\n' << shader.Source;
            }
        }
        for (const auto& transfer : batch.DisplayTransfers) {
            std::snprintf(text, sizeof(text), "%s %08x -> %08x in=%08x out=%08x flags=%08x bytes=%u",
                          transfer.Transfer.TextureCopyBytes != 0U ? "COPY" : "XFER", transfer.InputPhysicalAddress,
                          transfer.OutputPhysicalAddress, transfer.Transfer.InputSize,
                          transfer.Transfer.OutputSize, transfer.Transfer.Flags,
                          transfer.Transfer.TextureCopyBytes);
            lines.emplace_back(transfer.AfterDrawSubmissionId * 4U + 2U, text);
        }
        std::stable_sort(lines.begin(), lines.end(),
                         [](const auto& left, const auto& right) { return left.first < right.first; });
        mStream << "ROUND " << round << '\n';
        for (const auto& line : lines) {
            mStream << line.first / 4U << ' ' << line.second << '\n';
        }
        mStream.flush();
    }

private:
    std::filesystem::path mFolder;
    std::ofstream mStream;
    uint64_t mFirstRound = 0;
    uint64_t mEvery = 1;
    std::set<uint64_t> mShaders;
};

// Completes the work that the frontend deferred to the GPU: only the interrupts that
// the game waits for (the image does not matter to the probe). true = signaled something.
bool CompleteDeferredGpuWork(
    Sm3dlNativeGame::Sm3dlNativePicaSubmissionQueue& queue,
    Sm3dlNativeGame::NativeA32CtrHostServices& hostServices,
    Sm3dlNativeGame::NativeA32Memory& memory,
    std::vector<Sm3dlNativeGame::Sm3dlPicaDrawSubmission>& retainedDraws,
    GpuWorkCompletionStats& stats) {
    constexpr size_t kRetainedDraws = 512U;
    auto batch = queue.TakePendingBatch();
    if (batch.Empty()) {
        return false;
    }
    ++stats.Rounds;
    stats.Draws += batch.Draws.size();
    static DrawLog drawLog;
    drawLog.Record(stats.Rounds, batch);
    for (auto& draw : batch.Draws) {
        if (retainedDraws.size() >= kRetainedDraws) {
            break;
        }
        retainedDraws.push_back(std::move(draw));
    }
    bool signaled = false;
    const auto signal = [&](Sm3dlNativeGame::Sm3dlPicaInterruptId interrupt) {
        if (!hostServices.SignalPicaInterrupt(memory, interrupt)) {
            throw std::runtime_error(
                "deferred GPU completion could not enter the GSP relay queue");
        }
        ++stats.InterruptsSignaled;
        signaled = true;
    };
    for (const auto& fill : batch.MemoryFills) {
        ++stats.MemoryFills;
        if (fill.Interrupt.has_value()) {
            signal(*fill.Interrupt);
        }
    }
    for (const auto& completion : batch.Completions) {
        ++stats.Completions;
        signal(completion.Interrupt);
    }
    for (const auto& transfer : batch.DisplayTransfers) {
        ++stats.DisplayTransfers;
        if (transfer.SignalInterrupt &&
            transfer.Transfer.TextureCopyBytes == 0U) {
            signal(Sm3dlNativeGame::Sm3dlPicaInterruptId::Ppf);
        }
    }
    return signaled;
}

void WriteReport(const nlohmann::json& report,
                 const std::filesystem::path& output) {
    if (!output.empty()) {
        if (!output.parent_path().empty()) {
            std::filesystem::create_directories(output.parent_path());
        }
        std::ofstream stream(output);
        if (!stream) {
            throw std::runtime_error("cannot open boot probe output");
        }
        stream << report.dump(2) << '\n';
    }
    std::cout << report.dump(2) << '\n';
}

bool CompileVertexShader(const std::string& source, std::string& error) {
#ifdef SM3DL_NATIVE_HAS_SHADERC
    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan,
                                 shaderc_env_version_vulkan_1_1);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);
    const auto result = compiler.CompileGlslToSpv(
        source, shaderc_vertex_shader, "sm3dl_native_pica.vert", options);
    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        error = result.GetErrorMessage();
        return false;
    }
    return true;
#else
    error = "shaderc is unavailable in this build";
    return false;
#endif
}

bool CompileFragmentShader(const std::string& source, std::string& error) {
#ifdef SM3DL_NATIVE_HAS_SHADERC
    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan,
                                 shaderc_env_version_vulkan_1_1);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);
    const auto result = compiler.CompileGlslToSpv(
        source, shaderc_fragment_shader, "sm3dl_native_pica.frag", options);
    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        error = result.GetErrorMessage();
        return false;
    }
    return true;
#else
    error = "shaderc is unavailable in this build";
    return false;
#endif
}

// Block entry hooks of the PC-based provider (A32 registry) and, in
// whole-AOT, the entries dispatched by the callback below.
void ObserveFrameBoundaryBlock(uint32_t pc, sm3dl::recomp::a32::GuestState&,
                               sm3dl::recomp::a32::MemoryBus&, void* user) {
    static_cast<Sm3dlNativeGame::FrameBoundaryProvider*>(user)
        ->ObserveGuestBlock(pc);
}

nlohmann::json DescribeFrameBoundary(
    const Sm3dlNativeGame::FrameBoundaryProvider& provider) {
    const auto& stats = provider.Stats();
    return {
        {"source", Sm3dlNativeGame::FrameBoundarySourceName(provider.Source())},
        {"boundaries", stats.Boundaries},
        {"vblanks", stats.VBlanks},
        {"boundaries_per_vblank", stats.BoundariesPerVBlank()},
        {"first_boundary_vblank", stats.FirstBoundaryVBlank},
        {"last_boundary_vblank", stats.LastBoundaryVBlank},
        {"minimum_interval_vblanks", stats.MinimumIntervalVBlanks},
        {"maximum_interval_vblanks", stats.MaximumIntervalVBlanks},
        {"interval_histogram_1_2_3_4_5plus", stats.IntervalHistogram},
        {"top_screen_commits", stats.ScreenCommits[0]},
        {"bottom_screen_commits", stats.ScreenCommits[1]},
        {"set_buffer_swap_commits", stats.SetBufferSwapCommits},
        {"shared_memory_commits", stats.SharedMemoryCommits},
    };
}

#if defined(SM3DL_BOOT_PROBE_WHOLE_AOT)
struct WholeAotDispatch {
    bool ManualCompiledFunctions = false;
    Sm3dlNativeGame::FrameBoundaryProvider* GuestPcFrameBoundary = nullptr;
    // RVCT library routines found by their bytes (generic title).
    std::vector<Sm3dlNativeGame::CtrLibraryNativeEntry> LibraryNatives;
};

// No block registry: every PC goes through here. Outside the translated
// functions it returns false and the process falls into MissingBlock (failure with the PC).
bool ExecuteTitleWholeAot(uint32_t pc, sm3dl::recomp::a32::GuestState& state,
                          sm3dl::recomp::a32::MemoryBus& memory,
                          sm3dl::recomp::a32::ExecutionResult* result,
                          uint32_t blockBudget, uint32_t* blocksConsumed,
                          void* user) {
    const auto* dispatch = static_cast<const WholeAotDispatch*>(user);
    if (dispatch != nullptr && dispatch->GuestPcFrameBoundary != nullptr) {
        dispatch->GuestPcFrameBoundary->ObserveGuestBlock(pc);
    }
    if (dispatch != nullptr) {
        if (const auto* library = Sm3dlNativeGame::FindCtrLibraryNative(
                dispatch->LibraryNatives, pc)) {
            const uint32_t next =
                Sm3dlNativeGame::ExecuteCtrLibraryNative(library->Kind, state);
            if (result != nullptr) {
                *result = {sm3dl::recomp::a32::ExitKind::Branch, next,
                           sm3dl::recomp::a32::FallbackReason::None, pc};
            }
            if (blocksConsumed != nullptr) {
                *blocksConsumed = 1U;
            }
            return true;
        }
    }
    auto& nativeMemory = static_cast<Sm3dlNativeGame::NativeA32Memory&>(memory);
    return Sm3dlNativeGame::ExecuteSm3dlCompiledFunction(
        pc, state, nativeMemory, result, blockBudget, blocksConsumed, nullptr,
        nullptr, nullptr, 0U, false,
        dispatch != nullptr && dispatch->ManualCompiledFunctions, true, 0U);
}
#endif

Sm3dlNativeGame::CtrTitleProfile SelectProfile(
    const Arguments&,
    const Sm3dlNativeGame::NativeA32ProcessImageManifest& manifest) {
    return Sm3dlNativeGame::SelectCtrTitleProfile(manifest.TitleId);
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto arguments = ParseArguments(argc, argv);
        if (!arguments.has_value()) {
            PrintUsage();
            return 64;
        }

        std::string error;
        const auto manifest =
            Sm3dlNativeGame::LoadNativeA32ProcessImageManifest(
                arguments->Manifest, &error);
        if (!manifest.has_value()) {
            throw std::runtime_error(error);
        }

        const auto profile = SelectProfile(*arguments, *manifest);
        std::fprintf(stderr,
                     "[boot-probe] process \"%s\" title_id=%016llx profile=%s"
                     " (stub services: %s, kernel timeouts: %s)\n",
                     manifest->ProcessName.c_str(),
                     static_cast<unsigned long long>(
                         manifest->TitleId.value_or(0U)),
                     std::string(profile.Name).c_str(),
                     profile.StubUnknownServices ? "yes" : "no",
                     profile.KernelWaitTimeouts ? "yes" : "no");

        Sm3dlNativeGame::Sm3dlNativePicaFrontend picaFrontend;
        Sm3dlNativeGame::NativeA32CtrHostConfig hostConfig;
        hostConfig.ResourceLimitValues = manifest->ResourceLimitValues;
        hostConfig.ResourceCurrentValues = manifest->ResourceCurrentValues;
        hostConfig.LinearHeapBaseAddress = manifest->LinearHeapBaseAddress;
        hostConfig.LinearHeapSize = manifest->LinearHeapSize;
        hostConfig.HeapBaseAddress = manifest->HeapBaseAddress;
        hostConfig.HeapSize = manifest->HeapSize;
        hostConfig.CroModules = manifest->CroModules;
        hostConfig.RomFsImagePath = manifest->RomFsImagePath;
        hostConfig.RomFsImageOffset = manifest->RomFsImageOffset;
        hostConfig.RomFsImageSize = manifest->RomFsImageSize;
        hostConfig.ExeFsDirectory = manifest->ExeFsDirectory;
        hostConfig.PicaFrontend = &picaFrontend;
        hostConfig.SaveDataDirectory =
            arguments->SaveDataDirectory.empty()
                ? arguments->Output.parent_path() /
                      (std::string(profile.Name) + "_native_savedata")
                : arguments->SaveDataDirectory;
        // The probe serializes every SVC boundary, unlike the product runtime
        // which only needs bounded diagnostic summaries.
        hostConfig.RetainFullSvcHistory = true;
        // Probe traces must not depend on the host clock: anchor the CTR
        // RTC at the title release date plus the virtual clock.
        hostConfig.FixedDateTimeMilliseconds = profile.ProbeDateTimeMilliseconds;
        hostConfig.StubUnknownServices = profile.StubUnknownServices;
        hostConfig.KernelWaitTimeouts = profile.KernelWaitTimeouts;
        auto frameBoundary = Sm3dlNativeGame::MakeFrameBoundaryProvider(profile);
        hostConfig.FrameBoundary = frameBoundary.get();
        Sm3dlNativeGame::NativeA32CtrHostServices hostServices(
            std::move(hostConfig));
#if defined(SM3DL_BOOT_PROBE_WHOLE_AOT)
        if (!Sm3dlNativeGame::Sm3dlWholeAotAvailable()) {
            throw std::runtime_error(
                "ctr_title_boot_probe was built without whole-AOT functions");
        }
        Sm3dlNativeGame::SetSm3dlGuestOverridesActive(profile.GuestOverrides);
        static const sm3dl::recomp::a32::Registry emptyRegistry{};
        WholeAotDispatch wholeAotDispatch{
            profile.ManualCompiledFunctions,
            frameBoundary->GuestHookPcs().empty() ? nullptr
                                                   : frameBoundary.get()};
        Sm3dlNativeGame::NativeA32Process process(emptyRegistry, hostServices);
        {
            std::ifstream codeBin(arguments->CodeBin.empty()
                                      ? manifest->CodeBinPath
                                      : arguments->CodeBin,
                                  std::ios::binary);
            for (const auto& segment : manifest->Segments) {
                if (!segment.Executable || segment.FileSize == 0U || !codeBin) {
                    continue;
                }
                std::vector<uint8_t> bytes(segment.FileSize);
                codeBin.clear();
                codeBin.seekg(static_cast<std::streamoff>(segment.FileOffset));
                if (codeBin.read(reinterpret_cast<char*>(bytes.data()),
                                 static_cast<std::streamsize>(bytes.size()))) {
                    Sm3dlNativeGame::FindCtrLibraryNatives(
                        segment.Address, bytes, wholeAotDispatch.LibraryNatives);
                }
            }
            for (const auto& entry : wholeAotDispatch.LibraryNatives) {
                std::fprintf(stderr, "[boot-probe] biblioteca nativa pc=0x%08x\n",
                             entry.Pc);
            }
        }
        process.SetNativeBlockCallback(&ExecuteTitleWholeAot,
                                       &wholeAotDispatch);
#else
        Sm3dlNativeGame::NativeA32Process process(
            sm3dl::recomp::GetA32GeneratedRegistry(), hostServices);
#endif
        if (!frameBoundary->GuestHookPcs().empty()) {
            const auto hookPcs = frameBoundary->GuestHookPcs();
            process.SetBlockEntryCallback(
                &ObserveFrameBoundaryBlock, frameBoundary.get(),
                std::vector<uint32_t>(hookPcs.begin(), hookPcs.end()));
        }
        if (!Sm3dlNativeGame::MountNativeA32ProcessImage(
                process, *manifest, arguments->CodeBin, &error)) {
            throw std::runtime_error(error);
        }
        std::vector<Sm3dlNativeGame::Sm3dlPicaPhysicalMemoryRegion>
            picaMemoryRegions{{0x20000000U,
                               manifest->LinearHeapBaseAddress,
                               manifest->LinearHeapSize}};
        for (const auto& region : manifest->SystemRegions) {
            if (region.Name == "ctr_vram") {
                picaMemoryRegions.push_back(
                    {0x18000000U, region.Address, region.MappedSize});
                break;
            }
        }
        // CMDBUF_JUMP0/1 reads through the same physical regions as the queue.
        const Sm3dlNativeGame::Sm3dlPicaPhysicalMemoryView commandBufferView(
            process.Memory(), picaMemoryRegions);
        Sm3dlNativeGame::Sm3dlNativePicaSubmissionQueue submissionQueue(
            Sm3dlNativeGame::Sm3dlPicaPhysicalMemoryView(
                process.Memory(), std::move(picaMemoryRegions)));
        picaFrontend.SetPacketSink(&submissionQueue);
        picaFrontend.SetCommandBufferReader(
            Sm3dlNativeGame::MakeSm3dlPicaCommandBufferReader(
                commandBufferView));
        picaFrontend.SetCommandBufferViewReader(
            Sm3dlNativeGame::MakeSm3dlPicaCommandBufferViewReader(
                commandBufferView));

        auto result = RunUntilGuestWait(process);
        std::vector<Sm3dlNativeGame::Sm3dlPicaDrawSubmission> retainedDraws;
        GpuWorkCompletionStats gpuWork;
        const auto completeGpuWork = [&]() {
            // Completing can release more work (the game submits the next
            // list when it sees the P3D): a few rounds per VBlank.
            for (uint32_t round = 0;
                 arguments->CompleteGpuWork && round < 16U &&
                 result.Kind !=
                     Sm3dlNativeGame::NativeA32ProcessRunKind::Faulted &&
                 CompleteDeferredGpuWork(submissionQueue, hostServices,
                                         process.Memory(), retainedDraws,
                                         gpuWork);
                 ++round) {
                result = RunUntilGuestWait(process);
            }
        };
        completeGpuWork();
        Sm3dlNativeGame::NativeA32DspHle dspHle(
            Sm3dlNativeGame::BuildNativeA32DspPhysicalRegions(*manifest));
        const auto playerStep = [&](uint32_t vblank) {
            const uint32_t tap = vblank / arguments->MashVblanks;
            Sm3dlNativeGame::NativeA32HidState hid;
            if (tap != 0U && vblank % arguments->MashVblanks < 6U) {
                hid.Buttons = Sm3dlNativeGame::NativeA32HidButtonMask(
                    tap % 8U == 0U ? Sm3dlNativeGame::NativeA32HidButton::Start
                                   : Sm3dlNativeGame::NativeA32HidButton::A);
            }
            // SM3DL_PROBE_WALK=<first vblank>: from then on the circle pad is
            // held in a direction that changes every four taps.
            static const char* const walk = std::getenv("SM3DL_PROBE_WALK");
            if (walk != nullptr && vblank >= std::strtoul(walk, nullptr, 10)) {
                constexpr std::array<std::array<int16_t, 2>, 5> kDirections{
                    {{0, -150}, {150, 0}, {0, -150}, {-150, 0}, {0, 150}}};
                const auto& direction = kDirections[tap / 4U % kDirections.size()];
                hid.CirclePadX = direction[0];
                hid.CirclePadY = direction[1];
            }
            if (vblank % 200U == 0U) {
                std::fprintf(stderr, "[boot-probe] vblank %u round %llu\n", vblank,
                             static_cast<unsigned long long>(gpuWork.Rounds));
            }
            const auto update =
                hostServices.AdvanceHidToCurrentTick(process.Memory(), hid);
            if (update.Status ==
                Sm3dlNativeGame::NativeA32CtrHidUpdateStatus::Failed) {
                throw std::runtime_error("HID sample could not be written");
            }
            result = RunUntilGuestWait(process);
            const uint32_t frames = hostServices.TakePendingDspAudioFrames();
            std::vector<int16_t> samples;
            for (uint32_t frame = 0;
                 frame < frames &&
                 result.Kind == Sm3dlNativeGame::NativeA32ProcessRunKind::Waiting;
                 ++frame) {
                std::string dspError;
                if (!dspHle.ProcessFrame(process.Memory(), samples, &dspError) ||
                    !hostServices.SignalDspAudioFrame()) {
                    throw std::runtime_error("DSP frame failed: " + dspError);
                }
                result = RunUntilGuestWait(process);
            }
        };
        uint32_t vblanksDelivered = 0;
        uint64_t refreshTickRemainder = 0;
        uint64_t nextVblankTick = 0;
        constexpr uint64_t kCtrArm11TicksPerSecond = 268111856ULL;
        constexpr uint64_t kDisplayRefreshRate = 60ULL;
        while (vblanksDelivered < arguments->VblankCount &&
               result.Kind ==
                   Sm3dlNativeGame::NativeA32ProcessRunKind::Waiting) {
            refreshTickRemainder += kCtrArm11TicksPerSecond;
            nextVblankTick += refreshTickRemainder / kDisplayRefreshRate;
            refreshTickRemainder %= kDisplayRefreshRate;
            AdvanceGuestClockTo(process, hostServices, result,
                                nextVblankTick);
            if (result.Kind ==
                Sm3dlNativeGame::NativeA32ProcessRunKind::Faulted) {
                break;
            }
            completeGpuWork();
            if (!hostServices.SignalVBlank(process.Memory())) {
                break;
            }
            ++vblanksDelivered;
            result = RunUntilGuestWait(process);
            completeGpuWork();
            if (arguments->MashVblanks != 0U &&
                result.Kind ==
                    Sm3dlNativeGame::NativeA32ProcessRunKind::Waiting) {
                playerStep(vblanksDelivered);
                completeGpuWork();
            }
        }
        const auto& state = process.PrimaryThreadState();
        nlohmann::json registers = nlohmann::json::array();
        for (uint32_t value : state.r) {
            registers.push_back(value);
        }
        nlohmann::json threads = nlohmann::json::array();
        nlohmann::json ipcCommandBuffers = nlohmann::json::array();
        nlohmann::json ipcStaticBuffers = nlohmann::json::array();
        std::vector<uint32_t> memoryCandidates;
        for (uint32_t threadId = 0; threadId < process.ThreadCount();
             ++threadId) {
            const auto* threadState = process.ThreadState(threadId);
            if (threadState == nullptr) {
                continue;
            }
            nlohmann::json threadRegisters = nlohmann::json::array();
            for (uint32_t value : threadState->r) {
                threadRegisters.push_back(value);
                memoryCandidates.push_back(value);
            }
            nlohmann::json stackWords = nlohmann::json::array();
            const uint32_t stackAddress = threadState->r[13];
            for (uint32_t offset = 0; offset < 0x80U; offset += 4U) {
                uint32_t value = 0;
                if (!process.Memory().Read32(stackAddress + offset, &value)) {
                    break;
                }
                stackWords.push_back(value);
                memoryCandidates.push_back(value);
            }
            threads.push_back({
                {"id", threadId},
                {"status", ThreadStatusName(process.ThreadStatus(threadId))},
                {"priority", process.ThreadPriority(threadId).value_or(0)},
                {"registers", std::move(threadRegisters)},
                {"cpsr", threadState->cpsr},
                {"fpscr", threadState->fpscr},
                {"thread_pointer", threadState->thread_pointer},
                {"stack_address", stackAddress},
                {"stack_words", std::move(stackWords)},
            });
            const uint32_t commandBufferAddress =
                threadState->thread_pointer + 0x80U;
            nlohmann::json commandWords = nlohmann::json::array();
            for (uint32_t offset = 0; offset < 0x100U; offset += 4U) {
                uint32_t value = 0;
                if (!process.Memory().Read32(commandBufferAddress + offset,
                                             &value)) {
                    break;
                }
                commandWords.push_back(value);
            }
            ipcCommandBuffers.push_back({
                {"thread_id", threadId},
                {"address", commandBufferAddress},
                {"words", std::move(commandWords)},
            });
            const uint32_t staticBufferAddress =
                threadState->thread_pointer + 0x180U;
            nlohmann::json staticBufferWords = nlohmann::json::array();
            for (uint32_t offset = 0; offset < 0x80U; offset += 4U) {
                uint32_t value = 0;
                if (!process.Memory().Read32(staticBufferAddress + offset,
                                             &value)) {
                    break;
                }
                staticBufferWords.push_back(value);
            }
            ipcStaticBuffers.push_back({
                {"thread_id", threadId},
                {"address", staticBufferAddress},
                {"words", std::move(staticBufferWords)},
            });
        }
        nlohmann::json memorySnapshots = nlohmann::json::array();
        std::set<uint32_t> capturedAddresses;
        for (size_t index = 0;
             index < memoryCandidates.size() && memorySnapshots.size() < 512U;
             ++index) {
            const uint32_t address = memoryCandidates[index] & ~3U;
            if (!capturedAddresses.insert(address).second ||
                !process.Memory().IsMapped(address, 0x100U)) {
                continue;
            }
            nlohmann::json words = nlohmann::json::array();
            for (uint32_t offset = 0; offset < 0x100U; offset += 4U) {
                uint32_t value = 0;
                if (!process.Memory().Read32(address + offset, &value)) {
                    break;
                }
                words.push_back(value);
                memoryCandidates.push_back(value);
            }
            memorySnapshots.push_back({
                {"address", address},
                {"words", std::move(words)},
            });
        }
        nlohmann::json svcEvents = nlohmann::json::array();
        for (const auto& event : hostServices.SvcEvents()) {
            svcEvents.push_back({
                {"immediate", event.Immediate},
                {"pc", event.Pc},
                {"thread_id", event.ThreadId},
                {"handled", event.Handled},
                {"name", event.Name},
                {"detail", event.Detail},
            });
        }
        const auto lastSvc = hostServices.SvcEvents().empty()
                                 ? Sm3dlNativeGame::NativeA32CtrSvcEvent{}
                                 : hostServices.SvcEvents().back();
        const std::string boundaryKind =
            hostServices.FallbackReason() !=
                    sm3dl::recomp::a32::FallbackReason::None
                ? "fallback"
                : (!hostServices.SvcEvents().empty() ? "svc" : "dispatch");
        nlohmann::json gspCommands = nlohmann::json::array();
        for (const auto& command : picaFrontend.PendingGspCommands()) {
            gspCommands.push_back({
                {"control", command.Control},
                {"id", command.Control & 0xFFU},
                {"parameters", command.Parameters},
            });
        }
        nlohmann::json hardwareWrites = nlohmann::json::array();
        for (const auto& write : picaFrontend.PendingWrites()) {
            hardwareWrites.push_back({
                {"offset", write.Offset},
                {"physical_address", write.PhysicalAddress},
                {"value", write.Value},
            });
        }
        nlohmann::json drawPackets = nlohmann::json::array();
        for (const auto& draw : picaFrontend.PendingDrawPackets()) {
            nlohmann::json registers = nlohmann::json::array();
            for (size_t registerId = 0;
                 registerId < draw.Registers.size(); ++registerId) {
                if (draw.Registers[registerId] != 0U) {
                    registers.push_back(
                        {registerId, draw.Registers[registerId]});
                }
            }
            drawPackets.push_back({
                {"command_list_address", draw.CommandListAddress},
                {"command_list_offset_words", draw.CommandListOffsetWords},
                {"indexed", draw.Indexed},
                {"nonzero_registers", std::move(registers)},
            });
        }
        nlohmann::json drawSubmissions = nlohmann::json::array();
        std::unordered_map<uint64_t, std::pair<bool, std::string>>
            compiledVertexShaders;
        std::unordered_map<uint64_t, std::pair<bool, std::string>>
            compiledFragmentShaders;
        const auto pendingDraws = submissionQueue.PendingDraws();
        retainedDraws.insert(retainedDraws.end(), pendingDraws.begin(),
                             pendingDraws.end());
        for (const auto& submission : retainedDraws) {
            nlohmann::json resources = nlohmann::json::array();
            for (const auto& resource : submission.Resources) {
                resources.push_back({
                    {"kind", static_cast<uint32_t>(resource.Kind)},
                    {"slot", resource.Slot},
                    {"physical_address", resource.PhysicalAddress},
                    {"first_element", resource.FirstElement},
                    {"byte_count", resource.ResolvedBytes().size()},
                });
            }
            nlohmann::json defaultAttributes = nlohmann::json::array();
            for (size_t attribute = 0;
                 attribute < submission.State.VertexInput.AttributeCount;
                 ++attribute) {
                if (!submission.State.VertexInput.Attributes[attribute].Default) {
                    continue;
                }
                defaultAttributes.push_back({
                    {"attribute", attribute},
                    {"input_register",
                     submission.State.ShaderInterface
                         .InputRegisterByAttribute[attribute]},
                    {"value", submission.Packet.DefaultAttributes[attribute]},
                });
            }
            Sm3dlNativeGame::Sm3dlPicaGeneratedVertexShader vertexShader;
            std::string shaderError;
            const bool vertexShaderGenerated =
                Sm3dlNativeGame::GenerateSm3dlPicaVertexShader(
                    submission.Packet, submission.State, vertexShader,
                    &shaderError);
            bool vertexShaderCacheHit = false;
            bool vertexShaderCompiled = false;
            std::string shaderCompileError;
            if (vertexShaderGenerated) {
                const auto cached =
                    compiledVertexShaders.find(vertexShader.StateKey);
                if (cached != compiledVertexShaders.end()) {
                    vertexShaderCacheHit = true;
                    vertexShaderCompiled = cached->second.first;
                    shaderCompileError = cached->second.second;
                } else {
                    vertexShaderCompiled = CompileVertexShader(
                        vertexShader.Source, shaderCompileError);
                    compiledVertexShaders.emplace(
                        vertexShader.StateKey,
                        std::pair{vertexShaderCompiled, shaderCompileError});
                }
            }
            Sm3dlNativeGame::Sm3dlPicaGeneratedFragmentShader fragmentShader;
            std::string fragmentShaderError;
            const bool fragmentShaderGenerated =
                Sm3dlNativeGame::GenerateSm3dlPicaFragmentShader(
                    submission.Packet, submission.State, fragmentShader,
                    &fragmentShaderError);
            bool fragmentShaderCacheHit = false;
            bool fragmentShaderCompiled = false;
            std::string fragmentShaderCompileError;
            if (fragmentShaderGenerated) {
                const auto cached =
                    compiledFragmentShaders.find(fragmentShader.StateKey);
                if (cached != compiledFragmentShaders.end()) {
                    fragmentShaderCacheHit = true;
                    fragmentShaderCompiled = cached->second.first;
                    fragmentShaderCompileError = cached->second.second;
                } else {
                    fragmentShaderCompiled = CompileFragmentShader(
                        fragmentShader.Source, fragmentShaderCompileError);
                    compiledFragmentShaders.emplace(
                        fragmentShader.StateKey,
                        std::pair{fragmentShaderCompiled,
                                  fragmentShaderCompileError});
                }
            }
            Sm3dlNativeGame::Sm3dlPicaVulkanDrawPlan vulkanPlan;
            std::string vulkanPlanError;
            const bool vulkanPlanBuilt =
                Sm3dlNativeGame::BuildSm3dlPicaVulkanDrawPlan(
                    submission, vulkanPlan, &vulkanPlanError);
            drawSubmissions.push_back({
                {"id", submission.Id},
                {"minimum_vertex_index", submission.MinimumVertexIndex},
                {"maximum_vertex_index", submission.MaximumVertexIndex},
                {"vertex_count", submission.State.VertexInput.VertexCount},
                {"indexed", submission.State.VertexInput.Indexed},
                {"vertex_program_words",
                 submission.Packet.VertexShader.ProgramWordCount},
                {"vertex_swizzle_words",
                 submission.Packet.VertexShader.SwizzleWordCount},
                {"vertex_shader_generated", vertexShaderGenerated},
                {"vertex_shader_error", shaderError},
                {"vertex_shader_state_key", vertexShader.StateKey},
                {"vertex_shader_source_bytes", vertexShader.Source.size()},
                {"vertex_shader_compiled", vertexShaderCompiled},
                {"vertex_shader_cache_hit", vertexShaderCacheHit},
                {"vertex_shader_compile_error", shaderCompileError},
                {"fragment_shader_generated", fragmentShaderGenerated},
                {"fragment_shader_error", fragmentShaderError},
                {"fragment_shader_state_key", fragmentShader.StateKey},
                {"fragment_shader_source_bytes", fragmentShader.Source.size()},
                {"fragment_shader_compiled", fragmentShaderCompiled},
                {"fragment_shader_cache_hit", fragmentShaderCacheHit},
                {"fragment_shader_compile_error", fragmentShaderCompileError},
                {"vulkan_plan_built", vulkanPlanBuilt},
                {"vulkan_plan_error", vulkanPlanError},
                {"vulkan_vertex_bindings", vulkanPlan.VertexBindings.size()},
                {"vulkan_vertex_attributes",
                 vulkanPlan.VertexAttributes.size()},
                {"vulkan_index_bytes", vulkanPlan.ResolvedIndexBytes().size()},
                {"vulkan_base_vertex", vulkanPlan.BaseVertex},
                {"vulkan_texture_bindings", vulkanPlan.Textures.size()},
                {"pipeline_state",
                 {{"topology",
                   static_cast<uint32_t>(submission.State.Topology)},
                  {"cull_mode",
                   static_cast<uint32_t>(submission.State.CullMode)},
                  {"viewport",
                   {{"half_width", submission.State.Viewport.HalfWidth},
                    {"half_height", submission.State.Viewport.HalfHeight},
                    {"corner_x", submission.State.Viewport.CornerX},
                    {"corner_y", submission.State.Viewport.CornerY},
                    {"depth_range", submission.State.Viewport.DepthRange},
                    {"near_plane", submission.State.Viewport.NearPlane},
                    {"z_buffering", submission.State.Viewport.ZBuffering}}},
                  {"scissor",
                   {{"mode",
                     static_cast<uint32_t>(submission.State.Scissor.Mode)},
                    {"x1", submission.State.Scissor.X1},
                    {"y1", submission.State.Scissor.Y1},
                    {"x2", submission.State.Scissor.X2},
                    {"y2", submission.State.Scissor.Y2}}},
                  {"color_write_mask",
                   submission.State.OutputMerger.ColorWriteMask},
                  {"fragment_operation_mode",
                   submission.State.OutputMerger.FragmentOperationMode},
                  {"logic_operation",
                   static_cast<uint32_t>(
                       submission.State.OutputMerger.LogicOperation)},
                  {"blend_enabled",
                   submission.State.OutputMerger.Blend.Enabled},
                  {"depth_test_enabled",
                   submission.State.OutputMerger.Depth.TestEnabled},
                  {"depth_write_enabled",
                   submission.State.OutputMerger.Depth.WriteEnabled},
                  {"depth_compare",
                   static_cast<uint32_t>(
                       submission.State.OutputMerger.Depth.Compare)},
                  {"stencil_enabled",
                   submission.State.OutputMerger.Stencil.Enabled}}},
                {"default_attributes", std::move(defaultAttributes)},
                {"resources", std::move(resources)},
            });
        }
#if defined(SM3DL_BOOT_PROBE_WHOLE_AOT)
        const auto wholeAotStats =
            Sm3dlNativeGame::GetSm3dlCompiledFunctionStats();
        const nlohmann::json wholeAot = {
            {"entry_points",
             Sm3dlNativeGame::Sm3dlCompiledFunctionEntryPoints(true, false)
                 .size()},
            {"calls", wholeAotStats.WholeAotCalls},
            {"svc_exits", wholeAotStats.WholeAotSvcExits},
            {"block_limit_exits", wholeAotStats.WholeAotBlockLimitExits},
            {"memory_faults", wholeAotStats.WholeAotMemoryFaults},
            {"unsupported_exits", wholeAotStats.WholeAotUnsupportedExits},
            {"manual_compiled_calls", wholeAotStats.Calls},
        };
#else
        const nlohmann::json wholeAot = nullptr;
#endif
        nlohmann::json frameBoundaryReport = DescribeFrameBoundary(*frameBoundary);
        {
            const auto& stats = frameBoundary->Stats();
            std::fprintf(
                stderr,
                "[boot-probe] frame boundaries (%s): %llu in %llu vblanks "
                "(%.3f/vblank, interval %llu..%llu vblanks, histogram "
                "1/2/3/4/5+ = %llu/%llu/%llu/%llu/%llu); GSP commits "
                "top=%llu bottom=%llu (SetBufferSwap=%llu, shared mem=%llu)",
                Sm3dlNativeGame::FrameBoundarySourceName(
                    frameBoundary->Source()),
                static_cast<unsigned long long>(stats.Boundaries),
                static_cast<unsigned long long>(stats.VBlanks),
                stats.BoundariesPerVBlank(),
                static_cast<unsigned long long>(stats.MinimumIntervalVBlanks),
                static_cast<unsigned long long>(stats.MaximumIntervalVBlanks),
                static_cast<unsigned long long>(stats.IntervalHistogram[0]),
                static_cast<unsigned long long>(stats.IntervalHistogram[1]),
                static_cast<unsigned long long>(stats.IntervalHistogram[2]),
                static_cast<unsigned long long>(stats.IntervalHistogram[3]),
                static_cast<unsigned long long>(stats.IntervalHistogram[4]),
                static_cast<unsigned long long>(stats.ScreenCommits[0]),
                static_cast<unsigned long long>(stats.ScreenCommits[1]),
                static_cast<unsigned long long>(stats.SetBufferSwapCommits),
                static_cast<unsigned long long>(stats.SharedMemoryCommits));
            std::fprintf(stderr, "\n");
        }
        std::fprintf(stderr,
                     "[boot-probe] fim: run=%s vblanks=%u/%u svcs=%llu "
                     "ultimo_svc=\"%s\" pc=0x%08x%s%s\n",
                     RunKindName(result.Kind), vblanksDelivered,
                     arguments->VblankCount,
                     static_cast<unsigned long long>(
                         hostServices.SvcEventCount()),
                     lastSvc.Name.c_str(),
                     boundaryKind == "fallback" ? hostServices.FallbackPc()
                                                : lastSvc.Pc,
                     result.Error.empty() ? "" : " erro=",
                     result.Error.c_str());
        const nlohmann::json report = {
            {"format", "sm3dl_native_a32_boot_probe_v1"},
            {"title",
             {{"title_id", manifest->TitleId.has_value()
                               ? nlohmann::json(*manifest->TitleId)
                               : nlohmann::json(nullptr)},
              {"profile", std::string(profile.Name)},
              {"manual_compiled_functions", profile.ManualCompiledFunctions},
              {"stub_unknown_services", profile.StubUnknownServices},
              {"kernel_wait_timeouts", profile.KernelWaitTimeouts}}},
            {"whole_aot", wholeAot},
            {"frame_boundary", std::move(frameBoundaryReport)},
            {"gpu_work_completion",
             arguments->CompleteGpuWork
                 ? nlohmann::json{{"rounds", gpuWork.Rounds},
                                  {"draws", gpuWork.Draws},
                                  {"memory_fills", gpuWork.MemoryFills},
                                  {"completions", gpuWork.Completions},
                                  {"display_transfers",
                                   gpuWork.DisplayTransfers},
                                  {"interrupts_signaled",
                                   gpuWork.InterruptsSignaled}}
                 : nlohmann::json(nullptr)},
            {"process",
             {{"name", manifest->ProcessName},
              {"entrypoint", manifest->EntryAddress},
              {"code_bin_sha256", manifest->CodeBinSha256},
              {"mapped_regions", process.Memory().RegionCount()}}},
            {"pica_frontend",
             {{"hardware_register_writes",
              picaFrontend.HardwareWriteCount()},
              {"hardware_register_write_records", std::move(hardwareWrites)},
              {"gsp_commands", std::move(gspCommands)},
              {"pica_register_writes",
               picaFrontend.PendingRegisterWrites().size()},
              {"draw_packets", picaFrontend.PendingDrawPackets().size()},
              {"draw_packet_records", std::move(drawPackets)},
              {"draw_submissions", std::move(drawSubmissions)}}},
            {"run",
             {{"kind", RunKindName(result.Kind)},
              {"error", result.Error},
              {"exit_kind", static_cast<uint32_t>(result.Exit.kind)},
              {"exit_pc", result.Exit.pc},
              {"exit_detail", result.Exit.detail},
              {"host_transitions", result.HostTransitions},
              {"vblanks_requested", arguments->VblankCount},
              {"vblanks_delivered", vblanksDelivered},
              {"system_ticks", hostServices.SystemTicks()}}},
            {"boundary",
             {{"kind", boundaryKind},
              {"pc", boundaryKind == "fallback" ? hostServices.FallbackPc()
                                                  : lastSvc.Pc},
              {"svc_immediate", lastSvc.Immediate},
              {"svc_name", lastSvc.Name},
              {"svc_handled", lastSvc.Handled},
              {"fallback_reason",
               static_cast<uint32_t>(hostServices.FallbackReason())},
              {"raw_operation", hostServices.FallbackRawOperation()}}},
            {"svc_events", svcEvents},
            {"threads", std::move(threads)},
            {"ipc_command_buffers", std::move(ipcCommandBuffers)},
            {"ipc_static_buffers", std::move(ipcStaticBuffers)},
            {"memory_snapshots", std::move(memorySnapshots)},
            {"state",
             {{"registers", registers},
              {"cpsr", state.cpsr},
              {"fpscr", state.fpscr},
              {"thread_pointer", state.thread_pointer}}},
        };
        WriteReport(report, arguments->Output);
        return result.Kind ==
                       Sm3dlNativeGame::NativeA32ProcessRunKind::Waiting &&
                   boundaryKind == "svc"
                   ? 0
                   : 2;
    } catch (const std::exception& exception) {
        std::cerr << "sm3dl_native_a32_boot_probe: " << exception.what()
                  << '\n';
        return 1;
    }
}
