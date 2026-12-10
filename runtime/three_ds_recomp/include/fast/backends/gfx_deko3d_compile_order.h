#pragma once
// Which queued shader compile the console's one compile thread takes next
// (gfx_deko3d_shaders.cpp, config/shader_compile_order, backlog B50). Pure, so
// the host tests check it (sm3dl_deko3d_backend_tests).
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace Fast::Deko3d {

namespace Detail {
template <typename Job>
constexpr bool IsPriorityVertexJob(const Job& job) noexcept {
    if constexpr (requires { job.PriorityVertex; }) {
        return job.PriorityVertex;
    } else {
        return false;
    }
}
} // namespace Detail

// jobs: a sequence in arrival order (a blocking request is put at the front)
// whose elements have .Key (uint64_t), .Blocking (bool), and optionally
// .PriorityVertex (bool). Returns the job to take:
//   1. A blocking request first (a lookup waits for it);
//   2. With mostAwaited: any pending vertex stage before fragment stages
//      (few vertex stages unlock dozens of fragment stages), picking the most
//      awaited vertex stage first (earliest on a tie);
//   3. With mostAwaited: the fragment stage the most skipped draws have asked
//      for (earliest on a tie, first when no count is known);
//   4. Without mostAwaited: first in, first out (after blocking requests).
template <typename Jobs>
typename Jobs::iterator PickCompileJob(Jobs& jobs, const std::unordered_map<uint64_t, uint32_t>& awaited,
                                       bool mostAwaited) {
    auto pick = jobs.begin();
    if (pick == jobs.end() || pick->Blocking) return pick;
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        if (it->Blocking) return it;
    }
    if (!mostAwaited) return pick;

    bool haveVertex = false;
    uint32_t best = 0;
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        const bool isVertex = Detail::IsPriorityVertexJob(*it);
        const auto found = awaited.find(it->Key);
        const uint32_t count = found != awaited.end() ? found->second : 0U;
        if (isVertex && !haveVertex) {
            haveVertex = true;
            best = count;
            pick = it;
        } else if (isVertex == haveVertex) {
            if (count > best) {
                best = count;
                pick = it;
            }
        }
    }
    return pick;
}

// B50: Defer FAT32 .dksh disk writes so the compile worker never stalls a
// waiting render thread or delays an incoming shader compile on SD-card I/O.
// Drain one queued write when stopping, when no compile jobs remain, or when
// buffered writes hit maxBufferedWrites (only while nothing is blocking).
[[nodiscard]] constexpr bool ShouldDrainShaderDiskWrite(size_t pendingJobs, size_t pendingWrites,
                                                        uint32_t blockingWaiters, bool hasBlockingJob,
                                                        bool stopWorker,
                                                        size_t maxBufferedWrites = 64U) noexcept {
    if (pendingWrites == 0U) return false;
    if (stopWorker) return true;
    if (blockingWaiters != 0U || hasBlockingJob) return false;
    return pendingJobs == 0U || pendingWrites >= maxBufferedWrites;
}

} // namespace Fast::Deko3d
