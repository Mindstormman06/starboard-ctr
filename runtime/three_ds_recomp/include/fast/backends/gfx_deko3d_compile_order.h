#pragma once
// Which queued shader compile the console's one compile thread takes next
// (gfx_deko3d_shaders.cpp, config/shader_compile_order, backlog B50). Pure, so
// the host tests check it (sm3dl_deko3d_backend_tests).
#include "fast/backends/gfx_deko3d_shader_pack.h"

#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace Fast::Deko3d {

// jobs: a sequence in arrival order (a blocking request is put at the front)
// whose elements have .Key (uint64_t), .Blocking (bool), and .Stage
// (ShaderStage). Returns the job to take:
//   1. A blocking request first (a lookup waits for it).
//   2. Else, with vertexFirst (config/shader_compile_vertex=skip), any pending
//      vertex stage before any fragment stage regardless of awaited counts.
//   3. Within that tier, with mostAwaited, the one the most skipped draws have
//      asked for (awaited: key -> count; the earliest on a tie, and the first
//      when no count is known); else the earliest in that tier.
template <typename Jobs>
typename Jobs::iterator PickCompileJob(Jobs& jobs, const std::unordered_map<uint64_t, uint32_t>& awaited,
                                       bool mostAwaited, bool vertexFirst = false) {
    if (jobs.empty()) return jobs.end();
    auto pick = jobs.begin();
    if (pick->Blocking) return pick;
    if (!mostAwaited && !vertexFirst) return pick;
    bool pickIsVertex = vertexFirst && pick->Stage == ShaderStage::Vertex;
    uint32_t best = 0U;
    if (mostAwaited) {
        const auto found = awaited.find(pick->Key);
        best = found != awaited.end() ? found->second : 0U;
    }
    for (auto it = std::next(pick); it != jobs.end(); ++it) {
        if (it->Blocking) return it;
        const bool isVertex = vertexFirst && it->Stage == ShaderStage::Vertex;
        if (pickIsVertex && !isVertex) continue;
        uint32_t count = 0U;
        if (mostAwaited) {
            const auto found = awaited.find(it->Key);
            count = found != awaited.end() ? found->second : 0U;
        }
        if ((isVertex && !pickIsVertex) || (mostAwaited && count > best)) {
            pick = it;
            pickIsVertex = isVertex;
            best = count;
        }
    }
    return pick;
}

} // namespace Fast::Deko3d
