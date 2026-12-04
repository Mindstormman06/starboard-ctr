#pragma once

// Input delay as the program can see it (docs/MARATHON_PLAN.md, section 7):
// from the controller read of a pass to the swap of the first picture that
// shows anything of the game step that pass ran ("first") and of the picture
// that shows that step in full ("full").
//
// With 60 pictures per second (pair presents) a pass that runs step n shows
// step n-1 as the step picture (the in-between pictures need both ends) and,
// one display period later, the picture half way from n-1 to n: that is the
// first picture with anything of n. Step n is shown in full by the step
// picture of the next pass. In the 30 pictures per second mode the step
// picture is step n itself: first and full are the same swap.
//
// The render thread records, the frame loop reads per perf window
// (logs/perf.txt: lag_first_ms, lag_first_max_ms, lag_full_ms,
// lag_full_max_ms; medians and worst of the window).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Oot3dNativeGame {

class InputLatencyRecorder {
  public:
    using Clock = std::chrono::steady_clock;

    // Render thread, after the swap of a step picture. `pollTime` is the
    // controller read of the pass this picture belongs to; `paired`: an
    // in-between picture of this pass follows.
    void StepPresented(Clock::time_point pollTime, bool paired, Clock::time_point swapped) {
        std::lock_guard lock(mMutex);
        if (paired) {
            if (mPendingFull) Add(mFull, swapped - mPendingPoll);
            mPendingPoll = pollTime;
            mPendingFull = true;
        } else {
            // 30 pictures per second: this picture is the step itself.
            mPendingFull = false;
            Add(mFirst, swapped - pollTime);
            Add(mFull, swapped - pollTime);
        }
    }
    // Render thread, after the swap of the in-between picture of a pair.
    void InBetweenPresented(Clock::time_point pollTime, Clock::time_point swapped) {
        std::lock_guard lock(mMutex);
        Add(mFirst, swapped - pollTime);
    }
    // Half lead (config/fps60_lead = h): the in-between slot shows the
    // pass's step in full.
    void FullPresented(Clock::time_point pollTime, Clock::time_point swapped) {
        std::lock_guard lock(mMutex);
        mPendingFull = false;
        Add(mFull, swapped - pollTime);
    }

    struct Summary {
        double FirstMedianMs = 0.0;
        double FirstMaxMs = 0.0;
        double FullMedianMs = 0.0;
        double FullMaxMs = 0.0;
        size_t Samples = 0;
    };
    // Frame loop: the window's figures; the samples are cleared.
    Summary Take() {
        std::vector<double> first;
        std::vector<double> full;
        {
            std::lock_guard lock(mMutex);
            first.swap(mFirst);
            full.swap(mFull);
        }
        Summary summary;
        summary.Samples = full.size();
        const auto median = [](std::vector<double>& values) {
            if (values.empty()) return 0.0;
            std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2U),
                             values.end());
            return values[values.size() / 2U];
        };
        const auto maximum = [](const std::vector<double>& values) {
            return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
        };
        summary.FirstMaxMs = maximum(first);
        summary.FullMaxMs = maximum(full);
        summary.FirstMedianMs = median(first);
        summary.FullMedianMs = median(full);
        return summary;
    }

  private:
    static void Add(std::vector<double>& values, Clock::duration duration) {
        if (values.size() < 4096U) {
            values.push_back(std::chrono::duration<double, std::milli>(duration).count());
        }
    }

    std::mutex mMutex;
    std::vector<double> mFirst;
    std::vector<double> mFull;
    Clock::time_point mPendingPoll{};
    bool mPendingFull = false;
};

} // namespace Oot3dNativeGame
