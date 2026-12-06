#pragma once

// Runtime summary of the A32 window: the runtime.json document written at the end of a run.

#include "sm3dl_native_a32_window_shared.h"
#include "sm3dl_native_a32_window_stats.h"

namespace Sm3dlA32Window {

// The window state the summary reads, by reference.
struct NativeA32WindowSummaryInputs {
    const Sm3dlNativeGameLaunch &launch;
    std::shared_ptr<Sm3dlNativeGame::NativeControlConfigRuntime> &controlConfigRuntime;
    std::optional<Sm3dlNativeGame::NativeScenarioBootstrap> &scenarioBootstrap;
    const std::filesystem::path &quickStatePath;
    Sm3dlNativeGame::NativeA32CtrHostServices &hostServices;
    Sm3dlNativeGame::NativeFrameRatePolicy &frameRatePolicy;
    Sm3dlNativeGame::NativeA32SceneViewProbe &sceneViewProbe;
    Sm3dlNativeGame::NativeA32PlayerTimingProbe &playerTimingProbe;
    Sm3dlNativeGame::NativeTemporalEventLedger &temporalEventLedger;
    NativeWidescreenProjectionState &widescreenProjection;
    const bool &enableCompiledFunctions;
    const bool &wholeAotAvailable;
    const bool &enableWholeAot;
    const bool &enableManualCompiledFunctions;
    Sm3dlNativeGame::NativeA32Process &process;
    NativeCandidateDispatchState &nativeCandidateDispatch;
    Sm3dlNativeGame::Sm3dlNativePicaSubmissionQueue &submissionQueue;
    Args &hostArgs;
    Fast::Fast3dWindow &window;
    Fast::GfxRenderingAPI &api;
    const Sm3dlNativeGame::NativeA32InputTimeline &inputTimeline;
    NativeFramePhaseTiming &phaseTiming;
    Sm3dlNativeGame::NativeA32InputDiagnostics &inputDiagnostics;
    NativeInputConsumerDiagnostics &inputConsumerDiagnostics;
    NativeControlPollingState &nativeControlPollingState;
    Sm3dlNativeGame::Sm3dlPicaVulkanShaderSourceCache &shaderSourceCache;
    std::shared_ptr<Ship::AudioPlayer> &audioPlayer;
    Sm3dlNativeGame::NativeA32ProcessRunResult &processResult;
    uint32_t &frameCount;
    uint32_t &runFrameCount;
    uint64_t &presentationFrameCount;
    uint64_t &nextVblankTick;
    uint64_t &lateVblankDeadlineCount;
    uint64_t &maximumVblankDeadlineOvershootTicks;
    NativeA32SavestateStats &savestateStats;
    Sm3dlNativeGame::NativePresentationScheduler &presentationScheduler;
    Sm3dlNativeGame::NativeVisualSampleCadence &visualSampleCadence;
    uint64_t &visualContinuityEpoch;
    NativeA32PicaSubmissionStats &picaStats;
    NativeA32VisualStats &visualStats;
    Sm3dlNativeGame::Sm3dlPicaVisualInterpolationTiming &visualInterpolationTiming;
    uint64_t &vblankCount;
    NativeA32DspMixStats &dspStats;
    nlohmann::json &displayTransferEvents;
    nlohmann::json &drawEvents;
    nlohmann::json &visualTransitionEvents;
    WindowDemoTimingState &timing;
    Fast::Renderer3ds::PicaFrameCompositionPolicy &frameCompositionPolicy;
    Sm3dlNativeGame::NativeRealtimeRefreshPacer &realtimePacer;
    bool &visualInterpolationEnabled;
    NativeAudioOutputDiagnostics &audioOutputDiagnostics;
    Sm3dlNativeGame::NativePcmContinuityDiagnostics &pcmContinuityDiagnostics;
    std::vector<int16_t> &pcmDumpSamples;
    FramebufferScreenshotState &screenshotState;
    uint64_t &publishedSceneViewCount;
    std::optional<uint32_t> &automatedStateSavedAtRunFrame;
    std::optional<uint32_t> &automatedStateSavedAtGuestFrame;
    NativeA32BenchmarkWindow &benchmark;
    std::unique_ptr<Fast::Renderer::FrameTimeDistribution> &benchmarkFrameTimes;
    const bool &cpuProbeRequested;
    CpuProbe::Totals &benchmarkCpuPhases;
    Sm3dlNativeGame::Sm3dlNativePicaCompositionTracker &picaCompositionTracker;
    Sm3dlNativeGame::NativePreparationScreen &preparationScreen;
    Sm3dlNativeGame::Sm3dlPicaPresentationScheduler &picaPresentationScheduler;
    const bool &parallelPresentation;
};

// Writes launch.Host.OutputPath when it is set.
void WriteNativeA32WindowRuntimeSummary(const NativeA32WindowSummaryInputs &in);

} // namespace Sm3dlA32Window
