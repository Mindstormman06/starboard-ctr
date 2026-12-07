#include "sm3dl_native_direct_aot.h"

#include "sm3dl_native_a32_memory.h"
#include "recomp/a32_runtime.h"
#include "sm3dl_title_whole_aot_abi.h"
#include "sm3dl_title_plugin_loader.h"
#include <stdexcept>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#elif defined(__SWITCH__) && defined(SM3DL_SWITCH_DYNAMIC_TITLE_PLUGIN)
#include "sm3dl_switch_elf_loader.h"
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>

namespace Sm3dlNativeGame {
namespace {

namespace a32 = sm3dl::recomp::a32;

std::string gSwitchPluginLoadError;

#if defined(_WIN32) || defined(__linux__) || \
    (defined(__SWITCH__) && defined(SM3DL_SWITCH_DYNAMIC_TITLE_PLUGIN))
std::filesystem::path SelectedPlugin;
bool PluginQueried = false;

#if defined(_WIN32)
HMODULE TitleModule() noexcept {
  static HMODULE module = []() noexcept -> HMODULE {
    PluginQueried = true;
    try {
      auto path = SelectedPlugin;
      if (path.empty()) {
        wchar_t executable[32768];
        const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
        if (length == 0 || length == 32768) return nullptr;
        path = std::filesystem::path(executable).parent_path() / L"sm3dl_title_aot.dll";
      }
      return LoadLibraryExW(path.c_str(), nullptr,
          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    } catch (...) {
      return nullptr;
    }
  }();
  return module;
}
#elif defined(__linux__)
void* TitleModule() noexcept {
  // ABI tables contain function pointers used for the entire process lifetime.
  static void* module = []() noexcept -> void* {
    PluginQueried = true;
    try {
      auto path = SelectedPlugin;
      if (path.empty()) {
        path = std::filesystem::read_symlink("/proc/self/exe").parent_path() /
               "sm3dl_title_aot.so";
      }
      return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    } catch (...) {
      return nullptr;
    }
  }();
  return module;
}
#else
SwitchElfModule* TitleModule() noexcept {
  // Intentionally kept loaded for process lifetime (same as dlopen/LoadLibrary)
  // so ABI function pointers remain valid through shutdown.
  static SwitchElfModule* module = []() noexcept -> SwitchElfModule* {
    PluginQueried = true;
    try {
      const std::string path = SelectedPlugin.empty()
                                   ? std::string("sdmc:/switch/sm3dl/game/sm3dl_title_aot.so")
                                   : SelectedPlugin.string();
      auto* loaded = new (std::nothrow) SwitchElfModule();
      if (loaded == nullptr) {
        gSwitchPluginLoadError = "out of memory allocating SwitchElfModule";
        return nullptr;
      }
      std::string err;
      if (!loaded->LoadFromFile(path.c_str(), DefaultSwitchElfHostImports(), &err)) {
        gSwitchPluginLoadError = err.empty() ? ("could not load " + path) : err;
        std::fprintf(stderr, "SM3DL_SWITCH_PLUGIN load failed (%s): %s\n",
                     path.c_str(), gSwitchPluginLoadError.c_str());
        delete loaded;
        return nullptr;
      }
      std::fprintf(stderr,
                   "SM3DL_SWITCH_PLUGIN loaded %s (mode=%s base=0x%llx eh_frame=%d tls=%d)\n",
                   path.c_str(), loaded->MappingMode(),
                   static_cast<unsigned long long>(loaded->BaseAddress()),
                   loaded->EhFrameRegistered() ? 1 : 0,
                   loaded->HasIsolatedTls() ? 1 : 0);
      return loaded;
    } catch (const std::exception& ex) {
      gSwitchPluginLoadError = ex.what();
      return nullptr;
    } catch (...) {
      gSwitchPluginLoadError = "unknown error loading Switch title plugin";
      return nullptr;
    }
  }();
  return module;
}
#endif

template <class Result>
const Result* QueryTitle(const char* name, uint32_t abi) noexcept {
  auto module = TitleModule();
  if (!module) return nullptr;
  auto query = reinterpret_cast<const Result* (*)(uint32_t) noexcept>(
#if defined(_WIN32)
      GetProcAddress(module, name));
#elif defined(__linux__)
      dlsym(module, name));
#else
      module->FindSymbol(name));
#endif
  return query ? query(abi) : nullptr;
}
#endif

const Sm3dlWholeAotProgramV2 *WholeAotProgram() noexcept {
  static const Sm3dlWholeAotProgramV2 *program = []() noexcept {
    const Sm3dlWholeAotProgramV2 *candidate =
#if defined(_WIN32) || defined(__linux__) || \
    (defined(__SWITCH__) && defined(SM3DL_SWITCH_DYNAMIC_TITLE_PLUGIN))
        QueryTitle<Sm3dlWholeAotProgramV2>("sm3dl_title_whole_aot_query", kSm3dlWholeAotPluginAbiV2);
#else
        sm3dl_title_whole_aot_query(kSm3dlWholeAotPluginAbiV2);
#endif
    if (candidate == nullptr ||
        candidate->AbiVersion != kSm3dlWholeAotPluginAbiV2 ||
        candidate->StructSize < sizeof(Sm3dlWholeAotProgramV2) ||
        candidate->MemoryWriteObservationVersion != NativeA32Memory::WriteObservationAbiVersion() ||
        candidate->EntryPoints == nullptr || candidate->EntryPointCount == 0U ||
        candidate->Execute == nullptr || candidate->ExecutionActive == nullptr ||
        candidate->ObservableExit == nullptr) {
      return static_cast<const Sm3dlWholeAotProgramV2 *>(nullptr);
    }
    for (size_t index = 1U; index < candidate->EntryPointCount; ++index) {
      if (candidate->EntryPoints[index - 1U] >= candidate->EntryPoints[index]) {
        return static_cast<const Sm3dlWholeAotProgramV2 *>(nullptr);
      }
    }
    return candidate;
  }();
  return program;
}

const Sm3dlDirectAotProgramV1 *DirectAotProgram() noexcept {
  static const Sm3dlDirectAotProgramV1 *program = []() noexcept {
    const Sm3dlDirectAotProgramV1 *candidate =
#if defined(_WIN32) || defined(__linux__) || \
    (defined(__SWITCH__) && defined(SM3DL_SWITCH_DYNAMIC_TITLE_PLUGIN))
        QueryTitle<Sm3dlDirectAotProgramV1>("sm3dl_title_aot_query", kSm3dlDirectAotPluginAbiV1);
#else
        sm3dl_title_aot_query(kSm3dlDirectAotPluginAbiV1);
#endif
    if (candidate == nullptr ||
        candidate->AbiVersion != kSm3dlDirectAotPluginAbiV1 ||
        candidate->StructSize < sizeof(Sm3dlDirectAotProgramV1) ||
        candidate->DispatchPcs == nullptr ||
        candidate->DispatchFunctionIndices == nullptr ||
        candidate->DispatchCount == 0U || candidate->Functions == nullptr ||
        candidate->FunctionCount == 0U) {
      return static_cast<const Sm3dlDirectAotProgramV1 *>(nullptr);
    }
    for (size_t index = 0U; index < candidate->DispatchCount; ++index) {
      if (candidate->DispatchFunctionIndices[index] >=
              candidate->FunctionCount ||
          (index != 0U && candidate->DispatchPcs[index - 1U] >=
                              candidate->DispatchPcs[index])) {
        return static_cast<const Sm3dlDirectAotProgramV1 *>(nullptr);
      }
    }
    return candidate;
  }();
  return program;
}

const Sm3dlDirectAotFunctionV1 *
FindDirectAotFunction(const Sm3dlDirectAotProgramV1 &program,
                      uint32_t pc) noexcept {
  const uint32_t *begin = program.DispatchPcs;
  const uint32_t *end = begin + program.DispatchCount;
  const uint32_t *found = std::lower_bound(begin, end, pc);
  if (found == end || *found != pc) {
    return nullptr;
  }
  const size_t index = static_cast<size_t>(found - begin);
  return &program.Functions[program.DispatchFunctionIndices[index]];
}

void ExecuteDirectAotBlock(Sm3dlWholeAotFlow *output, Sm3dlWholeAotFrame *frame,
                           Sm3dlWholeAotContext *context, uint32_t pc,
                           const a32::PackedOp *operations,
                           uint32_t operationCount) {
  if (output == nullptr || frame == nullptr || context == nullptr ||
      operations == nullptr || operationCount == 0U) {
    if (output != nullptr) {
      *output = {Sm3dlWholeAotFlowKind::Unsupported, pc, 0U};
    }
    return;
  }
  if (!Sm3dlAotEnterBlock(*context, *frame, pc)) {
    *output = Sm3dlAotBlockLimit(*context, pc);
    return;
  }

  const a32::Block block{pc, operations, operationCount, false};
  const a32::ExecutionResult result =
      a32::ExecuteBlock(block, frame->Guest, context->Memory);
  switch (result.kind) {
  case a32::ExitKind::Fallthrough:
  case a32::ExitKind::Branch:
    *output = Sm3dlAotBranch(result.pc);
    return;
  case a32::ExitKind::Svc:
    *output = Sm3dlAotSvc(*context, result.pc, result.detail);
    return;
  case a32::ExitKind::MemoryFault:
    *output = Sm3dlAotMemoryFault(*context, result.pc, result.detail);
    return;
  case a32::ExitKind::BlockLimit:
    *output = Sm3dlAotBlockLimit(*context, result.pc);
    return;
  case a32::ExitKind::Wait:
  case a32::ExitKind::MissingBlock:
  case a32::ExitKind::Fallback:
  case a32::ExitKind::Unsupported:
    *output = {Sm3dlWholeAotFlowKind::Unsupported, result.pc, result.detail};
    return;
  }
  *output = {Sm3dlWholeAotFlowKind::Unsupported, pc, 0U};
}

bool DispatchDirectAot(const Sm3dlDirectAotProgramV1 &program, uint32_t pc,
                       Sm3dlWholeAotFrame &frame, Sm3dlWholeAotContext &context,
                       Sm3dlWholeAotFlow *output) {
  const Sm3dlDirectAotFunctionV1 *function = FindDirectAotFunction(program, pc);
  if (function == nullptr || *function == nullptr) {
    return false;
  }
  (*function)(output, &frame, &context, pc, ExecuteDirectAotBlock);
  return true;
}

} // namespace

