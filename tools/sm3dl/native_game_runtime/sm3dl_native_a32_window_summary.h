#pragma once

// Runtime summary of the A32 window: the runtime.json document written at the end of a run.

#include "sm3dl_native_a32_window_shared.h"
#include "sm3dl_native_a32_window_stats.h"

namespace Sm3dlA32Window {

// The window state the summary reads, by reference.
struct NativeA32WindowSummaryInputs {
    const Sm3dlNativeGameLaunch &launch;
    std::shared_ptr<Sm3dlNativeGame::NativeControlConfigRuntime> &controlConfigRuntime;
    Sm3dlNativeGame::TopScreenUiConfig &activeTopScreenConfig;
    std::optional<Sm3dlNativeGame::NativeScenarioBootstrap> &scenarioBootstrap;
    Sm3dlNativeGame::NativeHdFontRuntime &hdFonts;
    bool &hdFontsLoaded;
    const std::filesystem::path &quickStatePath;
    Sm3dlNativeGame::NativeA32CtrHostServices &hostServices;
    Sm3dlNativeGame::NativeFrameRatePolicy &frameRatePolicy;
    Sm3dlNativeGame::NativeA32SceneViewProbe &sceneViewProbe;
    Sm3dlNativeGame::NativeA32PlayerTimingProbe &playerTimingProbe;
    Sm3dlNativeGame::NativeTemporalEventLedger &temporalEventLedger;
    Sm3dlNativeGame::NativeA32PlayerTemporalBridge &playerTemporalBridge;
    NativeWidescreenProjectionState &widescreenProjection;
    const bool &enableCompiledFunctions;
    const bool &wholeAotAvailable;
    const bool &enableWholeAot;
    const bool &enableManualCompiledFunctions;
    Sm3dlNativeGame::NativeA32Process &process;
    Sm3dlNativeGame::Sm3dlNativeUiLifecycleBridge &uiLifecycleBridge;
    NativeCandidateDispatchState &nativeCandidateDispatch;
    Sm3dlNativeGame::Sm3dlNativePicaSubmissionQueue &submissionQueue;
    Args &hostArgs;
    Fast::Fast3dWindow &window;
    Fast::GfxRenderingAPI &api;
    Sm3dlNativeGame::Sm3dlNativeA32UiTextureProvider &nativeUiTextureProvider;
    Sm3dlNativeGame::TopScreenOcarinaTextRuntime &ocarinaText;
    sm3dl::ui::N64UiFast3dRenderer &n64UiRenderer;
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
    const Sm3dlNativeGame::TopScreenTextureOverridePack * &topScreenTextureOverridePackPointer;
    std::optional<Sm3dlNativeGame::TopScreenTextureOverrideRuntime> &topScreenTextureOverrideRuntime;
    Sm3dlNativeGame::NativePreparationScreen &preparationScreen;
    std::array<std::vector<sm3dl::ui::UiPrimitive>, sm3dl::ui::kUiSubsystemCount> &lastTopScreenPrimitivesBySubsystem;
    Sm3dlNativeGame::Sm3dlPicaPresentationScheduler &picaPresentationScheduler;
    const bool &parallelPresentation;
};

// Writes launch.Host.OutputPath when it is set.
void WriteNativeA32WindowRuntimeSummary(const NativeA32WindowSummaryInputs &in);

} // namespace Sm3dlA32Window
