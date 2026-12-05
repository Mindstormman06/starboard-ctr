#pragma once

// Load boost: the spare time of a guest refresh goes to the guest's
// low-priority threads.
//
// The frame loop runs the guest until its foreground threads wait (the main
// thread waits for the next vertical blank) and resumes it once per GX
// completion. A thread of lower priority than the main thread that is still
// ready then gets one small slice (10,000 blocks, NativeA32Process::
// DispatchBlockBudget) per resume, a handful per refresh. In Super Mario 3D
// Land no such thread is ready on the map or in a level, and during a level
// load two are (the loader threads) at every refresh: the load was limited by
// those slices, not by the processor (World 1-1: 484 refreshes, 8 seconds, on
// a laptop that is idle most of each refresh).
//
// With the boost a refresh that ends with a low-priority thread still ready
// goes on running the guest until the refresh has used its time budget. The
// guest sees a faster loader; its clocks advance per refresh as before.
//
// A thread that never waits (a polling loop) would use the budget of every
// refresh for nothing: after kMaximumBoostedRefreshes refreshes in a row the
// boost stops until a refresh ends with no low-priority thread ready.

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string_view>

namespace Sm3dlNativeGame {

class NativeLoadBoost {
  public:
    // One minute of refreshes: longer than any load with the boost.
    static constexpr uint32_t kMaximumBoostedRefreshes = 3600U;
    // The default budget: a refresh is 16.7 ms and a presented frame is two
    // of them; this leaves a third of each for presenting and sound.
    static constexpr double kDefaultBudgetMilliseconds = 11.0;
    static constexpr double kMaximumBudgetMilliseconds = 15.0;

    // 0: off.
    void SetBudgetMilliseconds(double milliseconds) noexcept {
        if (!(milliseconds > 0.0)) milliseconds = 0.0;
        if (milliseconds > kMaximumBudgetMilliseconds) milliseconds = kMaximumBudgetMilliseconds;
        mBudgetSeconds = milliseconds / 1000.0;
    }
    // Optional smaller budget for refreshes that drew a frame (such as saving
    // on the world map, where the render thread still needs step headroom).
    // Never exceeds BudgetSeconds().
    void SetDrawBudgetMilliseconds(double milliseconds) noexcept {
        if (!(milliseconds > 0.0)) milliseconds = 0.0;
        if (milliseconds > kMaximumBudgetMilliseconds) milliseconds = kMaximumBudgetMilliseconds;
        mDrawBudgetSeconds = milliseconds / 1000.0;
        mHasDrawBudget = true;
    }
    void ClearDrawBudget() noexcept {
        mDrawBudgetSeconds = 0.0;
        mHasDrawBudget = false;
    }
    [[nodiscard]] double BudgetSeconds() const noexcept { return mBudgetSeconds; }
    [[nodiscard]] bool HasDrawBudget() const noexcept { return mHasDrawBudget; }
    [[nodiscard]] double DrawBudgetSeconds() const noexcept {
        return mHasDrawBudget ? std::min(mDrawBudgetSeconds, mBudgetSeconds) : mBudgetSeconds;
    }
    [[nodiscard]] bool Enabled() const noexcept { return mBudgetSeconds > 0.0; }

    // The refresh may give a low-priority thread another slice:
    // lowPriorityReady = the guest came back with only such threads ready,
    // elapsedSeconds = time used by this host frame's guest pass so far,
    // catchingUp = this host frame is already running more than one refresh
    //   (never burn extra time on background threads during catch-up),
    // hadDraws = this refresh already submitted native PICA draws.
    [[nodiscard]] bool Allows(bool lowPriorityReady, double elapsedSeconds,
                              bool catchingUp = false,
                              bool hadDraws = false) const noexcept {
        const double limit = hadDraws ? DrawBudgetSeconds() : mBudgetSeconds;
        return Enabled() && lowPriorityReady && !mSuspended && !catchingUp && elapsedSeconds < limit;
    }

    // Once at the end of every refresh. boosted: Allows was true at least
    // once in it; lowPriorityReady: such a thread is still ready.
    void FinishRefresh(bool boosted, bool lowPriorityReady) noexcept {
        if (!lowPriorityReady) {
            mBoostedInARow = 0;
            mSuspended = false;
            return;
        }
        if (!boosted) return;
        ++mTotalBoostedRefreshes;
        if (++mBoostedInARow >= kMaximumBoostedRefreshes) mSuspended = true;
    }

    [[nodiscard]] bool Suspended() const noexcept { return mSuspended; }
    [[nodiscard]] uint64_t TotalBoostedRefreshes() const noexcept { return mTotalBoostedRefreshes; }

  private:
    double mBudgetSeconds = 0.0;
    double mDrawBudgetSeconds = 0.0;
    uint32_t mBoostedInARow = 0;
    uint64_t mTotalBoostedRefreshes = 0;
    bool mHasDrawBudget = false;
    bool mSuspended = false;
};

// The budget in a config file or an environment variable: a number of
// milliseconds ("0" = off). Anything that is not a number gives fallback.
[[nodiscard]] inline double ParseLoadBoostMilliseconds(std::string_view text, double fallback) noexcept {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.remove_suffix(1);
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    if (text.empty()) return fallback;
    unsigned whole = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), whole);
    if (error != std::errc{} || end != text.data() + text.size()) return fallback;
    return static_cast<double>(whole);
}

} // namespace Sm3dlNativeGame
