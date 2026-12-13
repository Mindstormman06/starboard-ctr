#pragma once

// Per-stage profile of the OpenGL backend's render thread (Switch: Mesa/nouveau).
//
// Turned on only by the file sdmc:/switch/sm3dl/config/gpu_timing (desktop:
// SM3DL_GL_GPU_TIMING). The optional content is N, the GPU sampling rate
// (1 frame every N, default 30). Without the file, each marking point is one
// atomic load and one branch; the GL call counters do not even exist
// (they are hooks installed in the glad pointers only when it is on).
//
// Measures, per host frame (step, interpolated or repeated):
//  - GPU: glQueryCounter(GL_TIMESTAMP) at each stage change in a
//    sampled frame; the result is read frames later with GL_QUERY_RESULT_AVAILABLE
//    (never blocks; with no result in time, the sample is discarded);
//  - render thread CPU per stage (monotonic clock at each change);
//  - GL call counters (draws, clears, FBOs, uploads, synchronizations).
// The report (TakeReport) becomes a "glperf" line in logs/perf.txt.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#include "fast/backends/gl_pica_draw_phases.h"

namespace Fast::GlPerf {

enum class Stage : uint8_t {
    Begin,          // start of the frame up to the first stage
    Clear,          // clears (window, PICA targets, fills)
    PicaTop,        // PICA draws on the top-screen target (displayed sample)
    PicaBottom,     // PICA draws on the bottom-screen target
    PicaOffscreen,  // PICA draws on other targets (shadows, render-to-texture)
    PicaCanonical,  // draws of the canonical (not displayed) execution of a new frame
    Transfer,       // display transfers (blit target -> display image)
    PostAa,         // FXAA/SMAA on an intermediate image
    PostEasu,       // FSR EASU on an intermediate image
    Scanout,        // last pass on the window (RCAS, direct EASU/FXAA, or copy)
    Ui,             // integrated UI (HUD/TopScreen menus)
    Present,        // EndFrame until after the swap
    // CPU only (they do not change the GPU stage):
    Other,          // render thread commands outside the stages above
    Pacing,         // pacer wait before the swap
    Idle,           // render thread with no command
    Count
};
inline constexpr size_t kStageCount = static_cast<size_t>(Stage::Count);
inline constexpr size_t kGpuStageCount = static_cast<size_t>(Stage::Other);

namespace detail {
// Header-only switch: code outside the renderer library (render command
// stream, UI renderer, their standalone tests) only reads these, so it needs
// no link dependency; Init() fills the table when the profiler is on.
struct Hooks {
    void (*Mark)(Stage) = nullptr;
    void (*MarkPicaDraw)(uint32_t, uint32_t) = nullptr;
    void (*CountPica)(uint32_t) = nullptr;
    void (*FrameBegin)() = nullptr;
    void (*FrameEnd)() = nullptr;
    void (*SampleBegin)(bool, bool) = nullptr;
    void (*SampleEnd)() = nullptr;
    Stage (*Current)() = nullptr;
};
inline Hooks gHooks{};
inline std::atomic<bool> gEnabled{false};
// Last closed frame (FrameEnd): most expensive stage on the render thread CPU
// (without pacing/idle) << 24 | microseconds (up to 2^24-1). ~0: none.
inline std::atomic<uint32_t> gLastFrameTop{0xFFFFFFFFU};
} // namespace detail

inline bool Enabled() {
    return detail::gEnabled.load(std::memory_order_acquire);
}

// Most expensive stage (CPU) of the last closed frame, for logs/spikes.txt;
// false with the profile off or before the first frame.
inline bool LastFrameTopStage(uint8_t* stage, float* milliseconds) {
    if (!Enabled()) return false;
    const uint32_t packed = detail::gLastFrameTop.load(std::memory_order_relaxed);
    if (packed == 0xFFFFFFFFU) return false;
    *stage = static_cast<uint8_t>(packed >> 24U);
    *milliseconds = static_cast<float>(packed & 0xFFFFFFU) / 1000.0F;
    return true;
}

// Reads the configuration once (current GL context). Without the file: nothing.
void Init();

inline void Mark(Stage stage) {
    if (Enabled()) detail::gHooks.Mark(stage);
}
inline void MarkPicaDraw(uint32_t framebufferWidth, uint32_t framebufferHeight) {
    if (Enabled()) detail::gHooks.MarkPicaDraw(framebufferWidth, framebufferHeight);
}
// Counters of the PICA path (bits PicaGlGpuLean::CountBit): draws with
// discard / gl_FragDepth / image, with blend, with logic op COPY and identity blend
// turned off, skipped draws with no effect, depth+stencil clears.
inline void CountPica(uint32_t bits) {
    if (bits != 0U && Enabled()) detail::gHooks.CountPica(bits);
}
inline void FrameBegin() {
    if (Enabled()) detail::gHooks.FrameBegin();
}
inline void FrameEnd() {
    if (Enabled()) detail::gHooks.FrameEnd();
}

// CPU phases of the PICA draw (gl_pica_draw_phases.h); only call with Enabled().
using Phase = PicaDrawPhases::Phase;
using Section = PicaDrawPhases::Section;
using DrawCount = PicaDrawPhases::Count;
inline PicaDrawPhases::Tracker& Phases() {
    return PicaDrawPhases::gTracker;
}
inline void PhaseBegin() {
    if (Enabled()) Phases().Begin(PicaDrawPhases::Ticks());
}
inline void PhaseLap(Phase phase) {
    if (Enabled()) Phases().Lap(phase, PicaDrawPhases::Ticks());
}
inline void PhaseEnd() {
    if (Enabled()) Phases().End(PicaDrawPhases::Ticks());
}
inline void PhaseCount(DrawCount what, uint64_t value = 1U) {
    if (Enabled()) Phases().Add(what, value);
}

// Wall time of a render thread section (glperf step_sec_<name>_ms).
class SectionScope {
public:
    explicit SectionScope(Section section)
        : mArmed(Enabled()), mSection(section) {
        if (mArmed) mStart = PicaDrawPhases::Ticks();
    }
    ~SectionScope() {
        if (mArmed) {
            const uint64_t now = PicaDrawPhases::Ticks();
            if (now > mStart) Phases().AddSection(mSection, now - mStart);
        }
    }
    SectionScope(const SectionScope&) = delete;
    SectionScope& operator=(const SectionScope&) = delete;

private:
    bool mArmed;
    Section mSection;
    uint64_t mStart = 0U;
};

// Nested stage: returns to the previous stage at the end of the scope.
class Scope {
public:
    explicit Scope(Stage stage) : mArmed(Enabled()) {
        if (mArmed) {
            mPrevious = detail::gHooks.Current();
            detail::gHooks.Mark(stage);
        }
    }
    ~Scope() {
        if (mArmed) detail::gHooks.Mark(mPrevious);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    bool mArmed;
    Stage mPrevious = Stage::Other;
};

// A render thread command: Other while it runs, Idle after.
class CommandScope {
public:
    CommandScope() : mArmed(Enabled()) {
        if (mArmed) detail::gHooks.Mark(Stage::Other);
    }
    ~CommandScope() {
        if (mArmed) detail::gHooks.Mark(Stage::Idle);
    }
    CommandScope(const CommandScope&) = delete;
    CommandScope& operator=(const CommandScope&) = delete;

private:
    bool mArmed;
};

// Execution of a visual sample. authoritative = new game frame
// (native/current execution); present = displayed sample. The draws of an
// execution that is not displayed count as PicaCanonical; the host frame that
// executes a new frame is "step", the one that only displays a repeated sample
// (interpolated between two frames already seen) is "interp", the rest is "hold".
class SampleScope {
public:
    SampleScope(bool authoritative, bool present) : mArmed(Enabled()) {
        if (mArmed) detail::gHooks.SampleBegin(authoritative, present);
    }
    ~SampleScope() {
        if (mArmed) detail::gHooks.SampleEnd();
    }
    SampleScope(const SampleScope&) = delete;
    SampleScope& operator=(const SampleScope&) = delete;

private:
    bool mArmed;
};

// "glperf ..." line (without '\n') with per-frame averages since the last
// report; empty when off. Callable from another thread.
std::string TakeReport(uint64_t hostFrames);

} // namespace Fast::GlPerf
