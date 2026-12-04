#pragma once

// Controller tap latch (config/input_tap_latch, off; desktop
// TRIAEVUM_INPUT_TAP_LATCH=1). The game reads the controller once per pass
// (a game step, 33 ms at 60 pictures per second), and the poll reads SDL's
// current controller state: a button pressed and released between two polls
// was never seen. SDL reports each press as an event when it updates the
// controller (the render thread's event pump and the poll itself, so about
// every 17 ms). An event watch records presses here; the poll counts a latched
// button as held once, then clears the latch when a guest refresh consumes
// the poll. Buttons are numbered as ThreeDsRecomp::Input::GamepadButton (0-14
// = SDL's controller buttons, 15 and 16 = the left and right triggers).
// Watchers run in the thread that produced the event, so the state is atomic.

#include <atomic>
#include <cstdint>

namespace Oot3dNativeGame {

class ControllerTapLatch {
  public:
    static constexpr int kButtonCount = 15;
    static constexpr int kLeftTrigger = 15;
    static constexpr int kRightTrigger = 16;

    // The controller whose events count (SDL instance id; negative: none).
    void SetController(int32_t instanceId, int16_t triggerThreshold) noexcept {
        mInstance.store(instanceId, std::memory_order_relaxed);
        mTriggerThreshold.store(triggerThreshold, std::memory_order_relaxed);
    }

    // SDL_CONTROLLERBUTTONDOWN.
    void ObserveButtonDown(int32_t instanceId, int button) noexcept {
        if (!Counts(instanceId) || button < 0 || button >= kButtonCount) return;
        mMask.fetch_or(uint32_t{1} << static_cast<unsigned>(button), std::memory_order_relaxed);
    }

    // SDL_CONTROLLERAXISMOTION of a trigger.
    void ObserveTrigger(int32_t instanceId, bool left, int16_t value) noexcept {
        if (!Counts(instanceId) || value <= mTriggerThreshold.load(std::memory_order_relaxed)) return;
        const int bit = left ? kLeftTrigger : kRightTrigger;
        mMask.fetch_or(uint32_t{1} << static_cast<unsigned>(bit), std::memory_order_relaxed);
    }

    // The presses recorded since the last Take; Take also clears them.
    [[nodiscard]] uint32_t Peek() const noexcept { return mMask.load(std::memory_order_relaxed); }
    [[nodiscard]] uint32_t Take() noexcept { return mMask.exchange(0U, std::memory_order_relaxed); }

    [[nodiscard]] static bool Has(uint32_t mask, int button) noexcept {
        return button >= 0 && button <= kRightTrigger &&
               (mask & (uint32_t{1} << static_cast<unsigned>(button))) != 0U;
    }

  private:
    [[nodiscard]] bool Counts(int32_t instanceId) const noexcept {
        const int32_t selected = mInstance.load(std::memory_order_relaxed);
        return selected >= 0 && instanceId == selected;
    }

    std::atomic<uint32_t> mMask{0U};
    std::atomic<int32_t> mInstance{-1};
    std::atomic<int16_t> mTriggerThreshold{0};
};

} // namespace Oot3dNativeGame