void ConfigureTitlePlugin(const std::filesystem::path& path) {
#if defined(_WIN32) || defined(__linux__)
  if (PluginQueried) throw std::runtime_error("Title plugin was already queried");
  SelectedPlugin = std::filesystem::absolute(path).lexically_normal();
  if (!std::filesystem::is_regular_file(SelectedPlugin))
    throw std::runtime_error("Selected title plugin is missing: " + SelectedPlugin.string());
#elif defined(__SWITCH__) && defined(SM3DL_SWITCH_DYNAMIC_TITLE_PLUGIN)
  if (PluginQueried) throw std::runtime_error("Title plugin was already queried");
  SelectedPlugin = path;
  if (SelectedPlugin.empty())
    throw std::runtime_error("Selected title plugin path is empty");
#else
  throw std::runtime_error("Explicit title plugins are not supported on this platform yet");
#endif
}

const std::string& SwitchTitlePluginLoadError() noexcept {
  return gSwitchPluginLoadError;
}

bool Sm3dlWholeAotPluginV2Available() noexcept {
  return WholeAotProgram() != nullptr;
}

bool Sm3dlWholeAotPluginObservesMemoryWrites() noexcept {
  const auto* program = WholeAotProgram();
  if (program == nullptr) return DirectAotProgram() != nullptr;
  return program->StructSize >= sizeof(Sm3dlWholeAotProgramV2) &&
         program->MemoryWriteObservationVersion == NativeA32Memory::WriteObservationAbiVersion();
}

