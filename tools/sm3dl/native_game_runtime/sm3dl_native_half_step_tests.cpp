#include "oot3d_native_half_step.h"

#include <cstdlib>
#include <iostream>

namespace {

using Oot3dNativeGame::NativeHalfStepPresents;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "oot3d_native_half_step_tests: " << message << '\n';
        std::exit(1);
    }
}

} // namespace

int main() {
    // Off: nothing is ever paused, whatever the refreshes cost.
    NativeHalfStepPresents off;
    for (int index = 0; index < 20; ++index) off.ObserveRefresh(0.040);
    Require(!off.Active() && !off.PauseAfterSeconds().has_value(), "the mode acts without being enabled");

    // A game that keeps up (26 ms of work per step): never paused.
    NativeHalfStepPresents presents;
    presents.SetEnabled(true);
    for (int index = 0; index < 50; ++index) {
        presents.ObserveRefresh(0.026);   // the refresh with the step's work
        presents.ObserveRefresh(0.0004);  // the refresh after it
    }
    Require(!presents.Active() && !presents.PauseAfterSeconds().has_value(), "a game that keeps up is paused");

    // 37 ms per step: on after a few steps, paused at about half the step.
    for (int index = 0; index < 12; ++index) {
        presents.ObserveRefresh(0.037);
        presents.ObserveRefresh(0.0004);
    }
    Require(presents.Active(), "a game at 37 ms per step is not paused");
    const auto pause = presents.PauseAfterSeconds();
    Require(pause.has_value() && *pause > 0.016 && *pause < 0.020, "the pause is not at about half the step");
    // The light refresh of each step does not move the estimate.
    Require(presents.HeavyRefreshSeconds() > 0.035, "light refreshes pulled the estimate down");

    // Hysteresis: 29 ms keeps it on, 25 ms turns it off, 29 ms keeps it off.
    for (int index = 0; index < 30; ++index) presents.ObserveRefresh(0.029);
    Require(presents.Active(), "the mode turned off inside the hysteresis band");
    for (int index = 0; index < 30; ++index) presents.ObserveRefresh(0.025);
    Require(!presents.Active(), "the mode stayed on for a game that keeps up again");
    for (int index = 0; index < 30; ++index) presents.ObserveRefresh(0.029);
    Require(!presents.Active(), "the mode turned on inside the hysteresis band");

    // A very slow game: the pause is bounded.
    for (int index = 0; index < 30; ++index) presents.ObserveRefresh(0.200);
    Require(presents.Active() && *presents.PauseAfterSeconds() == NativeHalfStepPresents::kMaximumPauseSeconds,
            "the pause of a very slow game is not bounded");
    // Turned off: at once.
    presents.SetEnabled(false);
    Require(!presents.Active() && !presents.PauseAfterSeconds().has_value(), "turning the mode off did not stop it");
    std::cout << "oot3d_native_half_step_tests: ok\n";
    return 0;
}
