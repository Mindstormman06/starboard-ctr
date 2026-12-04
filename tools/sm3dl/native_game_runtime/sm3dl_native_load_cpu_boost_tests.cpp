#include "oot3d_native_load_cpu_boost.h"

#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "oot3d_native_load_cpu_boost_tests: %s\n", message);
        std::exit(1);
    }
}

} // namespace

int main() {
    using Oot3dNativeGame::NativeLoadCpuBoost;
    NativeLoadCpuBoost boost;
    for (int refresh = 0; refresh < 100; ++refresh) {
        Require(!boost.Observe(true), "off: fast load was asked for");
    }
    boost.SetEnabled(true);
    // A few loading refreshes in a row (a short hitch) do not switch it on.
    for (uint32_t refresh = 0; refresh + 1U < NativeLoadCpuBoost::kOnAfterRefreshes; ++refresh) {
        Require(!boost.Observe(true), "fast load asked for before the run was long enough");
    }
    Require(boost.Observe(true), "fast load not asked for after a run of loading refreshes");
    Require(boost.Observe(true) && boost.Wanted(), "fast load dropped during the load");
    // The first refresh without loading ends it at once.
    Require(!boost.Observe(false) && !boost.Wanted(), "fast load kept after the load");
    for (uint32_t refresh = 0; refresh + 1U < NativeLoadCpuBoost::kOnAfterRefreshes; ++refresh) {
        Require(!boost.Observe(true), "the run was not started again after the load");
    }
    Require(boost.Observe(true), "second load: fast load not asked for");
    // A run that never ends: off after the limit, and it stays off.
    for (uint32_t refresh = 0; refresh < 2U * NativeLoadCpuBoost::kMaximumRefreshes; ++refresh) {
        boost.Observe(true);
    }
    Require(!boost.Wanted() && !boost.Observe(true), "fast load kept past the limit");
    Require(!boost.Observe(false), "wanted without loading");
    for (uint32_t refresh = 0; refresh < NativeLoadCpuBoost::kOnAfterRefreshes; ++refresh) {
        boost.Observe(true);
    }
    Require(boost.Wanted(), "a new load after the limit does not get fast load");
    boost.SetEnabled(false);
    Require(!boost.Wanted() && !boost.Observe(true), "turned off: still wanted");
    std::puts("oot3d_native_load_cpu_boost_tests: ok");
    return 0;
}
