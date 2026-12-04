#include "sm3dl_game_module_ui_profile.h"

#include "sm3dl_native_a32_process.h"
#include "sm3dl_top_screen_mod_profile.h"

#include <utility>

namespace Sm3dlNativeGame {
namespace {

void SetError(std::string *error, std::string message) {
  if (error != nullptr) {
    *error = std::move(message);
  }
}

} // namespace

bool Sm3dlGameModuleUiProfileRuntime::ApplyAfterMount(NativeA32Process &process,
                                                      std::string *error) {
  mStats = {};
  if (mProfile == Sm3dlGameModuleUiProfile::Native) {
    return true;
  }

  TopScreenLayoutApplyStats layout;
  std::string detail;
  if (!ApplyTopScreenVerifiedLayout(process.Memory(), &layout, &detail)) {
    SetError(error, "TopScreen layout rejected the mounted title: " + detail);
    return false;
  }

  TopScreenRuntimeGeometryApplyStats geometry;
  if (layout.WordsChanged != 0U && !RebindTopScreenVerifiedRuntimeGeometry(
                                       process.Memory(), &geometry, &detail)) {
    SetError(error, "TopScreen runtime geometry rejected the mounted title: " +
                        detail);
    return false;
  }

  mStats.LayoutContractsChecked = layout.ContractsChecked;
  mStats.LayoutWordsWritten = layout.WordsWritten;
  mStats.LayoutWordsChanged = layout.WordsChanged;
  mStats.RuntimeStreamsRebound = geometry.StreamsRebound;
  mStats.RuntimeQuadsRebound = geometry.QuadsRebound;
  return true;
}

Sm3dlGameModuleUiProfile
Sm3dlGameModuleUiProfileRuntime::Profile() const noexcept {
  return mProfile;
}

const Sm3dlGameModuleUiProfileStats &
Sm3dlGameModuleUiProfileRuntime::Stats() const noexcept {
  return mStats;
}

} // namespace Sm3dlNativeGame
