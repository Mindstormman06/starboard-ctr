#pragma once

// Half-step presents (opt-in: config/fps60_half_step on the Switch,
// TRIAEVUM_FPS60_HALF_STEP=1 on the desktop; only with 60 fps interpolation).
//
// With frame interpolation a game step gives two presented pictures: the
// frame loop runs the refresh that holds the step's work in one pass and the
// refresh after it in the next, and presents after each. That needs the step
// to fit into two display periods (33.3 ms). When it does not, the scheduler
// owes both refreshes at every pass, runs them together, and only one picture
// per step is presented: 27 pictures per second at 37 ms per step.
//
// Half-step presents keep two pictures per step in that case: the pass that
// starts a step's refresh stops running the guest about half way through the
// step's time, presents the in-between picture it already has, and the next
// pass finishes the refresh. The guest is only paused inside the first run of
// the refresh, before the frame loop has handed any of the step's draws to
// the renderer, so the renderer never presents with a partly drawn guest
// frame behind it.
//
// This class decides when: it follows how long a refresh with the step's work
// takes and turns the pause on when that is longer than two display periods
// allow (with hysteresis), at half that time.

#include <algorithm>
#include <optional>

namespace Oot3dNativeGame {

class NativeHalfStepPresents {
  public:
    // A refresh shorter than this is not the one with the step's work.
    static constexpr double kHeavyRefreshSeconds = 0.008;
    // On above this, off below that (seconds of a heavy refresh).
    static constexpr double kEnableSeconds = 0.0305;
    static constexpr double kDisableSeconds = 0.0270;
    static constexpr double kMinimumPauseSeconds = 0.010;
    static constexpr double kMaximumPauseSeconds = 0.035;

    void SetEnabled(bool enabled) noexcept {
        mEnabled = enabled;
        if (!enabled) mActive = false;
    }
    [[nodiscard]] bool Enabled() const noexcept { return mEnabled; }
    // The game is too slow for two passes per step right now.
    [[nodiscard]] bool Active() const noexcept { return mEnabled && mActive; }

    // A refresh has run to its end: its time on the game thread (both parts
    // if it was paused, without the presentation in between).
    void ObserveRefresh(double seconds) noexcept {
        if (!mEnabled || seconds < kHeavyRefreshSeconds) return;
        mHeavySeconds = mHeavySeconds > 0.0 ? 0.75 * mHeavySeconds + 0.25 * seconds : seconds;
        if (mHeavySeconds >= kEnableSeconds) mActive = true;
        else if (mHeavySeconds <= kDisableSeconds) mActive = false;
    }

    // How long the first run of a pass's first refresh may take before it is
    // paused; nothing while the game keeps up.
    [[nodiscard]] std::optional<double> PauseAfterSeconds() const noexcept {
        if (!Active()) return std::nullopt;
        return std::clamp(mHeavySeconds * 0.5, kMinimumPauseSeconds, kMaximumPauseSeconds);
    }

    [[nodiscard]] double HeavyRefreshSeconds() const noexcept { return mHeavySeconds; }

  private:
    bool mEnabled = false;
    bool mActive = false;
    double mHeavySeconds = 0.0;
};

} // namespace Oot3dNativeGame
