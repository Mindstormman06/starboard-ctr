#pragma once
// Which queued shader compile the console's one compile thread takes next
// (gfx_deko3d_shaders.cpp, config/shader_compile_order, backlog B50). Pure, so
// the host tests check it (sm3dl_deko3d_backend_tests).
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <unordered_map>

namespace Fast::Deko3d {

// config/shader_compile_vertex: what a draw does while its vertex stage is
// compiled on the console (B50).
//   Block (no file, the default): the picture waits for the compile.
//   Skip ("skip"): the draw is skipped until the stage is ready.
//   Wait ("wait" or "wait N"): the picture waits at most N ms per frame for
//     vertex compiles in all (default 8); a draw whose stage is still
//     compiling after that is skipped, and its compile stays first in line.
enum class VertexCompileMode : uint8_t { Block, Skip, Wait };

struct VertexCompilePolicy {
    VertexCompileMode Mode = VertexCompileMode::Block;
    uint32_t WaitBudgetMs = 0; // Wait only
};

inline constexpr uint32_t kDefaultVertexWaitBudgetMs = 8U;
inline constexpr uint32_t kMaxVertexWaitBudgetMs = 100U;
// No time limit on a blocking lookup.
inline constexpr uint64_t kUnlimitedWaitNs = std::numeric_limits<uint64_t>::max();

[[nodiscard]] constexpr VertexCompilePolicy ParseVertexCompilePolicy(std::string_view line) noexcept {
    const auto isBlank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!line.empty() && isBlank(line.front())) line.remove_prefix(1U);
    while (!line.empty() && isBlank(line.back())) line.remove_suffix(1U);
    if (line == "skip") return {VertexCompileMode::Skip, 0U};
    if (line.substr(0U, 4U) != "wait") return {};
    line.remove_prefix(4U);
    while (!line.empty() && (isBlank(line.front()) || line.front() == '=' || line.front() == ':')) {
        line.remove_prefix(1U);
    }
    if (line.empty()) return {VertexCompileMode::Wait, kDefaultVertexWaitBudgetMs};
    uint32_t ms = 0U;
    for (const char c : line) {
        if (c < '0' || c > '9') return {VertexCompileMode::Wait, kDefaultVertexWaitBudgetMs};
        ms = ms * 10U + static_cast<uint32_t>(c - '0');
        if (ms > kMaxVertexWaitBudgetMs) {
            ms = kMaxVertexWaitBudgetMs;
            break;
        }
    }
    return {VertexCompileMode::Wait, ms == 0U ? 1U : ms};
}

// How a vertex lookup of this frame may wait: Block -> without limit; Skip ->
// not at all (0); Wait -> what is left of the frame's budget after
// spentThisFrameNs (0 when it is used up).
[[nodiscard]] constexpr uint64_t VertexWaitAllowanceNs(const VertexCompilePolicy& policy,
                                                      uint64_t spentThisFrameNs) noexcept {
    switch (policy.Mode) {
    case VertexCompileMode::Block:
        return kUnlimitedWaitNs;
    case VertexCompileMode::Skip:
        return 0U;
    case VertexCompileMode::Wait:
        break;
    }
    const uint64_t budgetNs = static_cast<uint64_t>(policy.WaitBudgetMs) * 1000000ULL;
    return spentThisFrameNs >= budgetNs ? 0U : budgetNs - spentThisFrameNs;
}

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