bool Sm3dlWholeAotPluginExecutionActive() noexcept {
  const Sm3dlWholeAotProgramV2 *program = WholeAotProgram();
  return program != nullptr && program->ExecutionActive();
}

[[noreturn]] void Sm3dlWholeAotPluginObservableExit(
    uint32_t pc, const a32::GuestState &state) {
  const Sm3dlWholeAotProgramV2 *program = WholeAotProgram();
  if (program != nullptr) {
    program->ObservableExit(pc, &state);
  }
  std::terminate();
}

std::span<const uint32_t> Sm3dlWholeAotEntryPoints() noexcept {
  if (const Sm3dlWholeAotProgramV2 *program = WholeAotProgram();
      program != nullptr) {
    return {program->EntryPoints, program->EntryPointCount};
  }
  const Sm3dlDirectAotProgramV1 *program = DirectAotProgram();
  return program == nullptr ? std::span<const uint32_t>{}
                            : std::span<const uint32_t>(program->DispatchPcs,
                                                        program->DispatchCount);
}

bool ExecuteSm3dlWholeAotFunction(
    uint32_t pc, a32::GuestState &state, NativeA32Memory &memory,
    a32::ExecutionResult *result, Sm3dlWholeAotStats *stats,
    Sm3dlWholeAotExternalCall externalCall, uint32_t blockBudget,
    uint32_t *blocksConsumed, a32::BlockEntryCallback blockEntry,
    void *blockEntryUser, const uint32_t *blockEntryPcs,
    size_t blockEntryPcCount, const Sm3dlAotBlockEntryFilter *blockEntryFilter,
    bool skipFirstBlockEntry, uint32_t stopPc) {
  if (const Sm3dlWholeAotProgramV2 *program = WholeAotProgram();
      program != nullptr) {
    return program->Execute(pc, state, memory, result, stats, externalCall,
                            blockBudget, blocksConsumed, blockEntry,
                            blockEntryUser, blockEntryPcs, blockEntryPcCount,
                            blockEntryFilter, skipFirstBlockEntry, stopPc);
  }
  const Sm3dlDirectAotProgramV1 *program = DirectAotProgram();
  if (program == nullptr || result == nullptr || stats == nullptr ||
      blockBudget == 0U) {
    return false;
  }
  if (blocksConsumed != nullptr) {
    *blocksConsumed = 0U;
  }

  Sm3dlWholeAotFrame frame(state);
  Sm3dlWholeAotContext context{memory,           memory,
                               *stats,           externalCall,
                               blockEntry,       blockEntryUser,
                               blockEntryPcs,    blockEntryPcCount,
                               blockEntryFilter, skipFirstBlockEntry,
                               blockBudget};
  Sm3dlWholeAotFlow flow{};
  a32::GuestState observableExitState{};
  bool restoreObservableExitState = false;
  try {
    Sm3dlWholeAotExecutionScope executionScope;
    if (!DispatchDirectAot(*program, pc, frame, context, &flow)) {
      return false;
    }
    while ((flow.Kind == Sm3dlWholeAotFlowKind::Returned ||
            flow.Kind == Sm3dlWholeAotFlowKind::Branch) &&
           flow.Pc != stopPc && context.BlocksRemaining != 0U) {
      if (!DispatchDirectAot(*program, flow.Pc, frame, context, &flow)) {
        break;
      }
      ++context.Stats.ResolvedIndirectCalls;
    }
  } catch (const Sm3dlWholeAotObservableExit &exit) {
    restoreObservableExitState =
        Sm3dlWholeAotTakeObservableExitSnapshot(exit.Pc, &observableExitState);
    flow = Sm3dlAotBranch(exit.Pc);
  }
  if (restoreObservableExitState) {
    state = observableExitState;
  }
  ++stats->Calls;
  state.r[15] = flow.Pc;
  if (blocksConsumed != nullptr) {
    *blocksConsumed =
        context.BlocksConsumed() != 0U ? context.BlocksConsumed() : 1U;
  }
  switch (flow.Kind) {
  case Sm3dlWholeAotFlowKind::Returned:
  case Sm3dlWholeAotFlowKind::Branch:
    *result = {a32::ExitKind::Branch, flow.Pc, a32::FallbackReason::None, 0U};
    return true;
  case Sm3dlWholeAotFlowKind::Svc:
    *result = {a32::ExitKind::Svc, flow.Pc, a32::FallbackReason::None,
               flow.Detail};
    return true;
  case Sm3dlWholeAotFlowKind::BlockLimit:
    *result = {a32::ExitKind::BlockLimit, flow.Pc, a32::FallbackReason::None,
               context.BlocksConsumed()};
    return true;
  case Sm3dlWholeAotFlowKind::MemoryFault:
    *result = {a32::ExitKind::MemoryFault, flow.Pc, a32::FallbackReason::None,
               flow.Detail};
    return true;
  case Sm3dlWholeAotFlowKind::Unsupported:
    ++stats->UnsupportedExits;
    *result = {a32::ExitKind::Unsupported, flow.Pc,
               a32::FallbackReason::Unsupported, flow.Detail};
    return true;
  }
  return false;
}

} // namespace Sm3dlNativeGame
