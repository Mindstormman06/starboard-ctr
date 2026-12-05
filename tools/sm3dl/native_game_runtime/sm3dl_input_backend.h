#pragma once

#include "fast/sm3dl/debug_menu.h"

#include "sm3dl_native_a32_input.h"
#include "sm3dl/input_service_adapter.h"

#include <cstdint>

namespace Fast {
class Fast3dWindow;
}

namespace Sm3dlNativeGame {

struct Sm3dlSm3dlInputStats {
  std::uint64_t HostPolls = 0U;
  std::uint64_t ServiceReads = 0U;
};

// SDL/Ship input remains a host concern. This adapter publishes only the
// normalized 3DS control surface through Sm3dl's title-neutral service ABI.
class Sm3dlSm3dlInputBackend final
    : public sm3dl::module::InputServiceBackendV1 {
public:
  explicit Sm3dlSm3dlInputBackend(NativeControlConfig config);

  // Returns false when the host-level exit binding was pressed.
  bool Poll(Fast::Fast3dWindow &window, double samplePeriodSeconds);

  Sm3dlModuleStatusV1
  ReadState(std::uint32_t playerIndex,
            sm3dl::module::InputStateV1 *state) override;

  [[nodiscard]] const Sm3dlSm3dlInputStats &Stats() const noexcept;

private:
  NativeControlConfig mConfig;
  std::int32_t mControllerInstance = -1;
  NativeRightStickProfileState mRightStickProfile;
  Fast::Sm3dl::DebugMenuCombo mDebugMenuCombo;
  ThreeDsRecomp::Input::VirtualMotionState mVirtualMotion;
  sm3dl::module::InputStateV1 mState;
  Sm3dlSm3dlInputStats mStats;
};

} // namespace Sm3dlNativeGame
