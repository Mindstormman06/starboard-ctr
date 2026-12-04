#pragma once

// Late controller read for 60 pictures per second (config/input_frame_delay;
// the comparison cycle's "framedelay" and the settings menu turn it).
//
// With pair presents the game thread reads the controller, runs a game step
// and then blocks at the frame-ending submit until the render thread has
// shown the previous step's two pictures. Whatever time the step leaves
// before that point is time the input waits for nothing. Reading the
// controller later by that slack shows a step's result with less delay and
// at the same moment as before.
//
// Each pair pass reports its slack: the wait at the frame-ending submit plus
// the delay it was read with (so the delay does not feed back into the
// measure). The delay before the next read is the smallest slack of the
// last kWindow pair passes minus kMarginMs, at most kCapMs. A pass whose
// wait was under kNearMissMs is a near miss: no delay for the next
// kCooldownPasses passes. Passes that are not pair passes reset the window.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace Oot3dNativeGame {

class InputFrameDelay {
  public:
    static constexpr size_t kWindow = 32U;
    static constexpr double kMarginMs = 3.0;
    static constexpr double kCapMs = 12.0;
    static constexpr double kNearMissMs = 1.0;
    static constexpr uint32_t kCooldownPasses = 60U;

    // After the frame-ending submit of a pass.
    void Observe(bool pairPass, double submitWaitMs, double appliedDelayMs) noexcept {
        if (!pairPass) {
            mCount = 0U;
            return;
        }
        if (appliedDelayMs > 0.0 && submitWaitMs < kNearMissMs) {
            mCooldown = kCooldownPasses;
            mCount = 0U;
            return;
        }
        if (mCooldown > 0U) --mCooldown;
        mSlack[mNext] = std::max(0.0, submitWaitMs) + std::max(0.0, appliedDelayMs);
        mNext = (mNext + 1U) % kWindow;
        mCount = std::min(mCount + 1U, kWindow);
    }

    // Before the controller read of the next pass: milliseconds to wait.
    [[nodiscard]] double NextDelayMs() const noexcept {
        if (mCooldown > 0U || mCount < kWindow) return 0.0;
        double smallest = mSlack[0];
        for (size_t index = 1; index < kWindow; ++index) smallest = std::min(smallest, mSlack[index]);
        return std::clamp(smallest - kMarginMs, 0.0, kCapMs);
    }

  private:
    std::array<double, kWindow> mSlack{};
    size_t mNext = 0U;
    size_t mCount = 0U;
    uint32_t mCooldown = 0U;
};

} // namespace Oot3dNativeGame
