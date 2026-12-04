#include "sm3dl_title_aot_abi.h"
#include "sm3dl_title_whole_aot_abi.h"

#if defined(_WIN32)
#define SM3DL_TITLE_AOT_EXPORT __declspec(dllexport)
#else
#define SM3DL_TITLE_AOT_EXPORT __attribute__((visibility("default")))
#endif

namespace Sm3dlNativeGame {

extern "C" SM3DL_TITLE_AOT_EXPORT const Sm3dlDirectAotProgramV1 *
sm3dl_title_aot_query(uint32_t) noexcept {
  return nullptr;
}

extern "C" SM3DL_TITLE_AOT_EXPORT const Sm3dlWholeAotProgramV2 *
sm3dl_title_whole_aot_query(uint32_t) noexcept {
  return nullptr;
}

} // namespace Sm3dlNativeGame
