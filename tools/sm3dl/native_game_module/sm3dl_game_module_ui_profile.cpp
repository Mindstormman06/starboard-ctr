#include "sm3dl_game_module_ui_profile.h"

namespace Sm3dlNativeGame {

bool Sm3dlGameModuleUiProfileRuntime::ApplyAfterMount(NativeA32Process &process,
                                                      std::string *error) {
  static_cast<void>(process);
  static_cast<void>(error);
  mStats = {};
  return true;
}

bool Sm3dlGameModuleUiProfileRuntime::UpdateLive(NativeA32Process &process,
                                                 std::string *error) {
  static_cast<void>(process);
  static_cast<void>(error);
  return true;
}

} // namespace Sm3dlNativeGame
