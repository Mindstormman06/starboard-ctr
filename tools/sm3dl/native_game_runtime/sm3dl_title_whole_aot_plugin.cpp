#include "sm3dl_title_aot_abi.h"
#include "sm3dl_title_whole_aot_abi.h"

#include "sm3dl_native_a32_memory.h"
#include "sm3dl_whole_aot_generated.h"

#if defined(_WIN32)
#define SM3DL_TITLE_AOT_EXPORT __declspec(dllexport)
#else
#define SM3DL_TITLE_AOT_EXPORT __attribute__((visibility("default")))
#endif

namespace Sm3dlNativeGame {

namespace {

bool PluginExecutionActive() noexcept {
  return Sm3dlWholeAotExecutionActive();
}

void PluginObservableExit(
    uint32_t pc, const sm3dl::recomp::a32::GuestState *state) {
  if (state == nullptr) {
    Sm3dlWholeAotExitAt(pc);
  }
  Sm3dlWholeAotExitAt(pc, *state);
}

} // namespace

extern "C" SM3DL_TITLE_AOT_EXPORT const Sm3dlDirectAotProgramV1 *
sm3dl_title_aot_query(uint32_t) noexcept {
  return nullptr;
}

extern "C" SM3DL_TITLE_AOT_EXPORT const Sm3dlWholeAotProgramV2 *
sm3dl_title_whole_aot_query(uint32_t requestedAbi) noexcept {
  if (requestedAbi != kSm3dlWholeAotPluginAbiV2) {
    return nullptr;
  }
  static const Sm3dlWholeAotProgramV2 program = [] {
    const auto entries = Sm3dlWholeAotEntryPoints();
    return Sm3dlWholeAotProgramV2{
        kSm3dlWholeAotPluginAbiV2, sizeof(Sm3dlWholeAotProgramV2),
        entries.data(), entries.size(), ExecuteSm3dlWholeAotFunction,
        PluginExecutionActive, PluginObservableExit,
        NativeA32Memory::WriteObservationAbiVersion()};
  }();
  return &program;
}

} // namespace Sm3dlNativeGame
