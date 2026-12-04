#include "oot3d_native_load_boost.h"

#include <cstdlib>
#include <iostream>

namespace {

using Oot3dNativeGame::NativeLoadBoost;
using Oot3dNativeGame::ParseLoadBoostMilliseconds;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "oot3d_native_load_boost_tests: " << message << '\n';
        std::exit(1);
    }
}

} // namespace

int main() {
    // Off until a budget is set; a budget is clamped.
    NativeLoadBoost boost;
    Require(!boost.Enabled() && !boost.Allows(true, 0.0), "the boost is on without a budget");
    boost.SetBudgetMilliseconds(-3.0);
    Require(!boost.Enabled(), "a negative budget turned the boost on");
    boost.SetBudgetMilliseconds(100.0);
    Require(boost.BudgetSeconds() == NativeLoadBoost::kMaximumBudgetMilliseconds / 1000.0, "the budget is not clamped");
    boost.SetBudgetMilliseconds(11.0);

    // Only with a low-priority thread ready, and only inside the budget.
    Require(boost.Allows(true, 0.002), "a refresh with spare time and a ready loader is not boosted");
    Require(!boost.Allows(false, 0.002), "a refresh without a ready low-priority thread is boosted");
    Require(!boost.Allows(true, 0.011) && !boost.Allows(true, 0.030), "a refresh past its budget is boosted");

    // A load: boosted refreshes in a row, far fewer than the limit.
    for (int refresh = 0; refresh < 400; ++refresh) boost.FinishRefresh(true, true);
    Require(!boost.Suspended() && boost.Allows(true, 0.0) && boost.TotalBoostedRefreshes() == 400U,
            "a load of 400 refreshes suspended the boost");
    boost.FinishRefresh(false, false);

    // A thread that never waits: the boost stops after the limit, stays off
    // while that thread is ready, and comes back once no such thread is.
    for (uint32_t refresh = 0; refresh + 1U < NativeLoadBoost::kMaximumBoostedRefreshes; ++refresh) {
        boost.FinishRefresh(true, true);
    }
    Require(!boost.Suspended(), "the boost stopped before the limit");
    boost.FinishRefresh(true, true);
    Require(boost.Suspended() && !boost.Allows(true, 0.0), "a thread that never waits is boosted for ever");
    boost.FinishRefresh(false, true);
    Require(boost.Suspended(), "the boost came back while the thread was still ready");
    boost.FinishRefresh(false, false);
    Require(!boost.Suspended() && boost.Allows(true, 0.0), "the boost did not come back");
    // A refresh over budget with the loader ready (not boosted) does not
    // count towards the limit and does not reset it.
    for (uint32_t refresh = 0; refresh < 10U; ++refresh) boost.FinishRefresh(true, true);
    for (uint32_t refresh = 0; refresh < NativeLoadBoost::kMaximumBoostedRefreshes; ++refresh) {
        boost.FinishRefresh(false, true);
    }
    Require(!boost.Suspended(), "refreshes that were not boosted counted towards the limit");

    // Config text.
    Require(ParseLoadBoostMilliseconds("0", 11.0) == 0.0, "\"0\" does not turn the boost off");
    Require(ParseLoadBoostMilliseconds("8\n", 11.0) == 8.0 && ParseLoadBoostMilliseconds(" 14 ", 11.0) == 14.0,
            "a number of milliseconds is not read");
    Require(ParseLoadBoostMilliseconds("", 11.0) == 11.0 && ParseLoadBoostMilliseconds("on", 11.0) == 11.0 &&
                ParseLoadBoostMilliseconds("8ms", 11.0) == 11.0,
            "text that is not a number does not give the default");
    std::cout << "oot3d_native_load_boost_tests: ok\n";
    return 0;
}
