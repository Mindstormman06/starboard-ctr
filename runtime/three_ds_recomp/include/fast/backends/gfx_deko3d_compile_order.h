#pragma once
// Which queued shader compile the console's one compile thread takes next
// (gfx_deko3d_shaders.cpp, config/shader_compile_order, backlog B50). Pure, so
// the host tests check it (sm3dl_deko3d_backend_tests).
#include <cstdint>
#include <unordered_map>

namespace Fast::Deko3d {

// jobs: a sequence in arrival order (a blocking request is put at the front)
// whose elements have .Key (uint64_t) and .Blocking (bool). Returns the job to
// take: a blocking one first (a lookup waits for it); else, with mostAwaited,
// the one the most skipped draws have asked for (awaited: key -> count; the
// earliest on a tie, and the first when no count is known); else the first.
template <typename Jobs>
typename Jobs::iterator PickCompileJob(Jobs& jobs, const std::unordered_map<uint64_t, uint32_t>& awaited,
                                       bool mostAwaited) {
    auto pick = jobs.begin();
    if (!mostAwaited || pick == jobs.end() || pick->Blocking) return pick;
    uint32_t best = 0;
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        if (it->Blocking) return it;
        const auto found = awaited.find(it->Key);
        const uint32_t count = found != awaited.end() ? found->second : 0U;
        if (count > best) {
            best = count;
            pick = it;
        }
    }
    return pick;
}

} // namespace Fast::Deko3d
