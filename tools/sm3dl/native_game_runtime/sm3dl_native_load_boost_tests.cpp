#include "sm3dl_native_load_boost.h"

#include <cstdlib>
#include <iostream>

namespace {

using Sm3dlNativeGame::NativeLoadBoost;
using Sm3dlNativeGame::ParseLoadBoostMilliseconds;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "sm3dl_native_load_boost_tests: " << message << '\n';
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

    // Catch-up passes never steal time for background threads.
    Require(!boost.Allows(true, 0.0, /*catchingUp=*/true, /*hadDraws=*/false),
            "a catch-up pass was boosted");
    Require(!boost.Allows(true, 0.0, /*catchingUp=*/true, /*hadDraws=*/true),
            "a catch-up pass with draws was boosted");

    // Draw-refresh budget defaults to BudgetSeconds() until explicitly set.
    Require(!boost.HasDrawBudget() && boost.DrawBudgetSeconds() == boost.BudgetSeconds(),
            "draw budget did not default to the overall budget");
    Require(boost.Allows(true, 0.010, false, true),
            "draw refresh inside default budget was blocked");

    // Explicit draw budget caps only refreshes with native draws, and never
    // exceeds the overall budget.
    boost.SetDrawBudgetMilliseconds(3.0);
    Require(boost.HasDrawBudget() && boost.DrawBudgetSeconds() == 0.003,
            "draw budget was not stored");
    Require(boost.Allows(true, 0.002, false, true),
            "draw refresh inside draw budget was blocked");
    Require(!boost.Allows(true, 0.003, false, true),
            "draw refresh at draw budget was boosted");
    Require(boost.Allows(true, 0.010, false, false),
            "non-draw refresh was capped by draw budget");
    boost.SetDrawBudgetMilliseconds(0.0);
    Require(!boost.Allows(true, 0.0, false, true),
            "zero draw budget still boosted a draw refresh");
    Require(boost.Allows(true, 0.005, false, false),
            "zero draw budget disabled non-draw refreshes");
    boost.SetDrawBudgetMilliseconds(14.0);
    Require(boost.DrawBudgetSeconds() == boost.BudgetSeconds(),
            "draw budget exceeded overall budget");
    boost.SetBudgetMilliseconds(0.0);
    Require(boost.DrawBudgetSeconds() == 0.0 && !boost.Allows(true, 0.0, false, true),
            "draw budget stayed active when load boost was off");
    boost.SetBudgetMilliseconds(11.0);
    boost.ClearDrawBudget();
    Require(!boost.HasDrawBudget() && boost.DrawBudgetSeconds() == boost.BudgetSeconds(),
            "ClearDrawBudget did not restore default");

    // Config text.
    Require(ParseLoadBoostMilliseconds("0", 11.0) == 0.0, "\"0\" does not turn the boost off");
    Require(ParseLoadBoostMilliseconds("8\n", 11.0) == 8.0 && ParseLoadBoostMilliseconds(" 14 ", 11.0) == 14.0,
            "a number of milliseconds is not read");
    Require(ParseLoadBoostMilliseconds("", 11.0) == 11.0 && ParseLoadBoostMilliseconds("on", 11.0) == 11.0 &&
                ParseLoadBoostMilliseconds("8ms", 11.0) == 11.0,
            "text that is not a number does not give the default");
    Require(ParseLoadBoostMilliseconds("0", -1.0) == 0.0 && ParseLoadBoostMilliseconds("3\n", -1.0) == 3.0 &&
                ParseLoadBoostMilliseconds("bad", -1.0) == -1.0,
            "optional config sentinel parsing failed");
    std::cout << "sm3dl_native_load_boost_tests: ok\n";
    return 0;
}
