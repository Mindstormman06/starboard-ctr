// Native A32 window session: one frame of the loop and the renderer-side work it schedules.
// First: on the Switch it brings in glad, which must precede any GL header.
#include "ctr_right_eye_skip.h"
#include "sm3dl_native_gpu_frame_timer.h"
#include "sm3dl_native_a32_ctr_host.h"
#include "sm3dl_native_a32_ctr_save_safety.h"
#include "sm3dl_native_a32_window_session.h"
#include "sm3dl_native_deferred_read_stats.h"
#include "sm3dl_native_input_frame_delay.h"
#include "sm3dl_whole_aot_gcov.h"
#include <fstream>
#include <sstream>
#include "fast/renderer3ds/pica_surface_debug.h"
#include "sm3dl_native_room_shadow_shell.h"
#include "sm3dl_switch_threads.h"
#include "sm3dl_switch_clocks.h"
#include "sm3dl_hang_watchdog.h"
#include "sm3dl_heap_bin_check.h"
#include "sm3dl_switch_guard_alloc.h"
#include "sm3dl_fps_counter.h"
#include "sm3dl_native_settings_menu_runtime.h"
#include "fast/backends/pica_ab_cycle.h"
#if defined(__SWITCH__)
#include "fast/sm3dl/debug_menu.h"
#endif
#include "fast/sm3dl/pica_texture_predecode.h"
#include <imgui.h>
#include "fast/backends/gl_frame_profiler.h"
#include "fast/backends/gl_pica_dynamic_scale.h"
#include "fast/backends/gfx_deko3d.h"
#if defined(__SWITCH__)
namespace Fast {
// gfx_opengl.h (its GL headers stay out).
using WindowAcquireHook = void (*)(bool after);
void SetWindowAcquireHook(WindowAcquireHook hook);
} // namespace Fast
#endif
#if defined(__SWITCH__)
#include <malloc.h>
#include <switch.h>
#endif

extern "C" {
// Provided only by a Mesa built with the Horizon shader cache (mesa_switch.h).
unsigned mesa_switch_get_stats(uint64_t* out, unsigned count) __attribute__((weak));
const char* mesa_switch_shader_cache_status(void) __attribute__((weak));
#if defined(__SWITCH__)
// newlib's running totals (mallocr.c: arena = memory taken with sbrk), kept
// up to date by malloc itself: reading them takes no lock, unlike mallinfo(),
// which holds the malloc lock shared with Mesa while it walks every free list.
extern struct mallinfo __malloc_current_mallinfo __attribute__((weak));
extern size_t __malloc_max_sbrked_mem __attribute__((weak));
#endif
}

namespace Sm3dlA32Window {

namespace {

uint64_t HashDiagnosticBytes(std::span<const uint8_t> bytes) noexcept {
  uint64_t hash = 14695981039346656037ULL;
  for (const uint8_t byte : bytes) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }
  return hash;
}

bool IsNativeFrontendOpaqueTargetInitializationDraw(
    const Sm3dlNativeGame::Sm3dlPicaDrawSubmission &draw) {
  const auto &state = draw.State;
  const auto &blend = state.OutputMerger.Blend;
  const auto &depth = state.OutputMerger.Depth;
  const bool hasTexture =
      std::any_of(state.Textures.begin(), state.Textures.end(),
                  [](const auto &texture) { return texture.Enabled; });
  // Native UI targets include rotated/padded storage outside the logical
  // viewport, so framebuffer dimensions cannot establish whether this copy
  // quad initializes the frontend canvas. The replacement blend/depth state
  // identifies that operation; its association with CommonBackground00's
  // target AND viewport is checked by the caller, preserving the scene clear.
  return !hasTexture && state.VertexInput.Indexed &&
         state.VertexInput.VertexCount == 4U &&
         state.OutputMerger.ColorWriteMask == 0x0FU &&
         state.OutputMerger.LogicOperation ==
             Sm3dlNativeGame::Sm3dlPicaLogicOperation::Copy &&
         blend.Enabled &&
         blend.SourceColor == Sm3dlNativeGame::Sm3dlPicaBlendFactor::One &&
         blend.DestinationColor ==
             Sm3dlNativeGame::Sm3dlPicaBlendFactor::Zero &&
         blend.SourceAlpha == Sm3dlNativeGame::Sm3dlPicaBlendFactor::One &&
         blend.DestinationAlpha ==
             Sm3dlNativeGame::Sm3dlPicaBlendFactor::Zero &&
         depth.TestEnabled && depth.WriteEnabled &&
         depth.Compare == Sm3dlNativeGame::Sm3dlPicaCompareFunction::Always;
}

Sm3dlNativeGame::NativeGuestClockDeadlineResolution AdvanceGuestClockTo(
    Sm3dlNativeGame::NativeA32Process &process,
    Sm3dlNativeGame::NativeA32CtrHostServices &hostServices,
    Sm3dlNativeGame::NativeA32ProcessRunResult &processResult,
    uint64_t deadline, uint32_t wholeAotBlockBudget) {
  auto resolution = Sm3dlNativeGame::ResolveNativeGuestClockDeadline(
      hostServices.SystemTicks(), deadline);
  if (resolution.OvershootTicks != 0U) {
    return resolution;
  }
  while (processResult.Kind !=
         Sm3dlNativeGame::NativeA32ProcessRunKind::Terminated) {
    const auto wakeTick = hostServices.NextSleepWakeTick();
    if (!wakeTick.has_value() || *wakeTick > deadline) {
      break;
    }
    const uint64_t currentTick = hostServices.SystemTicks();
    hostServices.AdvanceSystemTicks(
        *wakeTick > currentTick ? *wakeTick - currentTick : 0U);
    processResult = RunUntilGuestWait(process, wholeAotBlockBudget);
    RequireRunnableGuest(processResult);
    resolution = Sm3dlNativeGame::ResolveNativeGuestClockDeadline(
        hostServices.SystemTicks(), deadline);
    if (resolution.OvershootTicks != 0U) {
      return resolution;
    }
  }
  resolution = Sm3dlNativeGame::ResolveNativeGuestClockDeadline(
      hostServices.SystemTicks(), deadline);
  if (resolution.AdvanceTicks != 0U) {
    hostServices.AdvanceSystemTicks(resolution.AdvanceTicks);
  }
  return resolution;
}

// GPU time of the presented frames (render thread only; one session).
Sm3dlNativeGame::NativeGpuFrameTimer &GpuFrameTimer() {
  static Sm3dlNativeGame::NativeGpuFrameTimer timer;
  return timer;
}

// Blocking window acquire inside the render-thread frame (render thread).
Sm3dlNativeGame::NativeRenderWaitClock &RenderWaitClock() {
  static Sm3dlNativeGame::NativeRenderWaitClock clock;
  return clock;
}
// The governor's render-thread cost keeps the acquire wait (pgo5i, the
// default again since pgo5l); config/interp_cpu_exclude_wait leaves it out
// (994ccd7d, with config/interp_margin_ms 5 as in pgo5k).
bool gCountRenderWait = true;
// config/gl_pacing_flush: glFlush between the frame's last command and the
// pacer's wait (994ccd7d). Off by default since pgo5l (pgo5i: scanout and UI
// reach the GPU at the swap).
bool gFlushBeforePacing = false;

#if defined(__SWITCH__)
void MarkGpuFrameAcquire(bool after) {
  GpuFrameTimer().MarkAcquire(after);
  // armGetSystemTick (cntpct_el0); cntvct_el0 faults on Horizon.
  static uint64_t beginTick = 0U;
  const uint64_t tick = armGetSystemTick();
  if (after) {
    RenderWaitClock().End(tick);
    // tour19: without the display's vsync event, an acquire that blocked
    // returned at a vsync (sm3dl_vsync_clock.h, AcquireVsyncFilter).
    if (auto *clock =
            Sm3dlNativeGame::gAcquireVsyncClock.load(std::memory_order_relaxed);
        clock != nullptr && beginTick != 0U && tick > beginTick) {
      const double waitMs =
          static_cast<double>(armTicksToNs(tick - beginTick)) / 1.0e6;
      const int64_t nowNs =
          std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now().time_since_epoch())
              .count();
      clock->ObserveAcquire(nowNs, waitMs);
    }
  } else {
    RenderWaitClock().Begin(tick);
    beginTick = tick;
  }
}
#endif

} // namespace

void NativeA32WindowSession::EnsureInterpolationPacing() {
  auto &api = *apiPointer;
  auto &realtimePacer = *realtimePacerStorage;
  const uint32_t rateHz = realtimePacer.TargetRateHz() != 0U
                              ? realtimePacer.TargetRateHz()
                              : 60U;
  if (interpolationPacingConfigured && rateHz == interpolationPacingRateHz) {
    // A backend reset (InitNativePica) forgets the namespace scale.
    if (interpolationPacing.ReducedAvailable() &&
        api.PicaNamespaceResolutionScale(kReducedVisualRenderTargetNamespace) !=
            interpolationPacing.Config().ReducedScale) {
      (void)api.SetPicaNamespaceResolutionScale(
          kReducedVisualRenderTargetNamespace,
          interpolationPacing.Config().ReducedScale);
    }
    return;
  }
  const bool firstConfiguration = !interpolationPacingConfigured;
  interpolationPacingConfigured = true;
  interpolationPacingRateHz = rateHz;
  const auto &options = interpolationPacingOptions;
  const float baseScale =
      api.PicaNamespaceResolutionScale(kVisualInterpolationRenderTargetNamespace);
  Sm3dlNativeGame::InterpolationPacingConfig config;
  config.KeepGameSpeed = options.KeepGameSpeed;
  config.ReducedScale = Sm3dlNativeGame::ParseInterpolationReducedScale(
      options.ReducedScaleText, baseScale);
  if (const auto margin =
          Sm3dlNativeGame::ParseInterpolationMarginMs(options.MarginText))
    config.MarginMs = *margin;
  config.ReducedMode = options.ReducedAlways
                           ? Sm3dlNativeGame::InterpolationReducedScaleMode::Always
                           : Sm3dlNativeGame::InterpolationReducedScaleMode::Auto;
  const bool reducedAvailable =
      config.ReducedScale > 0.0F &&
      api.SetPicaNamespaceResolutionScale(kReducedVisualRenderTargetNamespace,
                                          config.ReducedScale);
  // Two presentation periods: one step frame and one in-between frame.
  interpolationPacing.Configure(config, 2000.0 / static_cast<double>(rateHz),
                                baseScale, reducedAvailable);
  // Dynamic resolution (config/dynamic_resolution, off by default): between
  // the backend's scale and the configured lowest one, on the same pair
  // budget (sm3dl_native_dynamic_resolution.h).
  {
    auto &backendScale = Fast::PicaGlDynamicScale::gState;
    Sm3dlNativeGame::DynamicResolutionConfig drsConfig;
    drsConfig.MaxScale = backendScale.MaxScale;
    drsConfig.MinScale = Sm3dlNativeGame::ParseDynamicResolutionMinScale(
        options.DynamicResolutionText, drsConfig.MaxScale);
    drsConfig.PinMinScale = Sm3dlNativeGame::ParseDynamicResolutionPinMinScale(
        options.DynamicResolutionText);
    dynamicResolutionActive = options.DynamicResolution &&
                              backendScale.Supported &&
                              drsConfig.MinScale < drsConfig.MaxScale;
    dynamicResolution.Configure(drsConfig,
                                2000.0 / static_cast<double>(rateHz));
    backendScale.Requested = 0.0F;
    if (options.DynamicResolution)
      std::fprintf(stderr,
                   "SM3DL_DYNAMIC_RESOLUTION active=%d supported=%d "
                   "max=%.2f min=%.2f\n",
                   dynamicResolutionActive ? 1 : 0,
                   backendScale.Supported ? 1 : 0, drsConfig.MaxScale,
                   dynamicResolution.Config().MinScale);
    std::lock_guard lock(interpolationPerfMutex);
    interpolationPerf.DrsActive = dynamicResolutionActive;
    interpolationPerf.DrsMinScale = dynamicResolution.Config().MinScale;
  }
  // Presentation cadence (config/fps60_mode): its lock only means something
  // at 60 (at 30 every picture holds two refreshes by design).
  auto cadenceConfig = options.Fps60Mode;
  if (rateHz != 60U)
    cadenceConfig.Mode = Sm3dlNativeGame::Fps60Mode::Legacy;
  cadenceGovernor.Configure(cadenceConfig,
                            1000.0 / static_cast<double>(rateHz));
  cadenceGovernorConfigured = true;
  cadenceLockedThirty.store(false, std::memory_order_relaxed);
  // Single in-between frames are dropped only in legacy; adaptive drops
  // them as a whole (the locked 30) and strict60 never.
  interpolationPacing.SetDropAllowed(cadenceGovernor.PerFrameDropAllowed());
  if (firstConfiguration) {
#if defined(__SWITCH__)
    // The window acquire's idle gap is not GPU work (gpu_frame_timer.h);
    // config/interp_count_acquire_wait counts it as before.
    const bool countAcquireWait =
        std::ifstream("sdmc:/switch/sm3dl/config/interp_count_acquire_wait")
            .good();
    gCountRenderWait =
        !std::ifstream("sdmc:/switch/sm3dl/config/interp_cpu_exclude_wait")
             .good();
    gFlushBeforePacing =
        std::ifstream("sdmc:/switch/sm3dl/config/gl_pacing_flush").good();
    GpuFrameTimer().SetExcludeAcquireWait(!countAcquireWait);
    // The hook also times the render thread's wait (perf rt_wait_ms_*).
    Fast::SetWindowAcquireHook(&MarkGpuFrameAcquire);
#endif
    skipNativeReplay =
        !options.ForceNativeReplay && !api.PicaNativeNamespaceObservable();
    std::fprintf(stderr,
                 "SM3DL_INTERP_PACING keep_speed=%d reduced_scale=%.2f "
                 "reduced_available=%d mode=%s base_scale=%.2f "
                 "native_replay=%d fps60_mode=%s cpu_count_wait=%d "
                 "flush_before_pacing=%d margin_ms=%.2f\n",
                 config.KeepGameSpeed ? 1 : 0, config.ReducedScale,
                 reducedAvailable ? 1 : 0,
                 options.ReducedAlways ? "always" : "auto", baseScale,
                 skipNativeReplay ? 0 : 1,
                 Sm3dlNativeGame::Fps60ModeName(options.Fps60Mode.Mode).data(),
                 gCountRenderWait ? 1 : 0, gFlushBeforePacing ? 1 : 0,
                 config.MarginMs);
  }
  std::lock_guard lock(interpolationPerfMutex);
  interpolationPerf.ReducedScale = reducedAvailable ? config.ReducedScale : 0.0F;
}

void NativeA32WindowSession::FinishRenderFrameCost() {
  auto &timer = GpuFrameTimer();
  const auto kind = renderFrameKind;
  const double cpuMs = renderFrameCpuMs;
  renderFrameKind = 0U;
  renderFrameCpuMs = 0.0;
  // Render-thread waits inside the frame (the window acquire) are not its
  // work: the governor learns the busy part (gpu_frame_timer.h).
  uint64_t waitTicks = RenderWaitClock().Take();
#if defined(__SWITCH__)
  const double waitMs = static_cast<double>(armTicksToNs(waitTicks)) / 1.0e6;
#else
  (void)waitTicks;
  const double waitMs = 0.0;
#endif
  const double costCpuMs =
      gCountRenderWait ? cpuMs
                       : Sm3dlNativeGame::NativeRenderThreadBusyMs(cpuMs, waitMs);
  // logs/spikes.txt: this frame's render-thread work and acquire wait.
  spikeRenderBusyMs = Sm3dlNativeGame::NativeRenderThreadBusyMs(cpuMs, waitMs);
  spikeRenderWaitMs = waitMs;
  if (spikeRenderBusyMs > 0.0 && std::isfinite(spikeRenderBusyMs))
    drsRenderBusyAverageMs =
        drsRenderBusyAverageMs > 0.0
            ? (7.0 * drsRenderBusyAverageMs +
               std::min(spikeRenderBusyMs, 2.0 * drsRenderBusyAverageMs)) /
                  8.0
            : spikeRenderBusyMs;
  const auto observe = [&](uint8_t frameKind, double costMs) {
    switch (static_cast<Sm3dlNativeGame::RenderFrameKind>(frameKind)) {
    case Sm3dlNativeGame::RenderFrameKind::Step:
      interpolationPacing.ObserveStep(costMs);
      break;
    case Sm3dlNativeGame::RenderFrameKind::Full:
      interpolationPacing.ObserveInterpolated(
          Sm3dlNativeGame::InterpolatedSampleLevel::Full, costMs);
      break;
    case Sm3dlNativeGame::RenderFrameKind::Reduced:
      interpolationPacing.ObserveInterpolated(
          Sm3dlNativeGame::InterpolatedSampleLevel::Reduced, costMs);
      break;
    case Sm3dlNativeGame::RenderFrameKind::Dropped:
      interpolationPacing.ObserveInterpolated(
          Sm3dlNativeGame::InterpolatedSampleLevel::Dropped, costMs);
      break;
    case Sm3dlNativeGame::RenderFrameKind::Other:
      break;
    }
  };
  std::array<double, Sm3dlNativeGame::kRenderFrameKindCount> gpuMs{};
  std::array<uint64_t, Sm3dlNativeGame::kRenderFrameKindCount> gpuFrames{};
#if defined(__SWITCH__)
  // deko3d: the device times its frames itself (gfx_deko3d_device.cpp, busy
  // = scene + tail, the acquire wait left out like MarkAcquire does here).
  const bool deko3dTiming = Fast::Deko3dRendererSelected();
#else
  const bool deko3dTiming = false;
#endif
  const bool gpuAvailable = timer.Available() || deko3dTiming;
  if (deko3dTiming)
    Fast::Deko3dTagFrame(kind, costCpuMs,
                         Sm3dlNativeGame::Sm3dlPicaLastPictureUsedDepthPrepass() ? 1U : 0U);
  timer.EndFrame(kind, costCpuMs);
#if defined(__SWITCH__)
  // The frame's last commands (scanout, UI) and its end timestamp go to the
  // GPU now, not at the swap after the pacer's wait: the GPU works while the
  // render thread waits, and the end timestamp no longer lands after the
  // wait (an idle gap counted as GPU work).
  if (gFlushBeforePacing && !Fast::Deko3dRendererSelected())
    glFlush();
#endif
  const auto onGpuResult = [&](const Sm3dlNativeGame::NativeGpuFrameTime &result) {
    if (result.Kind >= gpuMs.size()) return;
    spikeGpuMs = result.Milliseconds; // newest GPU result (logs/spikes.txt)
    gpuMs[result.Kind] += result.Milliseconds;
    ++gpuFrames[result.Kind];
    // Dynamic resolution learns the GPU side only (a smaller image saves
    // no render-thread time): the step frame, twice while interpolating
    // (the in-between frame is one more replay of the same scene).
    // tour19: on the governor's terms (sm3dl_native_dynamic_resolution.h):
    // its shedding of in-between frames counts when the GPU, not the render
    // thread's own work, is the larger side of the pair.
    if (dynamicResolutionActive &&
        result.Kind ==
            static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Step)) {
      const double pairMs = visualInterpolationEnabled
                                ? 2.0 * result.Milliseconds
                                : result.Milliseconds;
      const bool shedding =
          visualInterpolationEnabled &&
          (interpolationPacing.Level() != interpolationPacing.PreferredLevel() ||
           cadenceGovernor.DropsInBetween());
      const double busyPairMs = 2.0 * drsRenderBusyAverageMs;
      (void)dynamicResolution.ObservePair(
          pairMs, shedding &&
                      pairMs + dynamicResolution.Config().HiddenGpuMs >=
                          busyPairMs);
    }
    // Both sides of a frame overlap the neighbouring frames: the pair fits
    // only if each fits.
    observe(result.Kind, std::max(result.Milliseconds, result.CpuMilliseconds));
  };
  timer.Poll(onGpuResult);
  for (Fast::Deko3dGpuFrame frame; deko3dTiming && Fast::Deko3dTakeGpuFrame(frame);) {
    // config/depth_prepass = auto: step and in-between pictures, with the way
    // each was drawn. The cost of a picture is the larger of its GPU time and
    // its render-thread time (as the pacing governor counts it): the pass adds
    // draws, and must not win on the GPU by moving the limit to the CPU.
    if (frame.Kind == static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Step) ||
        frame.Kind == static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Full)) {
      Sm3dlNativeGame::ObserveSm3dlPicaDepthPrepassGpuTime(
          frame.Variant != 0U, std::max(frame.Milliseconds, frame.CpuMilliseconds));
    }
    Sm3dlNativeGame::NativeGpuFrameTime result;
    result.Kind = frame.Kind;
    result.Milliseconds = frame.Milliseconds;
    result.CpuMilliseconds = frame.CpuMilliseconds;
    onGpuResult(result);
  }
  if (!gpuAvailable) {
    // No GPU clock (yet): render-thread time only. The swap is left out:
    // it includes the vsync wait, which made every pair look over budget
    // in the first seconds and dropped in-between frames that fit.
    observe(kind, costCpuMs);
  }
  std::lock_guard lock(interpolationPerfMutex);
  auto &perf = interpolationPerf;
  if (kind < perf.Frames.size()) {
    ++perf.Frames[kind];
    perf.CpuMs[kind] += cpuMs;
    perf.WaitMs[kind] += waitMs;
  }
  for (size_t index = 0U; index < gpuMs.size(); ++index) {
    perf.GpuMs[index] += gpuMs[index];
    perf.GpuFrames[index] += gpuFrames[index];
  }
  const auto &stats = interpolationPacing.Stats();
  perf.Probes = stats.Probes;
  perf.LevelChanges = stats.LevelChanges;
  perf.Level = static_cast<uint8_t>(interpolationPacing.Level());
  perf.GpuTimer = gpuAvailable;
  perf.GpuFactor = timer.NanosecondsPerTick();
  perf.StepCostMs = interpolationPacing.StepCostMs();
  perf.FullEstimateMs = interpolationPacing.Estimate(
      Sm3dlNativeGame::InterpolatedSampleLevel::Full);
  perf.ReducedEstimateMs = interpolationPacing.Estimate(
      Sm3dlNativeGame::InterpolatedSampleLevel::Reduced);
  perf.BudgetMs = interpolationPacing.PairBudgetMs();
  perf.DecisionBudgetMs = interpolationPacing.DecisionBudgetMs();
  perf.DrsScale = dynamicResolutionActive ? dynamicResolution.Scale() : 0.0F;
  perf.DrsPairMs = dynamicResolution.AveragePairMs();
  perf.Drs = dynamicResolution.Stats();
}

void NativeA32WindowSession::ObservePresentCadence(uint8_t frameKind) {
  if (!cadenceGovernorConfigured)
    return;
  using Kind = Sm3dlNativeGame::RenderFrameKind;
  using Picture = Sm3dlNativeGame::PresentedPicture;
  const auto kind = static_cast<Kind>(frameKind);
  const Picture picture = kind == Kind::Step ? Picture::Step
                          : kind == Kind::Full || kind == Kind::Reduced
                              ? Picture::InBetween
                              : Picture::Repeat;
  const double now = std::chrono::duration<double>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
  const double stepMs = interpolationPacing.StepCostMs();
  const double gpuPairMs =
      stepMs > 0.0
          ? stepMs + interpolationPacing.Estimate(
                         Sm3dlNativeGame::InterpolatedSampleLevel::Full)
          : 0.0;
  cadenceGovernor.ObservePresent(picture, now, gpuPairMs);
  if (hitchWriter.has_value()) {
    const auto gpu = apiPointer->GetNativePicaBackendStats();
    const uint32_t rateHz = cadenceGovernor.DropsInBetween()
                                ? 30U
                                : std::max<uint32_t>(interpolationPacingRateHz, 1U);
    // The game never steps more often than 30 times a second.
    const Sm3dlNativeGame::HitchSample sample{hitchGuestMs,
                                              hitchGameBusyMs,
                                              gpu.TexturesCreated,
                                              gpu.ProgramsLive,
                                              std::max(1000.0 / rateHz, 1000.0 / 30.0),
                                              gpu.TextureCreateNanoseconds,
                                              gpu.ProgramLoadNanoseconds,
                                              gpu.TexturesDecodedOnRenderThread};
    if (auto line = hitchRecorder.Observe(now, hitchPresents, 1000.0 / rateHz, sample)) {
      (void)hitchWriter->Push(std::move(*line));
      for (size_t cause = 0U; cause < hitchCounts.size(); ++cause)
        hitchCounts[cause].store(
            hitchRecorder.Count(static_cast<Sm3dlNativeGame::HitchCause>(cause)),
            std::memory_order_relaxed);
    }
    ++hitchPresents;
  }
  cadenceLockedThirty.store(cadenceGovernor.DropsInBetween(),
                            std::memory_order_relaxed);
  std::lock_guard lock(interpolationPerfMutex);
  auto &perf = interpolationPerf;
  perf.Cadence = cadenceGovernor.Stats();
  perf.CadenceThirty = cadenceGovernor.DropsInBetween();
  perf.CadenceHoldSeconds = cadenceGovernor.HoldSeconds();
  perf.GamePairP90Ms = cadenceGovernor.GamePairP90Ms();
}

void NativeA32WindowSession::ObserveFrameSpike(uint8_t frameKind,
                                               bool thirtyStep,
                                               double pacerWaitMs,
                                               uint64_t guestFrame,
                                               bool skipped) {
  if (!frameSpikesEnabled)
    return;
  using Kind = Sm3dlNativeGame::RenderFrameKind;
  const int64_t nowNs =
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count();
  const auto vsync = vsyncClock.Read();
  const auto &pacer = *realtimePacerStorage;
  const uint32_t targetHz =
      pacer.Enabled() && pacer.TargetRateHz() != 0U ? pacer.TargetRateHz() : 60U;
  const double displayNs = vsync.Valid ? vsync.PeriodNs : 1.0e9 / 60.0;
  const uint32_t refreshes = spikeRefreshCounter.Observe(
      nowNs, vsync.Valid, vsync.LastVsyncNs, vsync.PeriodNs, 1.0e9 / 60.0);
  ++spikePresents;
  // The game thread's cost of the host frame that made the previous
  // present arrives (render stream) just before this one: that sample is
  // complete now. Classified and recorded one present late.
  const auto flushPending = [&] {
    if (!spikePending.has_value())
      return;
    spikePending->GuestMs = static_cast<float>(hitchGuestMs);
    spikePending->GameBusyMs = static_cast<float>(hitchGameBusyMs);
    (void)Sm3dlNativeGame::ObserveFrameSpike(*spikePending, spikePendingPeriodMs,
                                             spikeTotals, spikeRing);
    spikePending.reset();
  };
  flushPending();
  if (skipped)
    return;
  const auto kind = static_cast<Kind>(frameKind);
  if (kind == Kind::Other)
    Sm3dlNativeGame::AddOwner(spikeHoldPresents, 1U);
  // Context: what changed since the previous present (cumulative totals).
  const auto gpu = apiPointer->GetNativePicaBackendStats();
  uint64_t shaders = 0U;
  if (mesa_switch_get_stats != nullptr) {
    std::array<uint64_t, 9> mesa{};
    if (mesa_switch_get_stats(mesa.data(), static_cast<unsigned>(mesa.size())) >= 9U)
      shaders = mesa[0] + mesa[8]; // glsl_compiles + nvc0_translates
  }
  const uint64_t drsChanges = dynamicResolution.Stats().Changes;
  const auto delta = [](uint64_t now, uint64_t before) {
    return now > before ? now - before : uint64_t{0};
  };
  const auto clamp16 = [](uint64_t value) {
    return static_cast<uint16_t>(std::min<uint64_t>(value, 0xFFFFU));
  };
  Sm3dlNativeGame::FrameSpikeSample sample;
  if (spikeHasPrevious) {
    sample.TexturesNew = clamp16(delta(gpu.TexturesCreated, spikePrevTextures));
    sample.ProgramsNew = clamp16(delta(gpu.ProgramsLive, spikePrevPrograms));
    sample.ShadersNew = clamp16(delta(shaders, spikePrevShaders));
    if (sample.TexturesNew != 0U) sample.Context |= Sm3dlNativeGame::kSpikeTexUpload;
    if (sample.ProgramsNew != 0U) sample.Context |= Sm3dlNativeGame::kSpikeProgram;
    if (sample.ShadersNew != 0U) sample.Context |= Sm3dlNativeGame::kSpikeShader;
    if (delta(gpu.OutOfMemoryEvents, spikePrevOom) != 0U)
      sample.Context |= Sm3dlNativeGame::kSpikeGlOom;
    if (delta(gpu.TexturesEvicted, spikePrevEvicted) != 0U)
      sample.Context |= Sm3dlNativeGame::kSpikeEvict;
    if (drsChanges != spikePrevDrsChanges)
      sample.Context |= Sm3dlNativeGame::kSpikeDrs;
  }
  // A scene change in the last ~2 s (120 presents): warp/loading.
  if (spikeSceneChangePresent != ~uint64_t{0} &&
      spikePresents - spikeSceneChangePresent <= 120U)
    sample.Context |= Sm3dlNativeGame::kSpikeLoad;
  spikeHasPrevious = true;
  spikePrevTextures = gpu.TexturesCreated;
  spikePrevPrograms = gpu.ProgramsLive;
  spikePrevShaders = shaders;
  spikePrevOom = gpu.OutOfMemoryEvents;
  spikePrevEvicted = gpu.TexturesEvicted;
  spikePrevDrsChanges = drsChanges;

  sample.HostFrame = spikePresents;
  sample.GuestFrame = guestFrame;
  sample.TimeSeconds = static_cast<double>(nowNs) / 1.0e9;
  sample.Kind = kind == Kind::Step ? Sm3dlNativeGame::SpikeFrameKind::Step
                : kind == Kind::Full || kind == Kind::Reduced
                    ? Sm3dlNativeGame::SpikeFrameKind::Interp
                    : Sm3dlNativeGame::SpikeFrameKind::Hold;
  // 60 Hz display: a 30 Hz target shows each picture two refreshes, and so
  // does a step of the locked 30.
  const uint32_t perPicture = std::max<uint32_t>(
      1U, static_cast<uint32_t>(std::lround(60.0 / static_cast<double>(targetHz))));
  sample.Expected = static_cast<uint8_t>(std::min<uint32_t>(
      perPicture * (thirtyStep ? 2U : 1U), 255U));
  sample.Refreshes = static_cast<uint8_t>(std::min<uint32_t>(refreshes, 255U));
  sample.RenderBusyMs = static_cast<float>(spikeRenderBusyMs);
  sample.RenderWaitMs = static_cast<float>(spikeRenderWaitMs);
  sample.PacerWaitMs = static_cast<float>(pacerWaitMs);
  sample.GpuMs = static_cast<float>(spikeGpuMs);
  sample.SwapMs = static_cast<float>(lastSwapMs);
#if defined(__SWITCH__)
  if (Fast::Deko3dRendererSelected()) {
    const Fast::Deko3dSwapTimes swap = Fast::Deko3dLastSwapTimes();
    sample.DkFinishMs = swap.FinishMs;
    sample.DkFenceMs = swap.FenceMs;
    sample.DkSubmitMs = swap.SubmitMs;
    sample.DkPresentMs = swap.PresentMs;
    sample.DkWaitPresentMs = swap.WaitPresentMs;
    sample.DkAcquireMs = swap.AcquireMs;
    sample.DkQueueBufferMs = swap.QueueBufferMs;
  }
#endif
  float topMs = 0.0F;
  uint8_t top = 0xFFU;
  if (Fast::GlPerf::LastFrameTopStage(&top, &topMs)) {
    sample.TopStage = top;
    sample.TopStageMs = topMs;
  }
  spikePending = sample;
  spikePendingPeriodMs = displayNs / 1.0e6;
}

void NativeA32WindowSession::DrainFrameSpikes() {
  if (!spikeWriter.has_value())
    return;
  std::string batch;
  char line[512];
  (void)spikeRing.Drain([&](const Sm3dlNativeGame::FrameSpikeRecord &record) {
    const int size = Sm3dlNativeGame::FormatFrameSpike(record, line, sizeof(line));
    if (size > 0)
      batch.append(line, std::min<size_t>(static_cast<size_t>(size), sizeof(line) - 1U));
  });
  if (!batch.empty())
    (void)spikeWriter->Push(std::move(batch));
}

void NativeA32WindowSession::PublishPresentationDeadline(
    uint64_t serial, std::chrono::steady_clock::time_point deadline) {
  const size_t index = serial % earlySlotDeadlineSerial.size();
  // Serial 0 marks an empty entry: store serial + 1.
  earlySlotDeadlineSerial[index].store(0U, std::memory_order_relaxed);
  earlySlotDeadlineNs[index].store(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          deadline.time_since_epoch())
          .count(),
      std::memory_order_relaxed);
  earlySlotDeadlineSerial[index].store(serial + 1U, std::memory_order_release);
}

std::optional<std::chrono::steady_clock::time_point>
NativeA32WindowSession::PublishedPresentationDeadline(uint64_t serial) const {
  const size_t index = serial % earlySlotDeadlineSerial.size();
  if (earlySlotDeadlineSerial[index].load(std::memory_order_acquire) !=
      serial + 1U) {
    return std::nullopt;
  }
  const int64_t ns = earlySlotDeadlineNs[index].load(std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_acquire);
  if (earlySlotDeadlineSerial[index].load(std::memory_order_relaxed) !=
      serial + 1U) {
    return std::nullopt;
  }
  return std::chrono::steady_clock::time_point(
      std::chrono::duration_cast<std::chrono::steady_clock::duration>(
          std::chrono::nanoseconds(ns)));
}

namespace {
bool RightEyeSkipConfigured() {
  static const bool configured = [] {
#if defined(__SWITCH__)
    std::ifstream file("sdmc:/switch/sm3dl/config/skip_right_eye");
    char first = '0';
    if (!file) return false;
    if (!file.get(first)) return true;  // an empty file counts as on
    return first != '0';
#else
    const char *value = std::getenv("SM3DL_SKIP_RIGHT_EYE");
    return value != nullptr && value[0] == '1';
#endif
  }();
  return configured;
}
}  // namespace

void NativeA32WindowSession::UpdateRightEyeSkip(Sm3dlNativeGame::NativeA32Memory &memory, uint64_t frame) {
  const bool titleSway = singleScreenComposerStorage.has_value() &&
                         singleScreenComposerStorage->TitleParallaxActive();
  const bool wanted =
      RightEyeSkipConfigured() != Fast::PicaAbCycle::Toggled(Fast::PicaAbCycle::kRightEye);
  rightEyeSkip.Update(memory, frame, wanted && !titleSway, [&memory](uint32_t word) -> uint32_t {
    // The linear heap first (where the object is), then the heap and the
    // title's static data.
    for (const auto [first, last] : {std::pair<uint32_t, uint32_t>{0x14000000U, 0x18000000U},
                                     std::pair<uint32_t, uint32_t>{0x08000000U, 0x10000000U},
                                     std::pair<uint32_t, uint32_t>{0x003E0000U, 0x00440000U}}) {
      for (uint32_t cursor = first; cursor < last;) {
        if (!memory.IsMapped(cursor, 0x1000U)) {
          cursor += 0x1000U;
          continue;
        }
        const uint32_t chunk =
            (last - cursor >= 0x10000U && memory.IsMapped(cursor, 0x10000U))
                ? 0x10000U
                : 0x1000U;
        const auto bytes = memory.SynchronousReadView(cursor, chunk);
        for (size_t offset = 0; offset + 4U <= bytes.size(); offset += 4U) {
          uint32_t value = 0;
          std::memcpy(&value, bytes.data() + offset, sizeof(value));
          const uint32_t candidate = cursor + static_cast<uint32_t>(offset);
          if (value == word &&
              Sm3dlNativeGame::CtrRightEyeSkip::LooksLikeFramework(memory, candidate)) {
            return candidate;
          }
        }
        cursor += chunk;
      }
    }
    return 0U;
  });
}

bool NativeA32WindowSession::RunFrame() {
  auto &process = *processStorage;
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  auto &window = *windowPointer;
  auto &api = *apiPointer;
  auto &preparationScreen = *preparationScreenStorage;
  auto &ocarinaText = *ocarinaTextStorage;
  auto &n64UiRenderer = *n64UiRendererStorage;
  auto &picaSemanticTrace = *picaSemanticTraceStorage;
  auto &presentationScheduler = *presentationSchedulerStorage;
  auto &realtimePacer = *realtimePacerStorage;
  // Hang watchdog: one host frame of progress, then the stage markers below.
  Sm3dlNativeGame::HangWatch::Advance();
  Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::FrameBegin);
  const auto phaseBeforeFrame = phaseTiming.Values();
  const double nestedGuestBeforeFrame = phaseTiming.GuestInsidePicaSubmitSeconds;
  const double guestClockBeforeFrame = phaseTiming.GuestClockSeconds;
  widescreenProjection.CurrentHostFrame =
      static_cast<uint32_t>(presentationFrameCount);
  // The render thread saw the exit request: leave before simulating more.
  if (renderStream.ShutdownRequested()) {
    window.Close();
    return false;
  }
  WindowDemoFrameTiming frameTiming;
  if (!PrepareNextWindowDemoFrame(hostArgs, window, timing, frameTiming)) {
    return true;
  }
  const auto requestedPresentationPolicy =
      Fast::Sm3dl::ResolvePresentationPacingPolicy(EffectiveFrameRateMode());
  if (Fast::Sm3dl::PresentationPacingPolicyChanged(
          presentationPacingPolicy, requestedPresentationPolicy)) {
    const auto requestedCompositionPolicy =
        ResolveFrameCompositionPolicy(requestedPresentationPolicy);
    const bool previousInterpolationEnabled = guestInterpolationEnabled;
    const bool requestedInterpolationEnabled =
        Sm3dlNativeGame::ShouldUseNativeVisualInterpolation(
            frameRateContract,
            requestedCompositionPolicy.InterpolationEnabled());
    const bool compositionModeChanged =
        guestCompositionPolicy.Interpolation !=
            requestedCompositionPolicy.Interpolation ||
        guestCompositionPolicy.FixedSampleMultiplier !=
            requestedCompositionPolicy.FixedSampleMultiplier;
    presentationPacingPolicy = requestedPresentationPolicy;
    guestCompositionPolicy = requestedCompositionPolicy;
    guestInterpolationEnabled = requestedInterpolationEnabled;
    renderStream.Submit([&, requestedPresentationPolicy,
                         requestedCompositionPolicy,
                         requestedInterpolationEnabled,
                         previousInterpolationEnabled,
                         compositionModeChanged] {
    frameCompositionPolicy = requestedCompositionPolicy;
    realtimePacer.Configure(requestedPresentationPolicy.Enabled &&
                                !hostArgs.ThroughputBenchmark,
                            requestedPresentationPolicy.TargetRateHz);
    visualSampleCadence.Configure(
        frameCompositionPolicy.FixedMultiplier()
            ? frameCompositionPolicy.FixedSampleMultiplier
            : 0U);
    visualInterpolationEnabled = requestedInterpolationEnabled;
    if (compositionModeChanged) {
      ++visualContinuityEpoch;
    }
    if (previousInterpolationEnabled != visualInterpolationEnabled) {
      preparedVisualTransition.Reset();
      visualContinuityTracker = {};
      previousVisualFrame.reset();
      retiredVisualFrame.reset();
      latestVisualFrame.reset();
      latestVisualTransitionContinuous = false;
      visualSampleCadence.Reset();
    }
    });
  }
  const auto presentationTime = std::chrono::steady_clock::now();
  renderStream.Submit([&, presentationTime] {
    realtimePacer.ObservePresentation(presentationTime);
  });
  // config/early_frame_slot: this frame waited (at the previous frame's end
  // submission) for the slot of picture S-2, released when its pacer began;
  // its refresh clock is that picture's deadline, so a wake-up before the
  // swap does not shift the refresh phase. Without a published deadline
  // (slot free, skipped frame) the clock is `now`.
  auto refreshClock = presentationTime;
  if (earlyFrameSlot && presentationFrameCount >= 2U) {
    if (const auto deadline =
            PublishedPresentationDeadline(presentationFrameCount - 2U)) {
      refreshClock = *deadline;
      ++earlySlotClockFrames;
    }
  }
  const double presentationElapsedSeconds =
      hostArgs.FixedDeltaSeconds > 0.0
          ? hostArgs.FixedDeltaSeconds
          : std::max(0.0, std::chrono::duration<double>(refreshClock -
                                                        lastPresentationTime)
                              .count());
  lastPresentationTime = std::max(lastPresentationTime, refreshClock);
  // Presentation cadence (config/fps60_mode): the previous host frame's
  // game-thread cost (its duration minus the waits for the renderer) goes
  // to the render thread's governor.
  {
    const auto waits = renderStream.GetWaitStats();
    const uint64_t waitNanoseconds =
        waits.SubmitWaitNanoseconds + waits.DrainWaitNanoseconds;
    auto &previous = previousHostFrameCost;
    if (previous.Valid) {
      const double frameMs = std::chrono::duration<double, std::milli>(
                                 presentationTime - previous.Start)
                                 .count();
      const double waitMs =
          static_cast<double>(waitNanoseconds - previous.WaitNanoseconds) /
          1.0e6;
      const double busyMs = std::max(0.0, frameMs - waitMs);
      const double guestMs =
          (phaseTiming.GuestSeconds - previous.GuestSeconds) * 1000.0;
      renderStream.Submit([&, busyMs, guestMs,
                           refreshes = previous.Refreshes,
                           step = hostFrameCompletedStep] {
        cadenceGovernor.ObserveGameFrame(busyMs, guestMs, refreshes, step);
        hitchGameBusyMs = busyMs;
        hitchGuestMs = guestMs;
      });
    }
    previous.Valid = true;
    previous.Start = presentationTime;
    previous.GuestSeconds = phaseTiming.GuestSeconds;
    previous.WaitNanoseconds = waitNanoseconds;
    hostFrameCompletedStep = false;
  }
  // adaptive at 60: one refresh per host frame (a refresh of debt instead
  // of a two-refresh catch-up frame), or both refreshes of a step at the
  // locked 30 (sm3dl_native_cadence_governor.h). Otherwise as before.
  const bool cadencePlanning =
      guestInterpolationEnabled && presentationPacingPolicy.Enabled &&
      presentationPacingPolicy.TargetRateHz == 60U &&
      hostArgs.FixedDeltaSeconds <= 0.0 && !hostArgs.ThroughputBenchmark &&
      interpolationPacingOptions.Fps60Mode.Mode ==
          Sm3dlNativeGame::Fps60Mode::Adaptive;
  const bool cadenceThirty =
      cadencePlanning && cadenceLockedThirty.load(std::memory_order_relaxed);
  const Sm3dlNativeGame::NativePresentationScheduler::RefreshPlanner
      refreshPlanner = nullptr;
  // PlanSixtyRefreshes (debt instead of a two-refresh frame) slowed the game
  // in the simulation of integ4 (52 of 60 refreshes/s): not used until it
  // keeps the game speed. The scheduler plans as legacy in every mode.
  (void)cadenceThirty;
  const auto presentationStateBeforeFrame = presentationScheduler.CaptureState();
  auto presentationStep = presentationScheduler.AdvancePlanned(
      presentationElapsedSeconds, refreshPlanner);
  // The settings menu holds the game (config/menu_pause, on): the game's
  // clock is put back, no refresh runs, and the frame shows the picture of
  // the same moment again (the same in-between weight), under the menu.
  // Asked before the input poll, so the state is the previous frame's: the
  // frame in which the menu opens still runs, the one in which it closes
  // does not.
  {
    static double heldAlpha = 0.0;
    if (Sm3dlNativeGame::SettingsMenuRuntime::HoldsGame() && !guestRefreshInterrupted) {
      std::string holdError;
      if (!presentationScheduler.Restore(presentationStateBeforeFrame, &holdError)) {
        throw std::runtime_error("cannot hold the presentation clock under the settings menu: " + holdError);
      }
      presentationStep.GuestRefreshesDue = 0U;
      presentationStep.InterpolationAlpha = heldAlpha;
#if defined(__SWITCH__)
      if (loadCpuBoostApplied) {
        (void)loadCpuBoost.Observe(false);
        appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
        loadCpuBoostApplied = false;
        ++loadCpuBoostSwitches;
      }
#endif
    } else {
      heldAlpha = presentationStep.InterpolationAlpha;
    }
  }
  const uint32_t guestRefreshesDue = presentationStep.GuestRefreshesDue;
  previousHostFrameCost.Refreshes = guestRefreshesDue;
  // The locked 30 keeps the 60 Hz host loop (in-between frames dropped).
  // Running both refreshes of a step in one host frame (PlanThirtyRefreshes)
  // serialised the game thread and the GPU on the console (integ4: 8.7% of
  // pictures held 3 refreshes while locked) and is no longer used.
  const bool cadenceThirtyPair = false;
  const float visualInterpolationAlpha = static_cast<float>(
      std::clamp(presentationStep.InterpolationAlpha, 0.0, 1.0));
  ApplyTopScreenConfigSnapshot();
  uiLifecycleBridge.BeginHostFrame(
      static_cast<uint32_t>(presentationFrameCount));
  if (topScreenTextureOverrideRuntime.has_value()) {
    topScreenTextureOverrideRuntime->Observe(uiLifecycleBridge);
  }

  const uint32_t width = std::max<uint32_t>(1, window.GetWidth());
  const uint32_t height = std::max<uint32_t>(1, window.GetHeight());
  hdFonts.SetOutputHeight(height);
  UpdateScenePresentation();
  phaseStart = std::chrono::steady_clock::now();
  Fast::Renderer3ds::SlowStepTrace hostStartSteps("host_frame_start");
  window.GetMouseStateManager()->StartFrame();
  hostStartSteps.Mark("mouse");
  gui->StartDraw();
  hostStartSteps.Mark("gui_start_draw");
  // config/fps_counter: FPS dos quadros apresentados (com os interpolados do
  // fps60) e o pior intervalo da última meia janela, no canto da tela.
  // The settings menu turns it on and off (its row "Show pictures per
  // second"); at start it is what the file says.
  if (Sm3dlNativeGame::SettingsMenuRuntime::FpsCounterOn()) {
    static Sm3dlNativeGame::FpsCounter fpsCounter;
    const double fpsCounterNow = std::chrono::duration<double>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count();
    {
      // A pair pass presented a second picture from the render thread, one
      // display period after the first.
      static uint64_t countedPairPictures = 0U;
      const uint64_t pairPictures =
          pairPresentedPictures.load(std::memory_order_relaxed);
      if (pairPictures != countedPairPictures) {
        countedPairPictures = pairPictures;
        fpsCounter.Observe(fpsCounterNow - 1.0 / 60.0);
      }
    }
    fpsCounter.Observe(fpsCounterNow);
    const float fontSize = std::max(16.0F, static_cast<float>(height) / 24.0F);
    const ImVec2 position(fontSize * 0.5F, fontSize * 0.4F);
    auto *drawList = ImGui::GetForegroundDrawList();
    drawList->AddText(ImGui::GetFont(), fontSize,
                      ImVec2(position.x + 2.0F, position.y + 2.0F),
                      IM_COL32(0, 0, 0, 200), fpsCounter.Text());
    drawList->AddText(ImGui::GetFont(), fontSize, position,
                      IM_COL32(255, 255, 80, 255), fpsCounter.Text());
  }
  // Comparison cycle: the active variant in the corner while it runs.
  if (Fast::PicaAbCycle::GetConfig().Enabled &&
      Fast::PicaAbCycle::gState.Running.load(std::memory_order_relaxed)) {
    const uint32_t abIndex = Fast::PicaAbCycle::gState.Index.load(std::memory_order_relaxed);
    char abLabel[48];
    std::snprintf(abLabel, sizeof(abLabel), "test %u %s", abIndex,
                  Fast::PicaAbCycle::NameOfIndex(Fast::PicaAbCycle::GetConfig(), abIndex));
    // Bottom-left corner: no HUD element of the single-screen layouts is there.
    const float abFont = std::max(16.0F, static_cast<float>(height) / 20.0F);
    const ImVec2 abPosition(abFont * 0.5F, static_cast<float>(height) - abFont * 1.5F);
    auto *abList = ImGui::GetForegroundDrawList();
    abList->AddText(ImGui::GetFont(), abFont, ImVec2(abPosition.x + 2.0F, abPosition.y + 2.0F),
                    IM_COL32(0, 0, 0, 200), abLabel);
    abList->AddText(ImGui::GetFont(), abFont, abPosition, IM_COL32(120, 255, 255, 255), abLabel);
  }
  // In-game settings menu and the GPU time line
  // (sm3dl_native_settings_menu_runtime.h). Drawn in the step picture; the
  // in-between picture replays the overlay (Fast::ReplayDeferredGui).
  // Button hints for what the 3DS did by touch (ctr_single_screen_layout.h).
  // The hints follow the pieces they stand beside: drawn only when the last
  // frame placed pieces (the first frame of a scene does not yet; the minus
  // hint stood alone on the white screen when the map came back from a
  // level), at the strength the lower screen's fade leaves, and through the
  // map's fade at a world change.
  if (singleScreenComposerStorage.has_value() && titleProfile.MapWorldTabShortcut &&
      !singleScreenComposerStorage->CutsceneBarsShown() &&
      singleScreenComposerStorage->PiecesPlaced()) {
    const auto &composer = *singleScreenComposerStorage;
    const auto hints = Sm3dlNativeGame::CtrSingleScreenButtonHints(
        composer.MapFadeActive() ? Sm3dlNativeGame::CtrSingleScreenScene::Map : composer.Scene(),
        composer.SelectedWorldTab(), composer.CharacterButtonShown(),
        composer.WidescreenFactor());
    Sm3dlNativeGame::SettingsMenuRuntime::DrawButtonHints(
        width, height, 400.0F * composer.WidescreenFactor(), hints, composer.HintStrength());
  }
  Sm3dlNativeGame::SettingsMenuRuntime::Draw(width, height);
  renderStream.Submit([&] {
    window.StartFrame();
    // The window's events are pumped here, on the render thread: an exit
    // request (Quit, HOME > Close) seen now ends rendering before the rest of
    // this frame and any frame queued behind it runs.
    // (A run that closes itself completes its frames: see Finish.)
    if (!window.IsRunning() && !scriptedExit.load())
      renderStream.BeginShutdown();
  });
  hostStartSteps.Mark("render_start_frame");
  phaseTiming.HostFrameStartSeconds += SecondsSince(phaseStart);
  // Late controller read (sm3dl_native_input_frame_delay.h): the slack the
  // last pair passes left at the frame-ending submit, read later by it.
  // config/input_frame_delay (on unless it starts with 0; absent = off),
  // desktop SM3DL_INPUT_FRAME_DELAY=1; the comparison cycle's
  // "framedelay" and the settings menu turn it.
  static const bool inputFrameDelayConfigured = [] {
#if defined(__SWITCH__)
    if (std::FILE *file = std::fopen("sdmc:/switch/sm3dl/config/input_frame_delay", "rb")) {
      const int first = std::fgetc(file);
      std::fclose(file);
      return first != '0';
    }
    return false;
#else
    const char *value = std::getenv("SM3DL_INPUT_FRAME_DELAY");
    return value != nullptr && value[0] == '1';
#endif
  }();
  static Sm3dlNativeGame::InputFrameDelay inputFrameDelay;
  double inputFrameDelayMs = 0.0;
  if (inputFrameDelayConfigured != Fast::PicaAbCycle::Toggled(Fast::PicaAbCycle::kFrameDelay)) {
    inputFrameDelayMs = inputFrameDelay.NextDelayMs();
    if (inputFrameDelayMs >= 0.5) {
      std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int64_t>(inputFrameDelayMs * 1000.0)));
    } else {
      inputFrameDelayMs = 0.0;
    }
  }
  inputFrameDelayTotalMs += inputFrameDelayMs;
  const auto inputPhaseStart = std::chrono::steady_clock::now();
  // F5 saves the game moment and F8 loads the last state; with Shift, the
  // settings are saved beside it / applied from it.
  const bool quickSaveKeyDown = window.IsKeyDown(Ship::KbScancode::LUS_KB_F5);
  const bool quickLoadKeyDown = window.IsKeyDown(Ship::KbScancode::LUS_KB_F8);
  const bool shiftDown = window.IsKeyDown(Ship::KbScancode::LUS_KB_SHIFT) ||
                         window.IsKeyDown(Ship::KbScancode::LUS_KB_RSHIFT);
  if (quickLoadKeyDown && !quickLoadKeyWasDown) {
    savestateLibrary->Request(
        {Sm3dlNativeGame::SavestateRequestKind::Load, shiftDown, {}});
  } else if (quickSaveKeyDown && !quickSaveKeyWasDown) {
    savestateLibrary->Request(
        {Sm3dlNativeGame::SavestateRequestKind::Save, shiftDown, {}});
  }
  quickSaveKeyWasDown = quickSaveKeyDown;
  quickLoadKeyWasDown = quickLoadKeyDown;
  const bool pictureInPictureKeyDown =
      window.IsKeyDown(Ship::KbScancode::LUS_KB_F7);
  if (pictureInPictureKeyDown && !bottomScreenPictureInPictureKeyWasDown)
    bottomScreenPictureInPictureVisible = !bottomScreenPictureInPictureVisible;
  bottomScreenPictureInPictureKeyWasDown = pictureInPictureKeyDown;
  bool nativeFrontendTouchEnabled = ResolveNativeA32TouchInputEnabled(
      process.Memory(), uiLifecycleBridge,
      nativeCandidateDispatch.TopScreenUiProfile);
  uint32_t topScreenNativeGameMode = UINT32_MAX;
  const bool topScreenGameplayInputMode =
      process.Memory().Read32(kNativeGameMode, &topScreenNativeGameMode) &&
      Sm3dlNativeGame::IsTopScreenGameplayInputMode(topScreenNativeGameMode);
  picaCompositionDomain =
      topScreenGameplayInputMode
          ? Sm3dlNativeGame::Sm3dlPicaCompositionDomain::Scene
          : Sm3dlNativeGame::Sm3dlPicaCompositionDomain::Unknown;
  bool topScreenStartRoutingEligible =
      uiLifecycleBridge.NativeGameplayPresentationActive() &&
      topScreenGameplayInputMode &&
      Sm3dlNativeGame::IsTopScreenStartRoutingMode(topScreenNativeGameMode);
  Sm3dlNativeGame::NativeAimProfileTransform aimProfileTransform;
  if (nativeCandidateDispatch.TopScreenUiProfile) {
    const auto topScreenAim =
        Sm3dlNativeGame::ResolveTopScreenCStickAimPolicy(
            activeTopScreenConfig);
    aimProfileTransform.RightStickScale = topScreenAim.SpeedMultiplier;
    aimProfileTransform.RightStickSmoothingCoefficient =
        Sm3dlNativeGame::ResolveTopScreenCStickSmoothingCoefficient(
            activeTopScreenConfig.FreeCameraSmoothing);
    aimProfileTransform.RightStickInvertX = topScreenAim.InvertX;
    aimProfileTransform.RightStickInvertY = topScreenAim.InvertY;
  }
  const bool hostGuiVisible =
      gui->GetMenuOrMenubarVisible() || gui->GetAnyGuiWindowVisible();
  // A click on a generic title's lower-screen picture-in-picture is its touch.
  const bool lowerScreenPictureInPicture =
      titleProfile.BottomScreenPictureInPicture &&
      bottomScreenPictureInPictureVisible;
  // One screen: the whole upper image takes touches for the lower screen.
  const bool singleScreenTouch = static_cast<bool>(singleScreenTouchMapper);
  Sm3dlNativeGame::SettingsMenuRuntime::BeginHostFrame(runFrameCount);
  auto physicalInputFrame =
      PollNativeA32Input(window,
                         nativeFrontendTouchEnabled || lowerScreenPictureInPicture ||
                             singleScreenTouch,
                         hostGuiVisible,
                         nativeCandidateDispatch.TopScreenUiProfile,
                         activeTopScreenConfig.FreeCameraEnabled,
                         *controlConfigRuntime, aimProfileTransform,
                         presentationElapsedSeconds,
                         guestRefreshesDue != 0U,
                         nativeControlPollingState,
                         WidescreenMenuCornersActive(),
                         lowerScreenPictureInPicture,
                         singleScreenTouch ? &singleScreenTouchMapper : nullptr);
  // Each change made in the settings menu goes into logs/perf.txt, so a log
  // shows which settings a stretch of play had.
  for (const auto &menuLine : Sm3dlNativeGame::SettingsMenuRuntime::TakeLogLines()) {
    std::fprintf(stderr, "SM3DL_SETTINGS_MENU host_frames=%llu %s\n",
                 static_cast<unsigned long long>(runFrameCount), menuLine.c_str());
    std::string line = "menu host_frames=" + std::to_string(runFrameCount) + " " + menuLine + "\n";
    if (perfWriter.has_value()) {
      (void)perfWriter->Push(std::move(line));
    }
  }
  if (physicalInputFrame.Exit || devLabQuit) {
    if (devLabQuit) scriptedExit = true;
    window.Close();
    return false;
  }
  // Developer qualification: scheduled settings take the F1 commit path
  // (applied, not persisted) before this frame is rendered.
  for (const auto *step : graphicsSettingsSchedule.TakeDue(runFrameCount)) {
    auto &graphicsSettings = Fast::Sm3dl::GraphicsSettingsRuntime::Instance();
    const auto current = graphicsSettings.Snapshot();
    const auto decoded = Fast::Sm3dl::DeserializeGraphicsSettings(
        Sm3dlNativeGame::MergeScheduledGraphics(
            Fast::Sm3dl::SerializeGraphicsSettings(current), step->Graphics),
        current);
    const auto applied = graphicsSettings.Apply(decoded.Value, false);
    std::fprintf(stderr,
                 "SM3DL_GRAPHICS_SETTINGS_SCHEDULE frame=%u accepted=%d "
                 "decode_issues=%zu apply_issues=%zu\n",
                 step->Frame, applied.Accepted() ? 1 : 0,
                 decoded.Issues.size(), applied.Issues.size());
    if (decoded.UnsupportedFutureVersion || !applied.Accepted())
      throw std::runtime_error(
          "graphics settings schedule step at frame " +
          std::to_string(step->Frame) + " was rejected");
  }
  if (!inputTimeline.Enabled()) {
    const uint32_t start = Sm3dlNativeGame::NativeA32HidButtonMask(
        Sm3dlNativeGame::NativeA32HidButton::Start);
    const bool physicalStartHeld =
        (physicalInputFrame.Hid.Buttons & start) != 0U;
    Sm3dlNativeGame::ObserveNativeA32PolledButton(
        physicalStartHeld, nativeCandidateDispatch.StartButtonLatch);
    Sm3dlNativeGame::ReleaseTopScreenStartRoutingLatch(
        physicalStartHeld, nativeCandidateDispatch.TopScreenStartRouting);
  }
  Sm3dlNativeGame::NativeA32InputFrame inputFrame;
  phaseTiming.InputPollSeconds += SecondsSince(inputPhaseStart);
  const auto rendererFrameStart = std::chrono::steady_clock::now();
  CpuProbe::Scope cpuRendererStart(CpuProbe::Phase::RendererStart);
  const auto beginRendererFrame = [&, width, height,
                                   presentationSerial =
                                       presentationFrameCount] {
    api.UpdateFramebufferParameters(0, width, height, 1, false, true, true,
                                    true);
    if (titleRenderBackend != nullptr) {
      // Display settings are window operations: applied only by a frame
      // begun on the window's thread.
      titleRenderBackend->SetPresentationSettingsHeld(
          !renderStream.InSynchronousCommand());
    }
    api.StartFrame();
    rendererFrameSkipped = !api.HasActiveFrame();
    if (rendererFrameSkipped) {
      rendererFrameWasInactive.store(true);
      return;
    }
    Fast::ResetDeferredGuiReplay();
    picaPresentationScheduler.BeginPresentation(presentationSerial);
    api.StartDrawToFramebuffer(0, 1.0F);
    api.SetClearColor(0.0F, 0.0F, 0.0F, 1.0F);
    api.ClearFramebuffer(true, true);
    api.SetViewport(0, 0, static_cast<int>(width), static_cast<int>(height));
    api.SetScissor(0, 0, static_cast<int>(width), static_cast<int>(height));
  };
  // A frame begin may recreate targets (and so read back GPU copies into
  // guest memory) after a resize or a graphics settings change, may apply
  // display settings (window operations), and an inactive frame must not
  // advance the guest: those begin synchronously, on this thread.
  // Otherwise the guest goes on while the renderer finishes the previous
  // frame.
  const auto renderSettings = Fast::Sm3dl::GraphicsSettingsRuntime::Instance()
                                  .SnapshotWithRevision()
                                  .Revision;
  const bool renderNativePresentation =
      Fast::Sm3dl::GraphicsSettingsRuntime::Instance()
          .NativePresentationOverrideActive();
  const bool presentationTransactionActive =
      Fast::Sm3dl::GraphicsSettingsRuntime::Instance()
          .PresentationStatus()
          .Phase != Fast::Sm3dl::PresentationTransactionPhase::Idle;
  const bool previousRendererFrameInactive =
      rendererFrameWasInactive.exchange(false);
  const bool synchronousFrameBegin =
      renderStream.CurrentMode() ==
          Sm3dlNativeGame::NativeRenderCommandStream::Mode::Inline ||
      presentationTransactionActive || previousRendererFrameInactive ||
      width != guestFrameBeginWidth ||
      height != guestFrameBeginHeight ||
      renderSettings != guestFrameBeginSettings ||
      renderNativePresentation != guestFrameBeginNativePresentation;
  guestFrameBeginWidth = width;
  guestFrameBeginHeight = height;
  guestFrameBeginSettings = renderSettings;
  guestFrameBeginNativePresentation = renderNativePresentation;
  bool rendererFrameActive = true;
  if (synchronousFrameBegin) {
    renderStream.Run(beginRendererFrame);
    // The renderer is idle after Run: its frame state is readable.
    rendererFrameActive = !rendererFrameSkipped;
  } else {
    renderStream.Submit(beginRendererFrame);
  }
  if (!rendererFrameActive) {
    // A minimized or changing surface is not a guest/PICA failure. Keep events
    // and UI balanced, but do not consume guest time without an acquired frame.
    if (!presentationScheduler.Restore(presentationStateBeforeFrame, &error)) {
      throw std::runtime_error("cannot restore suspended presentation clock: " + error);
    }
    gui->EndDraw();
    renderStream.Submit([&] { window.EndFrame(); }, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    renderStream.Submit([&] { realtimePacer.ResetDeadline(); });
    lastPresentationTime = std::chrono::steady_clock::now();
    return true;
  }
  const auto preparationStatus = programPreparation != nullptr
      ? programPreparation->PreparationStatus()
      : Fast::Renderer3ds::PicaPreparationStatus{};
  if (preparationScreen.HoldsGuest(preparationStatus,
                                   std::chrono::steady_clock::now())) {
    // The guest waits for the initial preparation: its clock does not run
    // and the frame shows the progress instead of a game image.
    if (!presentationScheduler.Restore(presentationStateBeforeFrame, &error)) {
      throw std::runtime_error("cannot restore the presentation clock during preparation: " + error);
    }
    preparationScreen.Draw(preparationStatus);
    gui->EndDraw();
    renderStream.Submit([&] { window.EndFrame(); }, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    renderStream.Submit([&] { realtimePacer.ResetDeadline(); });
    lastPresentationTime = std::chrono::steady_clock::now();
    lastCompletedFrameTime = lastPresentationTime;
    return true;
  }
  phaseTiming.RendererFrameStartSeconds += SecondsSince(rendererFrameStart);
  cpuRendererStart.Stop();
  phaseTiming.FrameStartSeconds += SecondsSince(phaseStart);
  // Half-step presents: a refresh the previous pass paused is finished
  // first (its input and services were set when it started). While the mode
  // is active such a pass then runs at most the one refresh that follows,
  // and a pass that did not finish one may pause a refresh it starts.
  const auto hostFrameGuestStart = std::chrono::steady_clock::now();
  const bool continuedGuestRefresh = guestRefreshInterrupted;
  uint32_t guestRefreshesRunThisPass = 0U;
  if (continuedGuestRefresh) {
    ++guestRefreshesRunThisPass;
    Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::GuestRefresh);
    RunGuestRefresh(hostFrameGuestStart, /*loadBoostCatchingUp=*/true);
    ++frameCount;
  }
  uint32_t guestRefreshesThisPass = guestRefreshesDue;
  if (continuedGuestRefresh && halfStepPresents.Active()) {
    guestRefreshesThisPass = std::min<uint32_t>(guestRefreshesThisPass, 1U);
  }
  // Any refresh of such a pass may be paused: a pass often starts with the
  // short refresh that follows a step, and the step's refresh comes second.
  const bool halfStepPass = !continuedGuestRefresh && halfStepPresents.Active();
  const bool loadBoostCatchingUp =
      continuedGuestRefresh || guestRefreshesThisPass > 1U;
  const uint32_t guestRefreshIterations =
      std::max<uint32_t>(1U, guestRefreshesThisPass);
  for (uint32_t guestRefreshIndex = 0;
       guestRefreshIndex < guestRefreshIterations; ++guestRefreshIndex) {
    const bool advanceGuest = guestRefreshIndex < guestRefreshesThisPass;
    bool presentHostFrame =
        guestRefreshIndex + 1U == guestRefreshIterations;
    if (advanceGuest) {
      if (!SampleGuestRefreshInput(
              guestRefreshIndex,
              nativeFrontendTouchEnabled,
              topScreenNativeGameMode,
              topScreenStartRoutingEligible,
              physicalInputFrame,
              inputFrame)) {
        break;
      }
      if (!UpdateGuestServicesForRefresh(topScreenStartRoutingEligible, inputFrame)) {
        break;
      }
      Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::GuestRefresh);
      halfStepArmed = halfStepPass;
      RunGuestRefresh(hostFrameGuestStart, loadBoostCatchingUp);
      halfStepArmed = false;
      ++guestRefreshesRunThisPass;
      // Paused: this pass presents now and runs nothing more.
      if (guestRefreshInterrupted) presentHostFrame = true;
    }
    // Deferred DSP frames go into the renderer wait when there is one
    // (tour24: after the presentation they delayed the next host frame).
    if (deferredDspAudioFrames != 0U && renderStream.FrameSlotsFull()) {
      ++dspAudioInRenderWait;
      DeliverDspAudioFrames(std::exchange(deferredDspAudioFrames, 0U));
    }
    if (presentHostFrame) {
      Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::PresentVisual);
      PresentVisualFrame(presentationElapsedSeconds, visualInterpolationAlpha);
    }
    // A paused refresh is counted by the pass that finishes it.
    const bool refreshPaused = advanceGuest && guestRefreshInterrupted;
    frameCount += advanceGuest && !refreshPaused ? 1U : 0U;
    if (refreshPaused) break;
    // The game's right-eye draw list (ctr_right_eye_skip.h): switched off
    // while config/skip_right_eye (desktop SM3DL_SKIP_RIGHT_EYE=1) asks
    // for it, turned around by the comparison cycle's "righteye", and left on
    // while the title demo's sway takes the right eye's camera.
    if (advanceGuest) UpdateRightEyeSkip(process.Memory(), frameCount);
#if !defined(__SWITCH__)
    // Desktop investigation aids (guest memory by value):
    // SM3DL_GUEST_FLOAT_SCAN="<float>:<guest frame>" prints the guest
    // addresses that hold that float at that frame;
    // SM3DL_GUEST_FLOAT_POKE="<hex address>:<float>,..." writes those
    // floats every guest frame.
    if (advanceGuest) {
      static const char* const scan = std::getenv("SM3DL_GUEST_FLOAT_SCAN");
      static const char* const poke = std::getenv("SM3DL_GUEST_FLOAT_POKE");
      if (scan != nullptr) {
        float wanted = 0.0F;
        unsigned long atFrame = 0;
        if (std::sscanf(scan, "%f:%lu", &wanted, &atFrame) == 2 && frameCount == atFrame) {
          uint32_t bits = 0;
          std::memcpy(&bits, &wanted, sizeof(bits));
          size_t found = 0;
          for (const auto [first, last] : {std::pair<uint32_t, uint32_t>{0x00100000U, 0x00800000U},
                                           std::pair<uint32_t, uint32_t>{0x08000000U, 0x10000000U},
                                           std::pair<uint32_t, uint32_t>{0x14000000U, 0x1C000000U}}) {
            for (uint32_t page = first; page < last; page += 0x1000U) {
              if (!process.Memory().IsMapped(page, 0x1000U)) continue;
              const auto bytes = process.Memory().SynchronousReadView(page, 0x1000U);
              for (size_t offset = 0; offset + 4U <= bytes.size(); offset += 4U) {
                uint32_t word = 0;
                std::memcpy(&word, bytes.data() + offset, sizeof(word));
                if (word == bits && ++found <= 400U) {
                  std::fprintf(stderr, "SM3DL_GUEST_FLOAT_SCAN 0x%08X\n",
                               page + static_cast<uint32_t>(offset));
                }
              }
            }
          }
          std::fprintf(stderr, "SM3DL_GUEST_FLOAT_SCAN frame=%lu value=%g found=%zu\n", atFrame,
                       static_cast<double>(wanted), found);
        }
      }
      if (poke != nullptr) {
        const char* cursor = poke;
        while (*cursor != '\0') {
          unsigned address = 0;
          float value = 0.0F;
          int consumed = 0;
          if (std::sscanf(cursor, "%x:%f%n", &address, &value, &consumed) != 2) break;
          uint32_t valueBits = 0;
          std::memcpy(&valueBits, &value, sizeof(valueBits));
          (void)process.Memory().WriteHost<uint32_t>(address, valueBits);
          cursor += consumed;
          if (*cursor == ',') ++cursor;
        }
      }
    }
#endif
  }
  if (deferredDspAudioFrames != 0U) {
    Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::GuestRefresh);
    DeliverDspAudioFrames(std::exchange(deferredDspAudioFrames, 0U));
  }

  if (launch.ExtendedDiagnostics) {
    inputConsumerDiagnostics.Observe(process.Memory(), frameCount);
  }

  Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::UiSubmit);
  for (std::size_t subsystemIndex = 0;
       subsystemIndex < sm3dl::ui::kUiSubsystemCount; ++subsystemIndex) {
    const auto subsystem =
        static_cast<sm3dl::ui::UiSubsystem>(subsystemIndex);
    const bool topScreenProfile =
        launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen;
    if (topScreenProfile &&
        subsystem != sm3dl::ui::UiSubsystem::GameplayHud &&
        subsystem != sm3dl::ui::UiSubsystem::TouchControls) {
      continue;
    }
    const bool topScreenPresentation = topScreenProfile;
    if (!topScreenPresentation && !uiLifecycleBridge.Runtime()
                                       .PlanFrame(subsystem)
                                       .run_host_presentation) {
      continue;
    }
    auto primitives =
        topScreenPresentation
            ? uiLifecycleBridge.BuildTopScreenPresentation(subsystem)
            : uiLifecycleBridge.BuildShadowPresentation(subsystem);
    if (topScreenPresentation &&
        subsystem == sm3dl::ui::UiSubsystem::GameplayHud) {
      Sm3dlNativeGame::AppendTopScreenFreeCameraOptionPresentation(
          nativeCandidateDispatch.TopScreenCamera.Camera, primitives);
    }
    if (topScreenPresentation && subsystem == sm3dl::ui::UiSubsystem::TouchControls) {
      ocarinaText.Append(primitives);
    }
    if (topScreenPresentation) {
      lastTopScreenPrimitivesBySubsystem[subsystemIndex] = primitives;
    }
    const auto canvasMode =
        topScreenPresentation
            ? sm3dl::ui::N64UiCanvasMode::NativeTopScreen400x240
            : sm3dl::ui::N64UiCanvasMode::Widescreen16x9;
    // Texture payloads are read from guest memory here; the renderer
    // only uploads them.
    auto preparedTextures = n64UiRenderer.PrepareTextures(primitives);
    renderStream.Submit([&, primitives = std::move(primitives), width,
                         height, canvasMode,
                         prepared = std::move(preparedTextures)]() mutable {
      if (rendererFrameSkipped) {
        n64UiRenderer.Stage(std::move(prepared));
        return;
      }
      struct UiCost {
        double &Total;
        std::chrono::steady_clock::time_point Start =
            std::chrono::steady_clock::now();
        ~UiCost() { Total += SecondsSince(Start) * 1000.0; }
      } uiCost{renderFrameCpuMs};
      if (!n64UiRenderer.Render(primitives, width, height, canvasMode,
                                std::move(prepared), &renderError)) {
        throw std::runtime_error("integrated N64 UI presentation failed: " +
                                 renderError);
      }
    });
  }

  Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::PresentSubmit);
  phaseStart = std::chrono::steady_clock::now();
  CpuProbe::Scope cpuPresent(CpuProbe::Phase::Present);
  Fast::Renderer3ds::SlowStepTrace presentSteps("present");
  // The first frames render under the preparation screen.
  preparationScreen.Draw(preparationStatus);
  gui->EndDraw();
  presentSteps.Mark("gui_end_draw");
  // config/fps60_pair: a pass that ran a whole game step (both of its
  // refreshes, because the step takes longer than one display period)
  // presents two pictures from the render thread: the step picture, and one
  // display period later the in-between picture of the transition this step
  // prepared. The game thread runs the next step meanwhile, so a step has
  // two display periods instead of one before in-between pictures are lost.
  const bool pairPass =
      fps60PairPresents && guestInterpolationEnabled && !earlyFrameSlot &&
      hostFrameCompletedStep && guestRefreshesRunThisPass >= 2U &&
      !guestRefreshInterrupted && !halfStepPresents.Active() &&
      hostArgs.FixedDeltaSeconds <= 0.0;
  const uint64_t submitWaitBefore = renderStream.GetWaitStats().SubmitWaitNanoseconds;
  renderStream.Submit([&, width, height,
                       presentationSerial = presentationFrameCount,
                       spikeGuestFrame = frameCount,
                       pollTime = inputPhaseStart,
                       cadenceThirtyPair, pairPass,
                       pairElapsedSeconds = presentationElapsedSeconds,
                       forcedScreenshot = std::exchange(pendingForcedScreenshot, {})] {
    if (!forcedScreenshot.empty()) screenshotState.ForcedPath = forcedScreenshot;
    if (rendererFrameSkipped) {
      capturedTemporalSample.reset();
      window.EndFrame();
      retiredVisualFrame.reset();
      realtimePacer.ResetDeadline();
      ObserveFrameSpike(0U, false, 0.0, spikeGuestFrame, true);
      return;
    }
    MaybeWriteFramebufferScreenshot(
        hostArgs, api, width, height,
        static_cast<uint32_t>(presentationSerial), screenshotState,
        capturedTemporalSample ? &*capturedTemporalSample : nullptr);
    capturedTemporalSample.reset();
    const uint8_t presentedKind = renderFrameKind;
    FinishRenderFrameCost();
    const auto waitStart = std::chrono::steady_clock::now();
    CpuProbe::Scope cpuPacing(CpuProbe::Phase::Pacing);
    Fast::GlPerf::Mark(Fast::GlPerf::Stage::Pacing);
    // Locked 30: a step two periods after the previous picture, and a late
    // one rebases the clock (hold 3 then 2, 2... instead of 3 then 1).
    const bool thirtyStep =
        cadenceThirtyPair &&
        presentedKind ==
            static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Step);
    {
      Sm3dlNativeGame::HangWatch::StageScope hangPacer(
          Sm3dlNativeGame::HangWatch::Stage::RenderPacer);
      if (earlyFrameSlot) {
        struct EarlySlot {
          NativeA32WindowSession* Session;
          uint64_t Serial;
        } early{this, presentationSerial};
        realtimePacer.WaitForNextRefresh(
            thirtyStep ? 2U : 1U, thirtyStep,
            [](void* user, std::chrono::steady_clock::time_point deadline) {
              auto& slot = *static_cast<EarlySlot*>(user);
              slot.Session->PublishPresentationDeadline(slot.Serial, deadline);
              slot.Session->renderStream.ReleaseFrameSlot();
            },
            &early);
      } else {
        realtimePacer.WaitForNextRefresh(thirtyStep ? 2U : 1U, thirtyStep);
      }
    }
    cpuPacing.Stop();
    const double pacerWaitSeconds = SecondsSince(waitStart);
    rendererTiming->PacingWaitSeconds += pacerWaitSeconds;
    const auto swapStart = std::chrono::steady_clock::now();
    {
      Sm3dlNativeGame::HangWatch::StageScope hangSwap(
          Sm3dlNativeGame::HangWatch::Stage::RenderSwap);
      window.EndFrame();
    }
    // An acquire inside the swap (a frame that never drew to the window) is
    // not part of the next frame's render-thread time.
    (void)RenderWaitClock().Take();
    lastSwapMs = SecondsSince(swapStart) * 1000.0;
    ObservePresentCadence(presentedKind);
    ObserveFrameSpike(presentedKind, thirtyStep, pacerWaitSeconds * 1000.0,
                      spikeGuestFrame, false);
    retiredVisualFrame.reset();
    const bool stepPicture =
        presentedKind == static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Step);
    const bool pairing = pairPass && stepPicture && InBetweenVisualSampleReady();
    // With config/fps60_lead the step picture is the newest step itself;
    // with half lead (h) it is half way to it and the in-between slot shows it.
    const int leadMode = Sm3dlNativeGame::Sm3dlPicaVisualLeadMode();
    if (stepPicture && (pairing || !guestInterpolationEnabled)) {
      if (pairing && leadMode == 1) {
        inputLatency.InBetweenPresented(pollTime, std::chrono::steady_clock::now());
      } else {
        inputLatency.StepPresented(pollTime, pairing && leadMode == 0, std::chrono::steady_clock::now());
      }
    }
    if (pairing) {
      PresentPairedInBetweenPicture(width, height, presentationSerial + 1U,
                                    pairElapsedSeconds + 1.0 / 60.0,
                                    spikeGuestFrame);
      if (leadMode == 0) inputLatency.InBetweenPresented(pollTime, std::chrono::steady_clock::now());
      if (leadMode == 1) inputLatency.FullPresented(pollTime, std::chrono::steady_clock::now());
    }
  }, true);
  {
    const double submitWaitMs =
        static_cast<double>(renderStream.GetWaitStats().SubmitWaitNanoseconds - submitWaitBefore) / 1.0e6;
    inputFrameDelay.Observe(pairPass, submitWaitMs, inputFrameDelayMs);
    frameSlotWaitTotalMs += submitWaitMs;
#if !defined(__SWITCH__)
    // SM3DL_FRAME_DELAY_DEBUG=1: each pass's pair flag, wait and delay.
    static const bool frameDelayDebug = [] {
      const char *value = std::getenv("SM3DL_FRAME_DELAY_DEBUG");
      return value != nullptr && value[0] == '1';
    }();
    if (frameDelayDebug && runFrameCount % 30U == 0U) {
      std::fprintf(stderr, "SM3DL_FRAME_DELAY host_frames=%llu pair=%d refreshes=%u wait_ms=%.2f delay_ms=%.2f\n",
                   static_cast<unsigned long long>(runFrameCount), pairPass ? 1 : 0,
                   static_cast<unsigned>(guestRefreshesRunThisPass), submitWaitMs, inputFrameDelayMs);
    }
#endif
  }
  presentSteps.Mark("render_end_frame");
  picaSemanticTrace.RecordFrameBoundary(
      presentationFrameCount, frameCount, guestRefreshesDue != 0U);
  phaseTiming.PresentSeconds += SecondsSince(phaseStart);
  cpuPresent.Stop();
  ++presentationFrameCount;
  // The in-between picture of a pair has its own number (screenshots).
  if (pairPass) {
    ++presentationFrameCount;
    ++pairPassCount;
  }
  ++runFrameCount;
  Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::FrameEnd);
  if (guestProfiler.Active()) {
    // Perfil guest por amostragem de quadros: nos quadros medidos o perfil
    // recebe todos os blocos; nos outros volta o callback original com o
    // filtro de ganchos, e o jogo roda na velocidade normal.
    const bool sample = guestProfiler.OnHostFrame(runFrameCount);
    if (sample != guestProfilerInstalled && processStorage) {
      guestProfilerInstalled = sample;
      const bool forAll =
          launch.ProfileA32Blocks || widescreenProjection.TraceA32Blocks;
      if (sample) {
        processStorage->SetBlockEntryCallback(
            &Sm3dlNativeGame::GuestBlockProfiler::OnBlockEntry, &guestProfiler,
            std::vector<uint32_t>{});
        nativeCandidateDispatch.BlockEntry =
            &Sm3dlNativeGame::GuestBlockProfiler::OnBlockEntry;
        nativeCandidateDispatch.BlockEntryUser = &guestProfiler;
        nativeBlockEntryPcs = {};
      } else {
        processStorage->SetBlockEntryCallback(
            &ApplyNativeWidescreenProjectionPolicy, &widescreenProjection,
            forAll ? std::vector<uint32_t>{} : blockEntryHooks);
        nativeCandidateDispatch.BlockEntry = &ApplyNativeWidescreenProjectionPolicy;
        nativeCandidateDispatch.BlockEntryUser = &widescreenProjection;
        nativeBlockEntryPcs = forAll ? std::span<const uint32_t>{}
                                     : std::span<const uint32_t>{blockEntryHooks};
      }
      nativeCandidateDispatch.BlockEntryPcs = nativeBlockEntryPcs;
      nativeCandidateDispatch.MassAotBlockEntryFilter =
          Sm3dlNativeGame::BuildSm3dlMassAotPcFilter(nativeBlockEntryPcs,
                                                     nativeBlockEntryPcs.empty());
      guestProfiler.Interrupt();
    }
  }
#if !defined(__SWITCH__)
  // SM3DL_LATENCY_LOG=1: the input delay figures every 300 host frames.
  {
    static const bool latencyLog = [] {
      const char *value = std::getenv("SM3DL_LATENCY_LOG");
      return value != nullptr && value[0] == '1';
    }();
    // SM3DL_GX_LOG=1: the GX worker's counters every 300 host frames
    // (the console's perf.txt fields gx_jobs, gx_holds, gx_hold_refreshes).
    static const bool gxLog = [] {
      const char *value = std::getenv("SM3DL_GX_LOG");
      return value != nullptr && value[0] == '1';
    }();
    if (gxLog && runFrameCount % 300U == 0U && gxWorkerStorage.has_value() && gxWorkerStorage->Enabled()) {
      static Sm3dlNativeGame::NativePicaGxWorkerStats last{};
      const auto gx = gxWorkerStorage->Stats();
      static uint64_t lastResolves = 0U;
      const uint64_t resolves = Sm3dlNativeGame::NativeA32DeferredReadResolves();
      std::fprintf(stderr, "SM3DL_GX host_frames=%llu jobs=%llu work_ms=%.1f holds=%llu hold_refreshes=%llu deferred_resolves=%llu early=%llu\n",
                   static_cast<unsigned long long>(runFrameCount),
                   static_cast<unsigned long long>(gx.Jobs - last.Jobs),
                   static_cast<double>(gx.WorkNanoseconds - last.WorkNanoseconds) / 1.0e6,
                   static_cast<unsigned long long>(gx.Holds - last.Holds),
                   static_cast<unsigned long long>(gx.HoldRefreshes - last.HoldRefreshes),
                   static_cast<unsigned long long>(resolves - lastResolves),
                   static_cast<unsigned long long>(gx.EarlyReleases - last.EarlyReleases));
      last = gx;
      lastResolves = resolves;
    }
    if (latencyLog && runFrameCount % 300U == 0U) {
      const auto lag = inputLatency.Take();
      std::fprintf(stderr,
                   "SM3DL_LATENCY host_frames=%llu first_ms=%.1f first_max_ms=%.1f full_ms=%.1f "
                   "full_max_ms=%.1f samples=%zu frame_delay_ms=%.2f\n",
                   static_cast<unsigned long long>(runFrameCount), lag.FirstMedianMs, lag.FirstMaxMs,
                   lag.FullMedianMs, lag.FullMaxMs, lag.Samples, inputFrameDelayTotalMs / 300.0);
      inputFrameDelayTotalMs = 0.0;
    }
  }
#endif
#if defined(__SWITCH__)
  gSwitchRuntimeHostFrames = runFrameCount;
  gSwitchRuntimeGuestFrames = frameCount;
  Sm3dlNativeGame::Sm3dlWholeAotGcovFrame(runFrameCount);
  // Physical-console profile: every 150 host frames, append the rate and the
  // per-frame milliseconds of each phase over that window to logs/perf.txt.
  {
    static auto windowStart = std::chrono::steady_clock::now();
    static std::array<double, 15> windowValues{};
    static uint64_t windowHostFrames = 0U;
    static uint64_t windowGuestFrames = 0U;
    if (runFrameCount - windowHostFrames >= 150U) {
      Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::PerfWindow);
      const auto now = std::chrono::steady_clock::now();
      const double seconds = std::chrono::duration<double>(now - windowStart).count();
      const auto values = phaseTiming.Values();
      const uint64_t hostFrames = runFrameCount - windowHostFrames;
      static constexpr std::array<const char*, 15> kNames{
          "guest", "frame_start", "host_frame_start", "input", "renderer_frame_start",
          "dsp_mix", "audio_out", "pica_submit", "pica_plan", "pica_backend",
          "pica_diag", "visual_present", "visual_replay", "present", "pacing_wait"};
      // The line is built in memory and written in one piece: by the
      // service thread (config/offload_perf) or here, as before.
      const auto perfLineStart = std::chrono::steady_clock::now();
      std::ostringstream perf;
      perf << "host_frames=" << runFrameCount << " fps=" << (hostFrames / seconds)
           << " guest_fps=" << ((frameCount - windowGuestFrames) / seconds) << " ms/frame:";
      for (size_t index = 0; index < values.size(); ++index) {
        perf << ' ' << kNames[index] << '='
             << ((values[index] - windowValues[index]) * 1000.0 / hostFrames);
      }
      perf << " guest_in_pica=" << phaseTiming.GuestInsidePicaSubmitSeconds
           << " total_ms=" << (seconds * 1000.0 / hostFrames);
      // Half-step presents (config/fps60_half_step): active now, and the
      // refreshes paused in this window. GX worker (config/gx_worker): its
      // requests, its frontend time and the game thread's waits for it, per
      // host frame.
      {
        static uint64_t windowHalfStepPauses = 0U;
        static uint64_t windowPairPictures = 0U;
        const uint64_t pairPictures =
            pairPresentedPictures.load(std::memory_order_relaxed);
        perf << " pair=" << (fps60PairPresents ? 1 : 0)
             << " pair_pictures=" << (pairPictures - windowPairPictures)
             << " pictures_fps="
             << ((hostFrames + static_cast<double>(pairPictures -
                                                    windowPairPictures)) /
                 seconds);
        windowPairPictures = pairPictures;
        perf << " half_step=" << (halfStepPresents.Active() ? 1 : 0)
             << " half_step_pauses=" << (halfStepPauses - windowHalfStepPauses)
             << " load_boosted=" << loadBoost.TotalBoostedRefreshes()
             << " cpu_boost_load=" << (loadCpuBoostApplied ? 1 : 0)
             << " cpu_boost_switches=" << loadCpuBoostSwitches;
        windowHalfStepPauses = halfStepPauses;
        if (gxWorkerStorage.has_value() && gxWorkerStorage->Enabled()) {
          static Sm3dlNativeGame::NativePicaGxWorkerStats windowGx{};
          const auto gx = gxWorkerStorage->Stats();
          perf << " gx_jobs=" << (gx.Jobs - windowGx.Jobs) << " gx_work_ms="
               << (static_cast<double>(gx.WorkNanoseconds - windowGx.WorkNanoseconds) / 1.0e6 / hostFrames)
               << " gx_wait_ms="
               << (static_cast<double>(gx.WaitNanoseconds - windowGx.WaitNanoseconds) / 1.0e6 / hostFrames)
               << " gx_holds=" << (gx.Holds - windowGx.Holds)
               << " gx_hold_refreshes=" << (gx.HoldRefreshes - windowGx.HoldRefreshes)
               << " gx_hold_early=" << (gx.EarlyReleases - windowGx.EarlyReleases);
          {
            const auto &eye = rightEyeSkip.GetStats();
            perf << " right_eye_skip=" << (eye.Skipping ? 1 : 0) << " right_eye_writes=" << eye.Writes
                 << " right_eye_scans=" << eye.Scans;
          }
          windowGx = gx;
          // Reads that fetched a deferred range (the event the hold guards
          // against; config/gx_hold_early assumes it stays rare).
          static uint64_t windowResolves = 0U;
          const uint64_t resolves = Sm3dlNativeGame::NativeA32DeferredReadResolves();
          perf << " deferred_resolves=" << (resolves - windowResolves);
          windowResolves = resolves;
        }
      }
      // Clocks of this window (sys-clk IPC, read only; -1 when unknown): one
      // IPC per window, after `now`, so it is not billed to this window.
      {
        Sm3dlNativeGame::HangWatch::StageScope hangClocks(
            Sm3dlNativeGame::HangWatch::Stage::PerfClocks);
        perf << ' ' << Sm3dlNativeGame::SwitchClockPerfSummary();
      }
      if (hostAudioStream != nullptr) {
        perf << ' ' << hostAudioStream->PerfSummary();
      }
      // Plan builds off the guest thread (deferred planning): ms per host
      // frame on the plan worker and on the render thread / dependency
      // flushes ("late": the worker had not reached them yet).
      {
        static Sm3dlNativeGame::Sm3dlPicaDeferredPlanStats windowPlanStats{};
        const auto planStats = picaPlanBuilder.Stats();
        const auto perFrameMs = [&](uint64_t now, uint64_t before) {
          return static_cast<double>(now - before) / 1.0e6 / hostFrames;
        };
        perf << " pica_plan_deferred=" << (picaPlanBuilder.Deferred() ? 1 : 0)
             << " plan_worker=" << (picaPlanBuilder.WorkerEnabled() ? 1 : 0)
             << " plan_worker_ms="
             << perFrameMs(planStats.WorkerBuildNanoseconds,
                           windowPlanStats.WorkerBuildNanoseconds)
             << " plan_late_ms="
             << perFrameMs(planStats.ConsumerBuildNanoseconds,
                           windowPlanStats.ConsumerBuildNanoseconds)
             << " plan_late_draws="
             << (planStats.ConsumerBuilds - windowPlanStats.ConsumerBuilds)
             << " plan_serial_ms="
             << perFrameMs(planStats.SerialBuildNanoseconds,
                           windowPlanStats.SerialBuildNanoseconds)
             // Must stay small and constant (recycled batches).
             << " plan_batches_live=" << planStats.LiveBatches
             << " plan_batches_queued=" << planStats.QueuedBatches
             << " plan_batches_allocated=" << planStats.AllocatedBatches
             // Build-mutex contention, ms per host frame and count: render
             // thread (resolves) and worker; resolve_locks = acquisitions by
             // the resolves (runs of up to 32 draws, not one per draw).
             << " plan_lock_wait_render_ms="
             << perFrameMs(planStats.ConsumerLockWaitNanoseconds,
                           windowPlanStats.ConsumerLockWaitNanoseconds)
             << " plan_lock_waits_render="
             << (planStats.ConsumerLockWaits - windowPlanStats.ConsumerLockWaits)
             << " plan_lock_wait_worker_ms="
             << perFrameMs(planStats.WorkerLockWaitNanoseconds,
                           windowPlanStats.WorkerLockWaitNanoseconds)
             << " plan_resolve_locks="
             << (planStats.ConsumerLocks - windowPlanStats.ConsumerLocks)
             << " plan_worker_idle_ms="
             << perFrameMs(planStats.WorkerIdleNanoseconds,
                           windowPlanStats.WorkerIdleNanoseconds);
        windowPlanStats = planStats;
      }
      // Waits between threads, ms per host frame: the guest blocked by the
      // frames-in-flight limit (renderer behind) or in Drain/Run (synchronous
      // renderer work), the render thread without commands (guest behind),
      // and the pacer's tail (spin = busy-wait, oversleep = woke late).
      {
        static Sm3dlNativeGame::NativeRenderCommandStream::WaitStats previousWaits{};
        static Sm3dlNativeGame::NativePacerTailCounters previousTail{};
        const auto waits = renderStream.GetWaitStats();
        const auto tail = realtimePacer.TailCounters();
        const auto perFrameMs = [&](uint64_t now, uint64_t before) {
          return static_cast<double>(now - before) / 1.0e6 / hostFrames;
        };
        perf << " sync: guest_wait_frames_ms="
             << perFrameMs(waits.SubmitWaitNanoseconds, previousWaits.SubmitWaitNanoseconds)
             << " guest_wait_frames_n=" << (waits.SubmitWaits - previousWaits.SubmitWaits)
             << " guest_wait_drain_ms="
             << perFrameMs(waits.DrainWaitNanoseconds, previousWaits.DrainWaitNanoseconds)
             << " guest_wait_drain_n=" << (waits.DrainWaits - previousWaits.DrainWaits)
             << " render_idle_ms="
             << perFrameMs(waits.WorkerIdleNanoseconds, previousWaits.WorkerIdleNanoseconds)
             << " signals_skipped=" << (waits.SkippedNotifies - previousWaits.SkippedNotifies)
             << " pacer_spin_ms="
             << perFrameMs(tail.SpinNanoseconds, previousTail.SpinNanoseconds)
             << " pacer_oversleep_ms="
             << perFrameMs(tail.OversleepNanoseconds, previousTail.OversleepNanoseconds)
             << " pacer_oversleep_max_ms="
             << static_cast<double>(realtimePacer.TakeMaximumOversleepNanoseconds()) / 1.0e6
             << " early_slot=" << (earlyFrameSlot ? 1 : 0)
             << " early_slot_releases="
             << (waits.EarlyFrameSlotReleases - previousWaits.EarlyFrameSlotReleases)
             << " early_slot_clock_frames=" << earlySlotClockFrames
             << ' ' << Sm3dlNativeGame::SwitchThreadPerfSummary()
             // Hang watchdog (logs/hang.txt): on, and reports written.
             << " hang_wd=" << (Sm3dlNativeGame::HangWatch::Running() ? 1 : 0)
             << " hang_reports=" << Sm3dlNativeGame::HangWatch::ReportsWritten();
#if defined(__SWITCH__)
        // Guard pages (config/guard_alloc): blocks made, live, quarantined.
        if (const auto guard = Sm3dlNativeGame::GuardAlloc::CurrentStats(); guard.Enabled) {
          perf << " guard_alloc=1 guard_made=" << guard.Guarded
               << " guard_live=" << guard.Live
               << " guard_quarantine=" << guard.Quarantined
               << " guard_fallbacks=" << guard.Fallbacks
               << " guard_skipped=" << guard.Skipped
               << " guard_canary=" << (guard.Canary ? 1 : 0)
               << " guard_canary_hits=" << guard.CanaryHits
               << " guard_double_frees=" << guard.DoubleFrees;
        }
#endif
        previousWaits = waits;
        previousTail = tail;
      }
      // Paced interpolation (config/fps60) and frame costs: frames of each
      // kind in the window, their GPU ms (GL_TIMESTAMP; gpu_timer=0 until
      // the clock is calibrated) and render-thread ms, the governor's level
      // and estimates, and the native replays skipped.
      {
        static NativeA32WindowSession::InterpolationPerfCounters previous{};
        NativeA32WindowSession::InterpolationPerfCounters current;
        {
          std::lock_guard lock(interpolationPerfMutex);
          current = interpolationPerf;
        }
        const auto frames = [&](size_t kind) {
          return current.Frames[kind] - previous.Frames[kind];
        };
        {
          // Controller read to swap (sm3dl_native_input_latency.h).
          const auto lag = inputLatency.Take();
          perf << " lag: lag_first_ms=" << lag.FirstMedianMs << " lag_first_max_ms=" << lag.FirstMaxMs
               << " lag_full_ms=" << lag.FullMedianMs << " lag_full_max_ms=" << lag.FullMaxMs
               << " lag_samples=" << lag.Samples
               << " frame_delay_ms=" << inputFrameDelayTotalMs / static_cast<double>(hostFrames)
               << " slot_wait_ms=" << frameSlotWaitTotalMs / static_cast<double>(hostFrames);
          inputFrameDelayTotalMs = 0.0;
          frameSlotWaitTotalMs = 0.0;
        }
        perf << " interp: pacing=" << (interpolationPacingOptions.KeepGameSpeed ? 1 : 0)
             << " interp_scale=" << current.ReducedScale
             << " level=" << Sm3dlNativeGame::InterpolatedSampleLevelName(
                    static_cast<Sm3dlNativeGame::InterpolatedSampleLevel>(current.Level))
             << " step_frames=" << frames(1)
             << " interp_frames=" << frames(2)
             << " interp_reduced=" << frames(3)
             << " interp_dropped=" << frames(4)
             << " other_frames=" << frames(0)
             << " reduced_refused=" << (current.ReducedRefused - previous.ReducedRefused)
             << " repeat_fallbacks=" << (current.RepeatFallbacks - previous.RepeatFallbacks)
             << " native_replay_skipped=" << (current.NativeReplaysSkipped - previous.NativeReplaysSkipped)
             << " probes=" << (current.Probes - previous.Probes)
             << " level_changes=" << (current.LevelChanges - previous.LevelChanges)
             << Sm3dlNativeGame::Sm3dlPicaDepthPrepassAutoReport()
             << " gpu_timer=" << (current.GpuTimer ? 1 : 0)
             << " gpu_ns_per_tick=" << current.GpuFactor;
        for (size_t kind = 0U; kind < Sm3dlNativeGame::kRenderFrameKindCount; ++kind) {
          const uint64_t gpuFrames = current.GpuFrames[kind] - previous.GpuFrames[kind];
          if (gpuFrames != 0U) {
            perf << " gpu_ms_" << Sm3dlNativeGame::kRenderFrameKindNames[kind] << '='
                 << ((current.GpuMs[kind] - previous.GpuMs[kind]) / gpuFrames);
            if (kind == 1U) {
              // The settings menu's "Show GPU time" line (gpu_ms_step).
              Sm3dlNativeGame::SettingsMenuRuntime::SetGpuMsStep(
                  (current.GpuMs[kind] - previous.GpuMs[kind]) / gpuFrames);
            }
          }
          if (frames(kind) != 0U) {
            perf << " rt_ms_" << Sm3dlNativeGame::kRenderFrameKindNames[kind] << '='
                 << ((current.CpuMs[kind] - previous.CpuMs[kind]) / frames(kind))
                 // Part of rt_ms_ blocked at the window acquire (not costed
                 // with config/interp_cpu_exclude_wait).
                 << " rt_wait_ms_" << Sm3dlNativeGame::kRenderFrameKindNames[kind] << '='
                 << ((current.WaitMs[kind] - previous.WaitMs[kind]) / frames(kind));
          }
        }
        // Visual-frame preparation before the first draw (matching and
        // analysis of the new guest frame) and its samples, ms per host frame.
        const auto visualMs = [&](uint64_t now, uint64_t before) {
          return static_cast<double>(now - before) / 1.0e6 / hostFrames;
        };
        perf << " rt_prepare_ms="
             << visualMs(current.VisualTiming.MatchingNanoseconds +
                             current.VisualTiming.AnalysisNanoseconds,
                         previous.VisualTiming.MatchingNanoseconds +
                             previous.VisualTiming.AnalysisNanoseconds)
             << " rt_match_ms="
             << visualMs(current.VisualTiming.MatchingNanoseconds,
                         previous.VisualTiming.MatchingNanoseconds)
             << " rt_sample_ms="
             << visualMs(current.VisualTiming.SamplingNanoseconds,
                         previous.VisualTiming.SamplingNanoseconds);
        // Draws without a partner (config/interp_exact_step,
        // config/interp_carry_unmatched): per transition in the window.
        {
          const auto &now = current.Unmatched;
          const auto &before = previous.Unmatched;
          const auto transitions = now.Transitions - before.Transitions;
          const auto perTransition = [&](uint64_t a, uint64_t b) {
            return transitions != 0U ? static_cast<double>(a - b) / transitions
                                     : 0.0;
          };
          const auto options = preparedVisualTransition.Options();
          perf << " exact_step=" << (options.ExactStep ? 1 : 0)
               << " carry_unmatched=" << (options.CarryUnmatched ? 1 : 0)
               << " transitions=" << transitions
               << " trans_unmatched=" << (now.WithUnmatched - before.WithUnmatched)
               << " unmatched_prev=" << perTransition(now.UnmatchedPrevious, before.UnmatchedPrevious)
               << " unmatched_cur=" << perTransition(now.UnmatchedCurrent, before.UnmatchedCurrent)
               << " carried_cur=" << perTransition(now.CarriedCurrent, before.CarriedCurrent)
               << " inserted_prev=" << perTransition(now.InsertedPrevious, before.InsertedPrevious)
               << " unmatched_no_camera=" << perTransition(now.WithoutCamera, before.WithoutCamera)
               << " camera_measured=" << (now.CameraMeasured - before.CameraMeasured)
               << " discontinuities=" << (now.Discontinuities - before.Discontinuities);
        }
        perf << " est_step_ms=" << current.StepCostMs
             << " est_full_ms=" << current.FullEstimateMs
             << " est_reduced_ms=" << current.ReducedEstimateMs
             << " pair_budget_ms=" << current.BudgetMs
             << " decision_budget_ms=" << current.DecisionBudgetMs;
        // Dynamic resolution (config/dynamic_resolution): on, the scale now
        // and its lowest, the mean scale of the presented top-screen frames
        // in the window, the controller's pair average (GPU ms) and its
        // changes (down/up, ups undone soon) in the window.
        {
          static uint64_t previousPresented = 0U, previousMilli = 0U,
                          previousApplied = 0U, previousAppliedDraw = 0U;
          const auto &backendScale = Fast::PicaGlDynamicScale::gState;
          const uint64_t presented =
              backendScale.PresentedFrames.load(std::memory_order_relaxed);
          const uint64_t milli =
              backendScale.PresentedScaleMilli.load(std::memory_order_relaxed);
          const uint64_t applied =
              backendScale.Applied.load(std::memory_order_relaxed);
          const uint64_t appliedDraw =
              backendScale.AppliedAtDraw.load(std::memory_order_relaxed);
          const uint64_t presentedWindow = presented - previousPresented;
          perf << " drs=" << (current.DrsActive ? 1 : 0)
               << " drs_scale=" << current.DrsScale
               << " drs_min=" << current.DrsMinScale << " drs_scale_avg="
               << (presentedWindow != 0U
                       ? static_cast<double>(milli - previousMilli) /
                             1000.0 / static_cast<double>(presentedWindow)
                       : 0.0)
               << " drs_pair_ms=" << current.DrsPairMs
               << " drs_changes=" << (current.Drs.Changes - previous.Drs.Changes)
               << " drs_downs=" << (current.Drs.Downs - previous.Drs.Downs)
               << " drs_ups=" << (current.Drs.Ups - previous.Drs.Ups)
               << " drs_bounces=" << (current.Drs.Bounces - previous.Drs.Bounces)
               << " drs_applied=" << (applied - previousApplied)
               << " drs_applied_draw=" << (appliedDraw - previousAppliedDraw)
               << " drs_shed=" << (current.Drs.Shedding - previous.Drs.Shedding)
               << " drs_exempt="
               << backendScale.ExemptTargets.load(std::memory_order_relaxed);
          previousAppliedDraw = appliedDraw;
          previousPresented = presented;
          previousMilli = milli;
          previousApplied = applied;
        }
        previous = current;
      }
      // Presentation cadence (config/fps60_mode, sm3dl_native_cadence_governor.h),
      // per window: presents 1/2/3/4+ refreshes after the previous one, how
      // many refreshes each new picture stayed (hold_), repeats of the same
      // picture, changes of hold between consecutive pictures, late steps,
      // guest frames never shown, the lock (60/30) and its changes, ms at
      // 30, and the game thread's step pair (mean and p90 of the last 64).
      {
        static Sm3dlNativeGame::CadenceStats previousCadence{};
        static uint64_t previousSuperseded = 0U;
        Sm3dlNativeGame::CadenceStats cadence;
        bool thirty = false;
        double holdSeconds = 0.0;
        double gameP90 = 0.0;
        uint64_t superseded = 0U;
        {
          std::lock_guard lock(interpolationPerfMutex);
          cadence = interpolationPerf.Cadence;
          thirty = interpolationPerf.CadenceThirty;
          holdSeconds = interpolationPerf.CadenceHoldSeconds;
          gameP90 = interpolationPerf.GamePairP90Ms;
          superseded = interpolationPerf.SupersededFrames;
        }
        const auto delta = [](uint64_t now, uint64_t before) {
          return now - before;
        };
        static constexpr std::array<const char *, 4> kBuckets{"1", "2", "3",
                                                              "4p"};
        perf << " cadence: fps60_mode="
             << Sm3dlNativeGame::Fps60ModeName(
                    interpolationPacingOptions.Fps60Mode.Mode)
             << " lock=" << (thirty ? 30 : 60);
        for (size_t bucket = 0U; bucket < kBuckets.size(); ++bucket)
          perf << " present_" << kBuckets[bucket] << '='
               << delta(cadence.Intervals[bucket],
                        previousCadence.Intervals[bucket]);
        for (size_t bucket = 0U; bucket < kBuckets.size(); ++bucket)
          perf << " hold_" << kBuckets[bucket] << '='
               << delta(cadence.Holds[bucket], previousCadence.Holds[bucket]);
        const uint64_t pairs = cadence.GamePairs - previousCadence.GamePairs;
        perf << " repeats=" << delta(cadence.Repeats, previousCadence.Repeats)
             << " cadence_switches="
             << delta(cadence.CadenceSwitches, previousCadence.CadenceSwitches)
             << " late_steps="
             << delta(cadence.LateSteps, previousCadence.LateSteps)
             << " superseded_frames=" << (superseded - previousSuperseded)
             << " lock_changes="
             << delta(cadence.LockChanges, previousCadence.LockChanges)
             << " lock30_ms="
             << (cadence.ThirtySeconds - previousCadence.ThirtySeconds) * 1000.0
             << " hold_s=" << holdSeconds << " game_pair_ms="
             << (pairs != 0U ? (cadence.GamePairMsSum -
                                previousCadence.GamePairMsSum) /
                                   static_cast<double>(pairs)
                             : 0.0)
             << " game_pair_p90_ms=" << gameP90;
        // Late presentations by cause since the start (logs/hitches.txt).
        for (size_t cause = 0U; cause < hitchCounts.size(); ++cause)
          perf << " hitch_"
               << Sm3dlNativeGame::HitchCauseName(
                      static_cast<Sm3dlNativeGame::HitchCause>(cause))
               << '=' << hitchCounts[cause].load(std::memory_order_relaxed);
        // Frames that lost their vsync in this window (logs/spikes.txt):
        // refreshes lost, by the stage that went over budget.
        if (frameSpikesEnabled) {
          static Sm3dlNativeGame::FrameSpikeTotals::Snapshot previousSpikes;
          static uint64_t previousHolds = 0U;
          const auto spikes = spikeTotals.Take();
          const uint64_t holds = spikeHoldPresents.load(std::memory_order_relaxed);
          perf << " missed_refresh="
               << (spikes.MissedRefreshes - previousSpikes.MissedRefreshes)
               << " missed_frames="
               << (spikes.MissedFrames - previousSpikes.MissedFrames);
          for (size_t stage = 0U; stage < Sm3dlNativeGame::kSpikeStageCount; ++stage)
            perf << " missed_by_stage_"
                 << Sm3dlNativeGame::SpikeStageName(
                        static_cast<Sm3dlNativeGame::SpikeStage>(stage))
                 << '='
                 << (spikes.MissedByStage[stage] - previousSpikes.MissedByStage[stage]);
          perf << " hold_presents=" << (holds - previousHolds)
               << " spikes_dropped=" << spikeRing.Dropped();
          const auto vsync = vsyncClock.Read();
          const auto tail = realtimePacer.TailCounters();
          perf << " vsync_clock=" << (vsync.Valid ? 1 : 0)
               << " vsync_period_us=" << (vsync.PeriodNs / 1000.0)
               << " vsync_resets=" << vsync.Resets
               << " pacer_vsync=" << (pacerVsyncConfigured ? 1 : 0)
               << " pacer_vsync_waits=" << tail.VsyncAnchoredWaits
               << " pacer_vsync_snap_max_us="
               << (tail.MaximumVsyncSnapNanoseconds / 1000U);
          previousSpikes = spikes;
          previousHolds = holds;
          DrainFrameSpikes();
        }
        // Guest time per guest thread in this window: thr_<entry>_us and
        // thr_<entry>_n (dispatches).
        perf << " audio_deferred=" << (deferDspAudio ? 1 : 0)
             << " audio_in_render_wait=" << dspAudioInRenderWait;
        if (process.ThreadTimingEnabled()) {
          static std::array<Sm3dlNativeGame::NativeA32ThreadTime,
                            Sm3dlNativeGame::kNativeA32ThreadTimeSlots>
              previousThreads{};
          const auto& threads = process.ThreadTimes();
          for (size_t i = 0U; i < threads.size(); ++i) {
            if (threads[i].Dispatches == 0U) break;
            perf << " thr_" << std::hex << threads[i].EntryAddress << std::dec
                 << "_us="
                 << (threads[i].Nanoseconds - previousThreads[i].Nanoseconds) / 1000U
                 << " thr_" << std::hex << threads[i].EntryAddress << std::dec
                 << "_n=" << (threads[i].Dispatches - previousThreads[i].Dispatches);
          }
          previousThreads = threads;
        }
        // Textures the plan worker decoded ahead (hit) or the render thread
        // still decoded itself (miss), since the start.
        {
          const auto predecode =
              Fast::Sm3dl::SharedPicaPredecodeCache().Snapshot();
          perf << " predecode_hit=" << predecode.Hits
               << " predecode_miss=" << predecode.Misses
               << " predecode_evicted=" << predecode.Evicted
               << " predecode_kb=" << (predecode.Bytes >> 10U);
        }
        previousCadence = cadence;
        previousSuperseded = superseded;
      }
      // GPU residency and memory: every live count and byte total must stay
      // bounded over a long session (a texture cache that never released
      // ran the console out of memory after ~8 minutes).
      {
        constexpr double kMb = 1024.0 * 1024.0;
        const auto gpu = api.GetNativePicaBackendStats();
        perf << " gl_textures_live=" << gpu.TexturesLive
             << " gl_tex_mb=" << (gpu.TextureBytes / kMb)
             << " gl_tex_budget_mb=" << (gpu.TextureBudgetBytes / kMb)
             << " gl_tex_created=" << gpu.TexturesCreated
             << " gl_tex_evicted=" << gpu.TexturesEvicted
             << " gl_luts_live=" << gpu.LutsLive
             << " gl_lut_mb=" << (gpu.LutBytes / kMb)
             << " gl_programs=" << gpu.ProgramsLive
             << " gl_targets=" << gpu.TargetsLive
             << " gl_displays=" << gpu.DisplaysLive
             << " gl_buffers_live=" << gpu.GeometryBuffersLive
             << " gl_buffer_mb=" << (gpu.GeometryBufferBytes / kMb)
             << " gl_geometry_entries=" << gpu.GeometryRegistryEntries
             << " gl_ring_orphans=" << gpu.StreamRingOrphans
             << " gl_oom=" << gpu.OutOfMemoryEvents
             << " gl_draws_skipped=" << gpu.SkippedDraws;
        // config/skip_bottom_screen: samples by decision (cumulative).
        if (picaPresentationScheduler.SkipBottomScreen()) {
          const auto bottom = picaPresentationScheduler.TakeBottomSkipCounters();
          perf << " bottom_skip: draws=" << bottom.SkippedDraws
               << " missing_sources=" << bottom.MissingSources;
          for (size_t reason = 0; reason < bottom.Samples.size(); ++reason) {
            perf << ' '
                 << Sm3dlNativeGame::BottomSkipReasonName(
                        static_cast<Sm3dlNativeGame::BottomSkipReason>(reason))
                 << '=' << bottom.Samples[reason];
          }
        }
        // Lock-free arena every window. The bytes in use need mallinfo(),
        // which holds the malloc lock shared with Mesa and walks the heap
        // (a corrupted heap crashes there): opt-in only, with
        // config/heap_stats or config/gpu_timing, every 20th window.
        static uint32_t heapWindows = 0U;
        static const bool heapStats =
            std::ifstream("sdmc:/switch/sm3dl/config/heap_stats").good() ||
            std::ifstream("sdmc:/switch/sm3dl/config/gpu_timing").good();
        if (&__malloc_current_mallinfo != nullptr) {
          const volatile size_t& arena = __malloc_current_mallinfo.arena;
          perf << " heap_arena_mb=" << (static_cast<double>(arena) / kMb);
        }
        if (&__malloc_max_sbrked_mem != nullptr) {
          const volatile size_t& peak = __malloc_max_sbrked_mem;
          perf << " heap_arena_peak_mb=" << (static_cast<double>(peak) / kMb);
        }
        // config/heap_check_windows (1-1000): walk the heap (mallinfo) every
        // N windows; a corruption is then found within ~N*5 s of when it
        // happened. Also enabled every 20 windows by config/heap_stats or
        // config/gpu_timing. Absent: never (mallinfo holds the malloc lock and
        // is what trips over a damaged heap).
        static const uint32_t heapCheckWindows = [] {
          std::ifstream input("sdmc:/switch/sm3dl/config/heap_check_windows");
          long long value = 0;
          return input && (input >> value) && value >= 1 && value <= 1000
                     ? static_cast<uint32_t>(value)
                     : 0U;
        }();
        const uint32_t heapEvery = heapCheckWindows != 0U ? heapCheckWindows : 20U;
        // Not mallinfo(): with a corrupted free list (a double free leaves
        // p->bk == p) its walk never ends while it holds the malloc lock, and
        // the whole process freezes without a crash report (switch-logs/
        // crash1, 2026-10-17). The bounded walk checks every link and reports
        // instead (sm3dl_heap_bin_check.h); after a corruption it stops.
        static bool heapCorrupt = false;
        if ((heapStats || heapCheckWindows != 0U) && !heapCorrupt &&
            heapWindows++ % heapEvery == 0U) {
          uint64_t usedBytes = 0U;
          Sm3dlNativeGame::HeapBinCheckResult heap;
          {
            Sm3dlNativeGame::HangWatch::StageScope hangHeap(
                Sm3dlNativeGame::HangWatch::Stage::PerfHeapWalk);
            heap = Sm3dlNativeGame::CheckSwitchMallocHeap(&usedBytes);
          }
          perf << " heap_used_mb=" << (static_cast<double>(usedBytes) / kMb)
               << " heap_free_chunks=" << heap.FreeChunks;
          if (!heap.Ok) {
            heapCorrupt = true;
            char details[512];
            Sm3dlNativeGame::HangWatch::Text text(details, sizeof(details));
            text.Str("heap_corrupt=").Str(heap.Reason).Str(" bin=").Dec(heap.Bin)
                .Str(" chunk=").Hex(heap.Chunk).Str(" size=").Hex(heap.ChunkSize)
                .Str(" fd=").Hex(heap.ChunkFd).Str(" bk=").Hex(heap.ChunkBk)
                .Str(" steps=").Dec(heap.Steps).Str(" host_frames=").Dec(runFrameCount);
            perf << ' ' << text.Data();
            Sm3dlNativeGame::HangWatch::ReportEvent(
                "HEAP CORROMPIDO (varredura dos bins do malloc)", text.Data());
          }
        }
        uint64_t usedMemory = 0U;
        uint64_t totalMemory = 0U;
        if (R_SUCCEEDED(svcGetInfo(&usedMemory, InfoType_UsedMemorySize,
                                   CUR_PROCESS_HANDLE, 0)) &&
            R_SUCCEEDED(svcGetInfo(&totalMemory, InfoType_TotalMemorySize,
                                   CUR_PROCESS_HANDLE, 0))) {
          perf << " proc_used_mb=" << (usedMemory / kMb)
               << " proc_total_mb=" << (totalMemory / kMb);
        }
      }
      // OpenGL PICA draw path (config/gl_stats), per host frame: draws,
      // fixed-function GL calls issued and dropped by the state cache
      // (config/gl_state_cache), binds, uniform uploads and render-thread
      // time inside SubmitPicaDraw.
      {
        const auto gl = api.GetNativePicaBackendStats();
        if (gl.GlStatsEnabled) {
          static decltype(api.GetNativePicaBackendStats()) windowGl{};
          if (gl.PicaDraws < windowGl.PicaDraws ||
              gl.PicaPresents < windowGl.PicaPresents) {
            windowGl = {}; // backend state was recreated
          }
          const auto perFrame = [&](uint64_t now, uint64_t before) {
            return static_cast<double>(now - before) / hostFrames;
          };
          const uint64_t draws = gl.PicaDraws - windowGl.PicaDraws;
          const uint64_t issued =
              gl.GlStateCallsIssued - windowGl.GlStateCallsIssued;
          const uint64_t skipped =
              gl.GlStateCallsSkipped - windowGl.GlStateCallsSkipped;
          const uint64_t nanoseconds =
              gl.PicaDrawNanoseconds - windowGl.PicaDrawNanoseconds;
          perf << " gl_cache=" << (gl.GlStateCacheEnabled ? 1 : 0)
               << " gl_draws=" << perFrame(gl.PicaDraws, windowGl.PicaDraws)
               << " gl_presents="
               << perFrame(gl.PicaPresents, windowGl.PicaPresents)
               << " gl_state_calls=" << static_cast<double>(issued) / hostFrames
               << " gl_state_skipped="
               << static_cast<double>(skipped) / hostFrames
               << " gl_state_calls_per_draw="
               << (draws != 0U ? static_cast<double>(issued) / draws : 0.0)
               << " gl_program_binds="
               << perFrame(gl.GlProgramBinds, windowGl.GlProgramBinds)
               << " gl_texture_binds="
               << perFrame(gl.GlTextureBinds, windowGl.GlTextureBinds)
               << " gl_vao_binds="
               << perFrame(gl.GlVertexArrayBinds, windowGl.GlVertexArrayBinds)
               << " gl_fb_binds="
               << perFrame(gl.GlFramebufferBinds, windowGl.GlFramebufferBinds)
               << " gl_ubo_uploads="
               << perFrame(gl.PublishedUniformUploads,
                           windowGl.PublishedUniformUploads)
               << " gl_draw_ms="
               << static_cast<double>(nanoseconds) / 1.0e6 / hostFrames
               << " gl_us_per_draw="
               << (draws != 0U ? static_cast<double>(nanoseconds) / 1.0e3 / draws
                               : 0.0);
          windowGl = gl;
        }
      }
      // Work taken off the game thread (config/offload_*), per host frame:
      // the guest thread's time inside the draw submissions (part of
      // `guest`: decode, vertex/index/texture snapshots, hashes) and its
      // bytes, pica_submit without the guest resumed inside it, and the
      // game-thread cost of the previous perf line (format + write/enqueue).
      {
        static Sm3dlNativeGame::Sm3dlNativePicaSubmissionQueue::CaptureCounters
            previousCapture{};
        static double previousGuestInPica = 0.0;
        static double previousPicaSubmit = 0.0;
        static double previousPicaBoost = 0.0;
        static double previousPicaWait = 0.0;
        static double previousPicaDeliver = 0.0;
        static uint64_t previousWriterNanoseconds = 0U;
        const auto capture = submissionQueueStorage->Counters();
        const double picaSubmitSeconds = phaseTiming.PicaSubmitSeconds;
        const double picaSubmitDelta = picaSubmitSeconds - previousPicaSubmit;
        const double guestInPicaDelta =
            phaseTiming.GuestInsidePicaSubmitSeconds - previousGuestInPica;
        const double picaBoostDelta =
            phaseTiming.PicaSubmitBoostSeconds - previousPicaBoost;
        const double picaWaitDelta =
            phaseTiming.PicaSubmitWaitSeconds - previousPicaWait;
        const double picaDeliverDelta =
            phaseTiming.PicaSubmitDeliverSeconds - previousPicaDeliver;
        perf << " offload: offload_capture=" << (offload.Capture ? 1 : 0)
             << " offload_plan=" << (offload.Plan ? 1 : 0)
             << " offload_perf=" << (perfWriter.has_value() ? 1 : 0)
             << " offload_actors=" << (offload.Actors ? 1 : 0)
             << " pica_capture_ms="
             << static_cast<double>(capture.Nanoseconds - previousCapture.Nanoseconds) /
                    1.0e6 / hostFrames
             << " pica_capture_draws="
             << static_cast<double>(capture.Draws - previousCapture.Draws) / hostFrames
             << " capture_copy_kb="
             << static_cast<double>(capture.CopiedBytes - previousCapture.CopiedBytes) /
                    1024.0 / hostFrames
             << " capture_hash_kb="
             << static_cast<double>(capture.HashedBytes - previousCapture.HashedBytes) /
                    1024.0 / hostFrames
             << " index_range_reuses="
             << static_cast<double>(capture.IndexRangeReuses -
                                    previousCapture.IndexRangeReuses) /
                    hostFrames
             << " pica_submit_host_ms="
             << (picaSubmitDelta - guestInPicaDelta) * 1000.0 / hostFrames
             << " pica_submit_guest_ms="
             << (guestInPicaDelta - picaBoostDelta) * 1000.0 / hostFrames
             << " pica_submit_boost_ms="
             << picaBoostDelta * 1000.0 / hostFrames
             << " pica_submit_wait_ms="
             << picaWaitDelta * 1000.0 / hostFrames
             << " pica_submit_deliver_ms="
             << picaDeliverDelta * 1000.0 / hostFrames
             << " perf_line_ms=" << perfLineGameMs;
        // The save's time on the card in this window, only in windows with a
        // save (B35): sums and the longest single write or commit, in ms.
        {
          const auto saveIo = Sm3dlNativeGame::TakeCtrSaveIoTotals();
          if (saveIo.Writes != 0U || saveIo.Commits != 0U) {
            perf << " save_write_ms=" << static_cast<double>(saveIo.WriteNanoseconds) / 1.0e6
                 << " save_write_max_ms=" << static_cast<double>(saveIo.WriteMaxNanoseconds) / 1.0e6
                 << " save_writes=" << saveIo.Writes
                 << " save_commit_ms=" << static_cast<double>(saveIo.CommitNanoseconds) / 1.0e6
                 << " save_commit_max_ms=" << static_cast<double>(saveIo.CommitMaxNanoseconds) / 1.0e6
                 << " save_commits=" << saveIo.Commits;
          }
        }
        if (perfWriter.has_value()) {
          const uint64_t writer = perfWriter->WriteNanoseconds();
          perf << " perf_writer_ms="
               << static_cast<double>(writer - previousWriterNanoseconds) / 1.0e6
               << " perf_dropped=" << perfWriter->Dropped();
          previousWriterNanoseconds = writer;
        }
        previousCapture = capture;
        previousGuestInPica = phaseTiming.GuestInsidePicaSubmitSeconds;
        previousPicaSubmit = picaSubmitSeconds;
        previousPicaBoost = phaseTiming.PicaSubmitBoostSeconds;
        previousPicaWait = phaseTiming.PicaSubmitWaitSeconds;
        previousPicaDeliver = phaseTiming.PicaSubmitDeliverSeconds;
      }
      // Totals of a Mesa built with the Horizon shader cache (absent from
      // the stock devkitPro library, hence weak).
      if (mesa_switch_get_stats != nullptr) {
        static constexpr std::array<const char*, 25> kMesaNames{
            "glsl_compiles", "glsl_compile_ms", "glsl_compiles_skipped", "links", "link_ms",
            "link_glsl_ms", "link_st_ms", "links_from_cache", "nvc0_translates", "nvc0_translate_ms",
            "nvc0_cache_hits", "binary_loads", "binary_load_fails", "binary_load_ms", "binary_saves",
            "binary_save_ms", "cache_gets", "cache_get_hits", "cache_get_ms", "cache_corrupt",
            "cache_puts", "cache_put_bytes", "cache_put_ms", "cache_puts_dropped", "cache_has_key_hits"};
        std::array<uint64_t, 32> mesa{};
        const unsigned count = std::min<unsigned>(
            mesa_switch_get_stats(mesa.data(), static_cast<unsigned>(mesa.size())), kMesaNames.size());
        perf << " mesa:";
        for (unsigned index = 0; index < count; ++index) {
          const bool nanoseconds = std::string_view(kMesaNames[index]).ends_with("_ms");
          perf << ' ' << kMesaNames[index] << '='
               << (nanoseconds ? mesa[index] / 1000000U : mesa[index]);
        }
        if (mesa_switch_shader_cache_status != nullptr) {
          perf << " cache_status=\"" << mesa_switch_shader_cache_status() << '"';
        }
      }
      perf << '\n';
      // config/gpu_timing: GPU/CPU per render-thread stage and GL call
      // counts over the same window (empty when off).
      if (Fast::GlPerf::Enabled()) {
        perf << Fast::GlPerf::TakeReport(runFrameCount) << '\n';
      }
      // deko3d: GPU time per frame over the same window (empty with GL).
      if (const std::string dkperf = Fast::Deko3dPerfReport(runFrameCount); !dkperf.empty()) {
        perf << dkperf << '\n';
      }
      // Comparison cycle (fast/backends/pica_ab_cycle.h): which variant
      // this window ran with, then the next window's variant. A variant
      // lasts three windows; the first one after a change holds the change
      // itself (new shader stages, new targets) and is marked window=0.
      if (const auto& ab = Fast::PicaAbCycle::GetConfig(); ab.Enabled) {
        static constexpr uint64_t kWindowsPerVariant = 3U;
        static uint64_t abWindows = 0U;
        static const auto abStart = std::chrono::steady_clock::now();
        auto& abState = Fast::PicaAbCycle::gState;
        const uint32_t activeIndex = abState.Index.load(std::memory_order_relaxed);
        perf << "abcycle host_frames=" << runFrameCount << " variant=" << activeIndex
             << " name=" << Fast::PicaAbCycle::NameOfIndex(ab, activeIndex)
             << " window=" << (abWindows % kWindowsPerVariant) << '\n';
        if (frameCount != windowGuestFrames) ++abWindows;
        const bool running =
            std::chrono::duration<double>(now - abStart).count() < ab.Minutes * 60.0;
        uint32_t nextIndex =
            running ? Fast::PicaAbCycle::IndexOfStep(abWindows / kWindowsPerVariant, ab.Variants.size()) : 0U;
        // A switch the settings menu changed is the menu's: its variant
        // runs as base.
        if (nextIndex != 0U &&
            (ab.Variants[nextIndex - 1U].Bits & abState.MenuTouched.load(std::memory_order_relaxed)) != 0U) {
          nextIndex = 0U;
        }
        if (nextIndex != activeIndex) {
          abState.Bits.store(nextIndex != 0U ? ab.Variants[nextIndex - 1U].Bits : 0U,
                             std::memory_order_relaxed);
          abState.Index.store(nextIndex, std::memory_order_relaxed);
          Sm3dlNativeGame::ApplySwitchPicaPlanAbToggle(
              Fast::PicaAbCycle::Toggled(Fast::PicaAbCycle::kPlanCore0));
          std::fprintf(stderr, "SM3DL_AB_CYCLE host_frames=%llu variant=%u name=%s\n",
                       static_cast<unsigned long long>(runFrameCount), nextIndex,
                       Fast::PicaAbCycle::NameOfIndex(ab, nextIndex));
        }
        abState.Running.store(running, std::memory_order_relaxed);
      }
      if (perfWriter.has_value()) {
        (void)perfWriter->Push(std::move(perf).str());
      } else {
        // The SD write (open, write, close) as before, on this thread.
        Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::PerfFileClose);
        std::ofstream file("sdmc:/switch/sm3dl/logs/perf.txt", std::ios::app);
        file << perf.str();
      }
      perfLineGameMs = SecondsSince(perfLineStart) * 1000.0;
      windowStart = now;
      windowValues = values;
      windowHostFrames = runFrameCount;
      windowGuestFrames = frameCount;
      Sm3dlNativeGame::HangWatch::Mark(Sm3dlNativeGame::HangWatch::Stage::FrameEnd);
    }
  }
  // Write once at the first frame and at most once more when a persistent
  // geometry is first observed. Periodic receipt writes would put
  // synchronous SD filesystem work directly in the presentation loop.
  if (runFrameCount == 1U || !gSwitchPicaGeometryCacheObserved) {
    const auto wholeAotStats =
        Sm3dlNativeGame::GetSm3dlCompiledFunctionStats();
    gSwitchWholeAotBlockLimitExits =
        wholeAotStats.WholeAotBlockLimitExits;
    const auto picaBackend = api.GetNativePicaBackendStats();
    gSwitchPicaGeometryCacheEnabled =
        picaBackend.GeometryCacheEnabled;
    gSwitchPicaGeometryPersistentDraws =
        picaBackend.GeometryPersistentDraws;
    gSwitchPicaGeometryPersistentUploads =
        picaBackend.GeometryPersistentUploads;
    gSwitchPicaGeometryRegistryEntries =
        picaBackend.GeometryRegistryEntries;
    gSwitchPicaGeometryCacheObserved =
        gSwitchPicaGeometryPersistentDraws != 0U &&
        gSwitchPicaGeometryPersistentUploads != 0U &&
        gSwitchPicaGeometryRegistryEntries != 0U;
    // Also every 600 host frames: without the geometry cache (deko3d) the
    // file stayed at host_frames=1/guest_frames=1, which read as a stalled
    // guest (24/10, p5 on the console).
    if (runFrameCount == 1U || gSwitchPicaGeometryCacheObserved ||
        runFrameCount % 600U == 0U) {
      WriteSwitchBootStage("runtime_running");
    }
  }
#endif
  const auto completedFrameTime = std::chrono::steady_clock::now();
  if (!preparationScreen.Done()) {
    preparationScreen.ObserveFrame(
        std::chrono::duration<double, std::milli>(completedFrameTime - lastCompletedFrameTime).count(),
        completedFrameTime);
    if (preparationScreen.Done()) {
#if defined(__SWITCH__)
      WriteSwitchBootStage("preparation_done");
#endif
      std::fprintf(stderr,
                   "SM3DL_INITIAL_PREPARATION parts=%zu startup_seconds=%.3f wait_seconds=%.3f "
                   "first_frames=%u first_frames_seconds=%.3f\n",
                   preparationScreen.Parts(), preparationScreen.StartupSeconds(),
                   preparationScreen.WaitSeconds(),
                   preparationScreen.FirstFrames(), preparationScreen.FirstFramesSeconds());
    }
  }
  lastCompletedFrameTime = completedFrameTime;
  if (!benchmarkMeasurementStarted && preparationScreen.Done() &&
      runFrameCount >= hostArgs.BenchmarkWarmupFrames) {
    benchmark.MeasurementStart = completedFrameTime;
    benchmark.MeasurementEnd = completedFrameTime;
    benchmarkMeasurementStarted = true;
    if (cpuProbeRequested) CpuProbe::Thread.StartAt(CpuProbe::Read());
  } else if (benchmarkMeasurementStarted &&
             runFrameCount > hostArgs.BenchmarkWarmupFrames) {
    const auto currentPhases = phaseTiming.Values();
    std::array<double, 15> delta{};
    for (size_t i=0; i<delta.size(); ++i) {
      delta[i]=currentPhases[i]-phaseBeforeFrame[i];
      benchmark.PhaseSeconds[i]+=delta[i];
    }
    const double nestedGuest=phaseTiming.GuestInsidePicaSubmitSeconds-nestedGuestBeforeFrame;
    benchmark.NestedGuestSeconds+=nestedGuest;
    benchmark.GuestClockSeconds+=phaseTiming.GuestClockSeconds-guestClockBeforeFrame;
    const Sm3dlNativeGame::PreBackendBudget budget{
      delta[0],delta[7],nestedGuest,delta[8],delta[2],delta[3],delta[5],delta[6]};
    if(budget.Valid()) benchmark.PreBackendTimes.RecordMilliseconds(budget.Total()*1000.0);
    else ++benchmark.InvalidPreBackendIntervals;
    // Present includes pacing. Visual presentation includes backend/replay.
    // Remove each inclusive scope once; keep unclassified host/UI work visible.
    const double envelope=std::chrono::duration<double>(completedFrameTime-benchmark.MeasurementEnd).count()
        -delta[4]-delta[11]-delta[13];
    benchmark.PreBackendEnvelopeTimes.RecordMilliseconds(envelope*1000.0);
    benchmark.UnattributedSeconds+=envelope-budget.Total();
    if (benchmarkFrameTimes) {
      auto phases = phaseTiming.Values();
      for (size_t i = 0; i < phases.size(); ++i)
        phases[i] = (phases[i] - phaseBeforeFrame[i]) * 1000.0;
      benchmark.SlowFrames.Record(runFrameCount, std::chrono::duration<double, std::milli>(
          completedFrameTime - benchmark.MeasurementEnd).count(), phases);
      benchmarkFrameTimes->RecordMilliseconds(
          std::chrono::duration<double, std::milli>(
              completedFrameTime - benchmark.MeasurementEnd).count());
    }
    benchmark.MeasurementEnd = completedFrameTime;
    ++benchmark.MeasuredFrames;
    if (cpuProbeRequested) benchmarkCpuPhases = CpuProbe::Thread.Snapshot();
  }
  for (const auto &action : launch.SavestateActions) {
    if (runFrameCount == static_cast<uint64_t>(action.RunFrame) + 1U) {
      savestateLibrary->Request(
          {action.Load ? Sm3dlNativeGame::SavestateRequestKind::Load
                       : Sm3dlNativeGame::SavestateRequestKind::Save,
           action.WithSettings, action.Path});
    }
  }
  ServiceSavestateRequests();
  {
    if (Sm3dlNativeGame::ShouldCaptureNativeA32AutomatedState(
            launch.SaveStateFrameAvailable,
            automatedStateSaved || automatedStateSaveFailed, runFrameCount,
            launch.SaveStateFrame)) {
      const auto outcome =
          SaveState(launch.SaveStatePath, launch.SaveStateWithSettings);
      if (outcome == SaveStateOutcome::Saved) {
        automatedStateSaved = true;
        automatedStateSavedAtRunFrame = runFrameCount - 1U;
        automatedStateSavedAtGuestFrame = frameCount;
      } else if (outcome == SaveStateOutcome::Failed) {
        automatedStateSaveFailed = true;
      }
    }
  }
  if (hostArgs.FrameLimit > 0 && runFrameCount >= hostArgs.FrameLimit)
    scriptedExit = true;  // before the close the render thread may observe
  ApplyWindowDemoFrameLimit(hostArgs, window, runFrameCount);
  return true;
}

// The guest input of one refresh: touch and TopScreen routing state, the input timeline or the polled
// frame. False when the input asked to close the window.
bool NativeA32WindowSession::SampleGuestRefreshInput(
    const uint32_t &guestRefreshIndex,
    bool &nativeFrontendTouchEnabled,
    uint32_t &topScreenNativeGameMode,
    bool &topScreenStartRoutingEligible,
    Sm3dlNativeGame::NativeA32InputFrame &physicalInputFrame,
    Sm3dlNativeGame::NativeA32InputFrame &inputFrame) {
  auto &process = *processStorage;
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  auto &window = *windowPointer;
  if (guestRefreshIndex != 0U) {
    nativeFrontendTouchEnabled = ResolveNativeA32TouchInputEnabled(
        process.Memory(), uiLifecycleBridge,
        nativeCandidateDispatch.TopScreenUiProfile);
    topScreenNativeGameMode = UINT32_MAX;
    const bool refreshedTopScreenGameplayInputMode =
        process.Memory().Read32(kNativeGameMode,
                                &topScreenNativeGameMode) &&
        Sm3dlNativeGame::IsTopScreenGameplayInputMode(
            topScreenNativeGameMode);
    topScreenStartRoutingEligible =
        uiLifecycleBridge.NativeGameplayPresentationActive() &&
        refreshedTopScreenGameplayInputMode &&
        Sm3dlNativeGame::IsTopScreenStartRoutingMode(topScreenNativeGameMode);
    picaCompositionDomain =
        refreshedTopScreenGameplayInputMode
            ? Sm3dlNativeGame::Sm3dlPicaCompositionDomain::Scene
            : Sm3dlNativeGame::Sm3dlPicaCompositionDomain::Unknown;
  }
  // Re-arm after any state restore: RestoreState replaces the memory
  // image, and the watch is diagnostic state that must not disappear with
  // it. Cheap when the trapped page set is unchanged.
  if (!rawCopyWatchRanges.empty() &&
      !process.Memory().RangeWatchActive()) {
    process.Memory().SetRangeWatch(rawCopyWatchRanges);
  }
  inputFrame = ResolveNativeA32GuestInput(
      physicalInputFrame, inputTimeline, frameCount, runFrameCount,
      nativeFrontendTouchEnabled, topScreenStartRoutingEligible,
      nativeCandidateDispatch.TopScreenUiProfile,
      nativeCandidateDispatch.StartButtonLatch,
      nativeCandidateDispatch.TopScreenStartRouting,
      // The reserve item shortcut taps only while the lower screen shows the
      // in-level layout: elsewhere the button is menu navigation. On the
      // world map the shortcut is the Mario/Luigi button's.
      singleScreenComposerStorage.has_value() &&
              singleScreenComposerStorage->Scene() ==
                  Sm3dlNativeGame::CtrSingleScreenScene::Map
          ? &titleProfile.MapCharacterShortcut
          : &titleProfile.ReserveItemShortcut,
      singleScreenComposerStorage.has_value() &&
          (singleScreenComposerStorage->Scene() ==
               Sm3dlNativeGame::CtrSingleScreenScene::Course ||
           singleScreenComposerStorage->Scene() ==
               Sm3dlNativeGame::CtrSingleScreenScene::Map),
      &reserveItemShortcutState);
  // ZL/ZR also crouch on titles that do not read them (ctr_title_profile.h).
  // Switch: config/zlzr_as_lr containing 0 turns it off; desktop:
  // SM3DL_ZLZR_AS_LR=0.
  static const bool zlZrAsShoulders = [] {
#if defined(__SWITCH__)
    if (std::FILE *file = std::fopen("sdmc:/switch/sm3dl/config/zlzr_as_lr", "rb")) {
      const int first = std::fgetc(file);
      std::fclose(file);
      return first != '0';
    }
    return true;
#else
    const char *value = std::getenv("SM3DL_ZLZR_AS_LR");
    return value == nullptr || value[0] != '0';
#endif
  }();
  const bool mirrorZlZr = titleProfile.ZlZrAsShoulders && zlZrAsShoulders;
  // The buttons behind the port's hints, as pressed: the pad and the input
  // timeline, before the world shortcut takes L and R (the Mario/Luigi
  // button counts from the pad): L (or ZL when mirrored), R (or ZR when
  // mirrored), minus, D-pad up.
  if (titleProfile.MapWorldTabShortcut) {
    const uint32_t pad = physicalInputFrame.Hid.Buttons | inputFrame.Hid.Buttons;
    const auto any = [pad](uint32_t mask) { return (pad & mask) != 0U; };
    using Button = Sm3dlNativeGame::NativeA32HidButton;
    uint32_t leftMask = Sm3dlNativeGame::NativeA32HidButtonMask(Button::L);
    uint32_t rightMask = Sm3dlNativeGame::NativeA32HidButtonMask(Button::R);
    if (mirrorZlZr) {
      leftMask |= Sm3dlNativeGame::NativeA32HidButtonMask(Button::Zl);
      rightMask |= Sm3dlNativeGame::NativeA32HidButtonMask(Button::Zr);
    }
    uint32_t held = 0U;
    if (any(leftMask)) held |= 1U << 0U;
    if (any(rightMask)) held |= 1U << 1U;
    if (any(titleProfile.MapCharacterShortcut.ButtonMask)) held |= 1U << 2U;
    if (any(titleProfile.ReserveItemShortcut.ButtonMask)) held |= 1U << 3U;
    Sm3dlNativeGame::SettingsMenuRuntime::NoteButtonHintButtons(held);
  }
  if (mirrorZlZr) {
    Sm3dlNativeGame::MirrorZlZrToShoulders(inputFrame);
  }
  // Title demo parallax: the 3D slider at 1 while the title is shown, so the
  // game draws its right-eye pass with a stereo offset (ctr_single_screen.h).
  // The game takes the slider when a scene sets up its camera, and the title
  // is recognised only after that: raised only then, the two eyes stayed the
  // same and the title did not sway (owner, v65). So the slider is also up
  // from the start until the title is first seen, and from then on only
  // while the title is shown: whatever follows the title (the file select,
  // a transition, a level) sets up its camera with the slider down (Linux,
  // 2026-12-04: the title's eye offset 0 before, 28.9 after).
  if (singleScreenComposerStorage.has_value()) {
    static bool sliderUp = false;
    static bool titleSeen = false;
    if (singleScreenComposerStorage->Scene() == Sm3dlNativeGame::CtrSingleScreenScene::Title) {
      titleSeen = true;
    }
    const bool wanted = singleScreenComposerStorage->TitleParallaxActive() ||
                        (singleScreenComposerStorage->TitleParallaxEnabled() && !titleSeen);
    if (wanted != sliderUp) {
      sliderUp = wanted;
      Sm3dlNativeGame::SetNativeA32CtrHost3dSlider(wanted ? 1.0F : 0.0F);
    }
  }
  // World tabs, touch-only on the 3DS: on the world map L or R (and ZL/ZR)
  // choose the previous or next world (the arrow moves at once) and half a
  // second after the last press the chosen world's tab is tapped. Each call
  // here is a guest refresh that consumes the sample.
  if (titleProfile.MapWorldTabShortcut && singleScreenComposerStorage.has_value()) {
    const bool onMap = singleScreenComposerStorage->Scene() ==
                       Sm3dlNativeGame::CtrSingleScreenScene::Map;
    Sm3dlNativeGame::ApplyCtrMapWorldShortcut(
        inputFrame, singleScreenComposerStorage->SelectedWorldTab(), onMap, true,
        mapWorldShortcutState, singleScreenComposerStorage->MapSettled());
    singleScreenComposerStorage->SetMapTabPreview(
        Sm3dlNativeGame::CtrMapWorldPreviewTab(mapWorldShortcutState));
  }
  // The right stick turns the camera in a level on titles that turn it with
  // D-pad left/right (ctr_title_profile.h). Switch: config/rstick_camera
  // containing 0 turns it off; desktop: SM3DL_RSTICK_CAMERA=0.
  static const bool rightStickCamera = [] {
#if defined(__SWITCH__)
    if (std::FILE *file = std::fopen("sdmc:/switch/sm3dl/config/rstick_camera", "rb")) {
      const int first = std::fgetc(file);
      std::fclose(file);
      return first != '0';
    }
    return true;
#else
    const char *value = std::getenv("SM3DL_RSTICK_CAMERA");
    return value == nullptr || value[0] != '0';
#endif
  }();
  if (titleProfile.RightStickTurnsCamera && rightStickCamera) {
    Sm3dlNativeGame::MirrorRightStickToDpad(
        inputFrame, rightStickDpadState,
        singleScreenComposerStorage.has_value() &&
            singleScreenComposerStorage->Scene() ==
                Sm3dlNativeGame::CtrSingleScreenScene::Course);
  }
  // A jump pressed together with a fresh crouch reaches the game one step
  // later (ctr_title_profile.h, CrouchJumpBuffer). Switch:
  // config/crouch_jump_buffer containing 0 turns it off; desktop:
  // SM3DL_CROUCH_JUMP_BUFFER=0.
  static const bool crouchJumpBuffer = [] {
#if defined(__SWITCH__)
    if (std::FILE *file = std::fopen("sdmc:/switch/sm3dl/config/crouch_jump_buffer", "rb")) {
      const int first = std::fgetc(file);
      std::fclose(file);
      return first != '0';
    }
    return true;
#else
    const char *value = std::getenv("SM3DL_CROUCH_JUMP_BUFFER");
    return value == nullptr || value[0] != '0';
#endif
  }();
  if (titleProfile.CrouchJumpBuffer && crouchJumpBuffer) {
    const uint64_t bufferedBefore = crouchJumpBufferState.Buffered;
    Sm3dlNativeGame::ApplyCrouchJumpBuffer(
        inputFrame, crouchJumpBufferState,
        singleScreenComposerStorage.has_value() &&
            singleScreenComposerStorage->Scene() ==
                Sm3dlNativeGame::CtrSingleScreenScene::Course);
    static const bool crouchJumpLog =
        std::getenv("SM3DL_CROUCH_JUMP_LOG") != nullptr;
    if (crouchJumpLog && crouchJumpBufferState.Buffered != bufferedBefore) {
      std::fprintf(stderr, "SM3DL_CROUCH_JUMP_BUFFER guest_frame=%u buffered=%llu\n",
                   static_cast<unsigned>(frameCount),
                   static_cast<unsigned long long>(crouchJumpBufferState.Buffered));
    }
  }
  if (nativeCandidateDispatch.TopScreenUiProfile &&
      Sm3dlNativeGame::ApplyTopScreenVersionChoiceReveal(
          inputFrame, uiLifecycleBridge.NativeVersionChoiceAwaitingReveal(),
          uiLifecycleBridge.NativeVersionChoicePrompting(),
          nativeCandidateDispatch.TopScreenVersionChoiceReveal)) {
    uiLifecycleBridge.RevealNativeVersionChoice();
  }
#if defined(SM3DL_DEVELOPER_TOOLS)
  UpdateInputBench(inputFrame);
  if (devLabStickX != 0 || devLabStickY != 0) {
    inputFrame.Hid.CirclePadX = devLabStickX;
    inputFrame.Hid.CirclePadY = devLabStickY;
  }
  inputFrame.Hid.Buttons |= devLabButtons;
#endif
  inputDiagnostics.Observe(inputFrame);
  if (inputFrame.Exit) {
    window.Close();
    return false;
  }
  return true;
}

// Before the guest runs a refresh: TopScreen input routing, the structural scenario, the guest clock to the
// next vblank, HID and DSP audio. False when the scenario closed the window.
bool NativeA32WindowSession::UpdateGuestServicesForRefresh(
    bool &topScreenStartRoutingEligible,
    Sm3dlNativeGame::NativeA32InputFrame &inputFrame) {
  auto &hostServices = *hostServicesStorage;
  auto &process = *processStorage;
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  auto &window = *windowPointer;
  auto &dspHle = *dspHleStorage;
#if defined(SM3DL_DEVELOPER_TOOLS)
  UpdateDevFreeCamera(inputFrame);
#endif
  const uint32_t topScreenButtons = inputFrame.Hid.Buttons;
  const uint32_t topScreenPressed =
      topScreenButtons &
      ~nativeCandidateDispatch.PreviousTopScreenButtons;
  const auto topScreenButton =
      [](Sm3dlNativeGame::NativeA32HidButton value) {
        return Sm3dlNativeGame::NativeA32HidButtonMask(value);
      };
  Sm3dlNativeGame::TopScreenDpadActionState topScreenDpadActions;
  Sm3dlNativeGame::TopScreenOcarinaState ocarinaOwner;
  const bool ocarinaOwnsDpad = nativeCandidateDispatch.TopScreenUiProfile &&
      Sm3dlNativeGame::ReadTopScreenOcarinaState(process.Memory(), &ocarinaOwner) &&
      ocarinaOwner.Active;
  if (nativeCandidateDispatch.TopScreenUiProfile &&
      topScreenStartRoutingEligible && !ocarinaOwnsDpad) {
    bool childLink = false;
    std::string childLinkError;
    if (!Sm3dlNativeGame::ReadTopScreenChildLink(
            process.Memory(), &childLink, &childLinkError)) {
      throw std::runtime_error("TopScreen Link age decode failed: " +
                               childLinkError);
    }
    Sm3dlNativeGame::TopScreenDpadPhysicalState dpadPhysical;
    dpadPhysical.ChildLink = childLink;
    constexpr std::array<Sm3dlNativeGame::NativeA32HidButton, 4>
        kDpadButtons{Sm3dlNativeGame::NativeA32HidButton::DpadUp,
                     Sm3dlNativeGame::NativeA32HidButton::DpadDown,
                     Sm3dlNativeGame::NativeA32HidButton::DpadLeft,
                     Sm3dlNativeGame::NativeA32HidButton::DpadRight};
    for (std::size_t direction = 0U;
         direction < kDpadButtons.size(); ++direction) {
      const auto mask = topScreenButton(kDpadButtons[direction]);
      dpadPhysical.Pressed[direction] =
          (topScreenPressed & mask) != 0U;
      dpadPhysical.Held[direction] =
          (topScreenButtons & mask) != 0U;
    }
    topScreenDpadActions = Sm3dlNativeGame::ResolveTopScreenDpadActions(
        activeTopScreenConfig, dpadPhysical);
  }
  const bool zrHeld = ThreeDsRecomp::Input::IsButtonHeld(
      inputFrame, ThreeDsRecomp::Input::Button::Zr);
  const bool zlHeld = ThreeDsRecomp::Input::IsButtonHeld(
      inputFrame, ThreeDsRecomp::Input::Button::Zl);
  Sm3dlNativeGame::TopScreenExtendedInputFrame sampledTopScreenInput = {
      .ZrHeld =
          zrHeld ||
          topScreenDpadActions.IsHeld(
              Sm3dlNativeGame::TopScreenDpadAction::ItemZr),
      .ZlHeld =
          zlHeld ||
          topScreenDpadActions.IsHeld(
              Sm3dlNativeGame::TopScreenDpadAction::ItemZl),
      .DpadLeftHeld =
          (inputFrame.Hid.Buttons &
           Sm3dlNativeGame::NativeA32HidButtonMask(
               Sm3dlNativeGame::NativeA32HidButton::DpadLeft)) != 0U,
      .DpadRightHeld =
          (inputFrame.Hid.Buttons &
           Sm3dlNativeGame::NativeA32HidButtonMask(
               Sm3dlNativeGame::NativeA32HidButton::DpadRight)) != 0U};
  sampledTopScreenInput.DpadUpHeld =
      (inputFrame.Hid.Buttons & topScreenButton(
          Sm3dlNativeGame::NativeA32HidButton::DpadUp)) != 0U;
  if (ocarinaOwnsDpad) {
    inputFrame.Hid.Buttons &= ~(topScreenButton(Sm3dlNativeGame::NativeA32HidButton::DpadLeft) |
                               (ocarinaOwner.Page == 12 ? topScreenButton(
                                   Sm3dlNativeGame::NativeA32HidButton::DpadUp) : 0U) |
                               topScreenButton(Sm3dlNativeGame::NativeA32HidButton::DpadRight));
  }
  sampledTopScreenInput.XHeld =
      (topScreenButtons &
       topScreenButton(Sm3dlNativeGame::NativeA32HidButton::X)) != 0U;
  sampledTopScreenInput.YHeld =
      (topScreenButtons &
       topScreenButton(Sm3dlNativeGame::NativeA32HidButton::Y)) != 0U;
  sampledTopScreenInput.GameplayDpadActionsOwned = true;
  sampledTopScreenInput.RestorationLayout =
      activeTopScreenConfig.HudLayout ==
      Sm3dlNativeGame::TopScreenHudLayout::Restoration;
  nativeCandidateDispatch.TopScreenInputClock.ObserveGuest(sampledTopScreenInput);
  if (nativeCandidateDispatch.TopScreenUiProfile &&
      activeTopScreenConfig.FreeCameraEnabled &&
      nativeControlPollingState.GameplayMouseOwned) {
    nativeCandidateDispatch.TopScreenCameraInput.Observe(
        inputFrame.CStick);
  } else if (inputFrame.CStick.Kind ==
             Sm3dlNativeGame::NativeFreeCameraInputKind::Absolute) {
    nativeCandidateDispatch.TopScreenCameraInput.Observe(
        inputFrame.CStick);
  } else {
    nativeCandidateDispatch.TopScreenCameraInput.Reset();
  }
  if (nativeCandidateDispatch.TopScreenUiProfile) {
    const uint32_t buttons = inputFrame.Hid.Buttons;
    const uint32_t pressed =
        buttons & ~nativeCandidateDispatch.PreviousTopScreenButtons;
    const auto button = [](Sm3dlNativeGame::NativeA32HidButton value) {
      return Sm3dlNativeGame::NativeA32HidButtonMask(value);
    };
    const bool gameplayViewPressed = topScreenDpadActions.WasPressed(
        Sm3dlNativeGame::TopScreenDpadAction::View);
    const bool gameplayOcarinaPressed =
        topScreenDpadActions.WasPressed(
            Sm3dlNativeGame::TopScreenDpadAction::Ocarina);
    const bool leftShoulderHeld =
        (buttons &
         button(Sm3dlNativeGame::NativeA32HidButton::L)) != 0U;
    const bool rightShoulderHeld =
        (buttons &
         button(Sm3dlNativeGame::NativeA32HidButton::R)) != 0U;
    bool selectPressed =
        (pressed &
         button(Sm3dlNativeGame::NativeA32HidButton::Select)) != 0U;
    // R6 (2.1.1 0x005D5730..5BC0): on an open Items/Gear page SELECT toggles
    // the item description; it reaches the gameplay routes (minimap, Save)
    // only while the pause controller is in its gameplay state.
    if (Sm3dlNativeGame::TopScreenItemDescriptionInputs description;
        Sm3dlNativeGame::ReadTopScreenItemDescriptionInputs(process.Memory(), &description)) {
      auto &descriptionRuntime = *nativeCandidateDispatch.ItemDescription;
      if (Sm3dlNativeGame::UpdateTopScreenItemDescription(
              description, selectPressed, descriptionRuntime.VisibleState())) {
        descriptionRuntime.CountToggle();
        std::string soundError;
        if (!Sm3dlNativeGame::PlayTopScreenUiSound(process, 0x01000498U,
                                                   kTopScreenDirectCallReturn, &soundError))
          throw std::runtime_error("TopScreen description sound failed: " + soundError);
      }
      if (selectPressed && Sm3dlNativeGame::TopScreenItemDescriptionOwnsSelect(description)) {
        selectPressed = false;
        inputFrame.Hid.Buttons &= ~button(Sm3dlNativeGame::NativeA32HidButton::Select);
      }
    }
    if (topScreenDpadActions.WasPressed(
            Sm3dlNativeGame::TopScreenDpadAction::MinimapToggle) ||
        (selectPressed &&
         activeTopScreenConfig.SelectAction ==
             Sm3dlNativeGame::TopScreenSelectAction::MinimapToggle)) {
      SetTopScreenSessionMinimapVisible(
          !activeTopScreenConfig.MinimapVisible);
    }
    if (selectPressed &&
        activeTopScreenConfig.SelectAction ==
            Sm3dlNativeGame::TopScreenSelectAction::MinimapToggle) {
      inputFrame.Hid.Buttons &=
          ~button(Sm3dlNativeGame::NativeA32HidButton::Select);
    }
    // 2.1.1 0x005D5BC0..0x005D5C70 (issue 80): the source port disables the
    // native Save route at 0x0042EC2C, so SELECT opens Save/Quit through the
    // pause transaction, delivered at the native UI input boundary.
    if (selectPressed &&
        activeTopScreenConfig.SelectAction ==
            Sm3dlNativeGame::TopScreenSelectAction::SaveScreen) {
      nativeCandidateDispatch.PauseTransaction->RequestSelectSave();
      nativeCandidateDispatch.ItemDescription->Hide();
      inputFrame.Hid.Buttons &=
          ~button(Sm3dlNativeGame::NativeA32HidButton::Select);
    }

    if (gameplayViewPressed || gameplayOcarinaPressed) {
      ++nativeCandidateDispatch.TopScreenGameplayDpadAttempts;
      Sm3dlNativeGame::TopScreenGameplayDpadResult dpadResult;
      std::string dpadError;
      if (!Sm3dlNativeGame::PrepareTopScreenGameplayDpadGuest(
              process.Memory(),
              {.ViewPressed = gameplayViewPressed,
               .OcarinaPressed = gameplayOcarinaPressed,
               .LeftShoulderHeld = leftShoulderHeld,
               .RightShoulderHeld = rightShoulderHeld},
              &dpadResult, &dpadError)) {
        throw std::runtime_error(
            "TopScreen gameplay D-pad prepare failed: " + dpadError);
      }
      nativeCandidateDispatch.TopScreenNaviViewActivations +=
          dpadResult.NaviViewActivated ? 1U : 0U;
      if (dpadResult.OcarinaQueryRequired) {
        ++nativeCandidateDispatch.TopScreenOcarinaQueries;
        uint32_t nativeEligibility = 0U;
        constexpr std::array<std::uint32_t, 0> kNoArguments{};
        if (!process.InvokeFunctionWithResult(
                kTopScreenOcarinaEligibility, kNoArguments,
                kTopScreenDirectCallReturn, &nativeEligibility,
                &dpadError) ||
            !Sm3dlNativeGame::CommitTopScreenGameplayOcarinaGuest(
                process.Memory(), nativeEligibility, &dpadResult,
                &dpadError)) {
          throw std::runtime_error(
              "TopScreen ocarina D-pad route failed: " + dpadError);
        }
        nativeCandidateDispatch.TopScreenOcarinaActivations +=
            dpadResult.OcarinaActivated ? 1U : 0U;
      }
    }
    std::string gameplayActionError;
    if (const auto sound = uiLifecycleBridge.TakeOcarinaGuideSound(); sound != 0U) {
      if (!Sm3dlNativeGame::PlayTopScreenUiSound(
              process, sound, kTopScreenDirectCallReturn, &gameplayActionError)) {
        throw std::runtime_error("TopScreen ocarina guide sound failed: " + gameplayActionError);
      }
    }
    if (!Sm3dlNativeGame::ConsumeTopScreenGameplayActions(
            process, topScreenDpadActions,
            nativeCandidateDispatch.TopScreenInput.ZrPressed ||
                nativeCandidateDispatch.TopScreenInput.ZlPressed,
            kTopScreenDirectCallReturn,
            &nativeCandidateDispatch.TopScreenGameplayActionRuntime,
            &nativeCandidateDispatch.TopScreenGameplayActions,
            &gameplayActionError)) {
      throw std::runtime_error(
          "TopScreen gameplay action failed: " +
          gameplayActionError);
    }
    nativeCandidateDispatch.PreviousTopScreenButtons = buttons;
    nativeCandidateDispatch.TopScreenItems.DirectItemId =
        nativeCandidateDispatch.TopScreenGameplayActionRuntime.DirectItem.ActiveItemId;
    nativeCandidateDispatch.PauseTransaction->AgeUndelivered();
    Sm3dlNativeGame::TopScreenPauseDrawInputs pauseInputs;
    if (!Sm3dlNativeGame::ReadTopScreenPauseDrawInputs(process.Memory(),
                                                       &pauseInputs)) {
      nativeCandidateDispatch.TopScreenPauseAotBarrier = true;
    } else {
      // ChildStates: [0] Gear 0x00504484, [1] Items 0x0050672C,
      // [2] Dungeon/World Map 0x00506CE8.
      Sm3dlNativeGame::ObserveTopScreenStartRoutingPage(
          pauseInputs.ChildStates[1] != 0U, pauseInputs.ChildStates[0] != 0U,
          pauseInputs.ChildStates[2] != 0U,
          nativeCandidateDispatch.TopScreenStartRouting);
      const auto closePlan =
          Sm3dlNativeGame::ResolveTopScreenPauseStartClose(
              pauseInputs,
              (pressed &
               button(Sm3dlNativeGame::NativeA32HidButton::Start)) != 0U);
      // The transactions run inside this refresh's native UI update
      // (sm3dl_top_screen_pause_transaction.h), not here: the guest may be
      // suspended inside a routine whose tail would undo them.
      if (closePlan.Page !=
          Sm3dlNativeGame::TopScreenPauseClosePage::None) {
        nativeCandidateDispatch.PauseTransaction->RequestStartClose();
        Sm3dlNativeGame::MarkTopScreenStartCloseGestureConsumed(
            nativeCandidateDispatch.TopScreenStartRouting);
        inputFrame.Hid.Buttons &=
            ~button(Sm3dlNativeGame::NativeA32HidButton::Start);
        // START wins: a pending Save/Quit of the same page is dropped.
        nativeCandidateDispatch.TopScreenPauseSystemOpen = {};
      } else if (nativeCandidateDispatch.TopScreenStartRouting.OpenRequested) {
        nativeCandidateDispatch.PauseTransaction->RequestOpenLastPage(
            nativeCandidateDispatch.TopScreenStartRouting.LastPage);
      } else if (activeTopScreenConfig.ExitItemsToSaveScreen) {
        const auto systemOpenPlan =
            Sm3dlNativeGame::ResolveTopScreenPauseBSystemOpen(
                pauseInputs,
                (pressed &
                 button(Sm3dlNativeGame::NativeA32HidButton::B)) != 0U,
                nativeCandidateDispatch.TopScreenPauseSystemOpen);
        if (systemOpenPlan.Page !=
            Sm3dlNativeGame::TopScreenPauseClosePage::None) {
          nativeCandidateDispatch.PauseTransaction->RequestSystemOpen(
              systemOpenPlan);
          // 0x005D5478..5558: B-to-Save clears the description.
          nativeCandidateDispatch.ItemDescription->Hide();
        }
      }
      const bool sceneRuntimeRoute = pauseInputs.HasScene &&
                                     pauseInputs.SceneMode == 3U &&
                                     (pauseInputs.RuntimeMode == 1U ||
                                      pauseInputs.RuntimeMode == 2U);
      nativeCandidateDispatch.TopScreenPauseAotBarrier =
          sceneRuntimeRoute ||
          Sm3dlNativeGame::ResolveTopScreenPauseRouteActive(
              pauseInputs,
              &nativeCandidateDispatch.TopScreenAotPauseRoute);
    }
  }
  nativeCandidateDispatch.TopScreenStartRouting.OpenRequested = false;
  if (scenarioBootstrap.has_value() && !scenarioBootstrap->Finished()) {
    std::string scenarioError;
    if (!scenarioBootstrap->Advance(
            process, sceneViewProbe.Stats().LastPlayStateAddress,
            frameCount, &scenarioError)) {
      std::cerr << "sm3dl_native_game: structural scenario failed: "
                << scenarioError << '\n';
      if (launch.ScenarioStrict) {
        scriptedExit = true;
        window.Close();
        return false;
      }
    }
    if (launch.ScenarioAutoExit && scenarioBootstrap->Complete()) {
      scriptedExit = true;
      window.Close();
      return false;
    }
  }
#if defined(SM3DL_DEVELOPER_TOOLS)
  // F1 > Dev Tools warps run at the same guest-frame boundary as the
  // structural scenarios, through the same native transition request.
  if (devWarp != nullptr) {
    if (devWarpGuest == nullptr) devWarpGuest = Sm3dlNativeGame::MakeDevWarpProcessGuest(process);
    devWarp->Advance(*devWarpGuest, sceneViewProbe.Stats().LastPlayStateAddress, frameCount);
    UpdateDevFreeCameraTour(frameCount);
    if (devLab) UpdateDevLab(frameCount);
  }
#endif
  refreshTickRemainder += kCtrArm11TicksPerSecond;
  nextVblankTick += refreshTickRemainder / kGuestDisplayRefreshRate;
  refreshTickRemainder %= kGuestDisplayRefreshRate;
  const auto clockStart = std::chrono::steady_clock::now();
  const auto clockResolution = AdvanceGuestClockTo(
      process, hostServices, processResult, nextVblankTick,
      launch.WholeAotBlockBudget);
  const double clockSeconds = SecondsSince(clockStart);
  phaseTiming.GuestClockSeconds += clockSeconds;
  phaseTiming.GuestSeconds += clockSeconds;
  if (clockResolution.OvershootTicks != 0U) {
    ++lateVblankDeadlineCount;
    maximumVblankDeadlineOvershootTicks =
        std::max(maximumVblankDeadlineOvershootTicks,
                 clockResolution.OvershootTicks);
  }
  const auto hidUpdate = hostServices.AdvanceHidToCurrentTick(
      process.Memory(), inputFrame.Hid);
  if (hidUpdate.Status ==
      Sm3dlNativeGame::NativeA32CtrHidUpdateStatus::Failed) {
    throw std::runtime_error(
        "native HID sample could not be written to shared memory");
  }
  if (hidUpdate.EventsSignaled &&
      processResult.Kind !=
          Sm3dlNativeGame::NativeA32ProcessRunKind::Terminated) {
    phaseStart = std::chrono::steady_clock::now();
    processResult =
        RunUntilGuestWait(process, launch.WholeAotBlockBudget);
    phaseTiming.GuestSeconds += SecondsSince(phaseStart);
    RequireRunnableGuest(processResult);
  }
  const uint32_t dspAudioFrames =
      hostServices.TakePendingDspAudioFrames();
  // config/audio_deferred: the DSP frames of this refresh (HLE mix and the
  // guest sound thread they wake) run after the host frame is presented,
  // off the path to the render thread's handoff (DeliverDspAudioFrames).
  if (deferDspAudio)
    deferredDspAudioFrames += dspAudioFrames;
  else
    DeliverDspAudioFrames(dspAudioFrames);
#if !defined(__SWITCH__)
  // SM3DL_VERIFY_FLAT_READ=1: the inline read table against the page
  // table at every refresh (a scan of 2^20 entries).
  {
    static const bool verifyFlatRead =
        std::getenv("SM3DL_VERIFY_FLAT_READ") != nullptr;
    if (verifyFlatRead && !process.Memory().FlatReadTableConsistent()) {
      throw std::runtime_error(
          "guest memory: the inline read table differs from the page table");
    }
  }
#endif
  if (!hostServices.SignalVBlank(process.Memory())) {
    throw std::runtime_error(
        "native VBlank could not enter the GSP relay queue");
  }
  // O provedor GSP já contou o VBlank dentro do host; o dos PCs conta aqui
  // (só estatística de ritmo, não muda o jogo).
  if (frameBoundaryProvider != nullptr &&
      frameBoundaryProvider->Source() !=
          Sm3dlNativeGame::CtrFrameBoundarySource::GspPresent) {
    frameBoundaryProvider->ObserveVBlank();
  }
  ++vblankCount;
  // SM3DL_GUEST_STATE_DUMP=<N>: threads, último SVC e IPC a cada N VBlanks.
  if (guestStateDumper != nullptr && guestStateDumper->Due(vblankCount)) {
    const std::string dump = guestStateDumper->Format(
        process, hostServices, vblankCount, inputFrame.Hid.Buttons);
    std::fwrite(dump.data(), 1, dump.size(), stderr);
    std::fflush(stderr);
  }
  return true;
}

// One DSP audio frame at a time: HLE mix, then the DSP interrupt and the
// guest threads it wakes (the sound thread), then the host audio output.
void NativeA32WindowSession::DeliverDspAudioFrames(uint32_t dspAudioFrames) {
  // Half-step presents: while a refresh is paused the main guest thread is
  // ready in the middle of its step, and running the guest for the sound
  // thread here would run it on to the end of the step. The frames wait for
  // the pass that finishes the refresh (they arrive as late as they do when
  // a whole step is one pass).
  if (guestRefreshInterrupted) {
    deferredDspAudioFrames += dspAudioFrames;
    return;
  }
  auto &hostServices = *hostServicesStorage;
  auto &process = *processStorage;
  auto &dspHle = *dspHleStorage;
  // Storage kept across refreshes (no allocation per refresh); the samples
  // are the same.
  std::vector<int16_t> &audioSamples = refreshAudioSamples;
  audioSamples.clear();
  audioSamples.reserve(static_cast<size_t>(dspAudioFrames) * 320U);
  for (uint32_t audioFrame = 0; audioFrame < dspAudioFrames;
       ++audioFrame) {
    const size_t frameSampleOffset = audioSamples.size();
    const auto dspMixStart = std::chrono::steady_clock::now();
    CpuProbe::Scope cpuDsp(CpuProbe::Phase::Dsp);
    if (!dspHle.ProcessFrame(process.Memory(), audioSamples, &error)) {
      throw std::runtime_error("native DSP HLE mix failed: " + error);
    }
    phaseTiming.DspMixSeconds += SecondsSince(dspMixStart);
    cpuDsp.Stop();
    pcmContinuityDiagnostics.ObserveFrame(
        dspStats.FramesMixed, std::span<const int16_t>(audioSamples)
                            .subspan(frameSampleOffset));
    ++dspStats.FramesMixed;
    dspStats.FramesSuppressed += launch.DisableAudio ? 1U : 0U;
    if (!hostServices.SignalDspAudioFrame()) {
      break;
    }
    phaseStart = std::chrono::steady_clock::now();
    processResult =
        RunUntilGuestWait(process, launch.WholeAotBlockBudget);
    phaseTiming.GuestSeconds += SecondsSince(phaseStart);
    RequireRunnableGuest(processResult);
  }
  for (const int16_t sample : audioSamples) {
    const int32_t magnitude = std::abs(static_cast<int32_t>(sample));
    dspStats.PeakMagnitude = std::max(dspStats.PeakMagnitude, magnitude);
    dspStats.NonzeroSamples += sample != 0 ? 1U : 0U;
    const uint16_t bits = static_cast<uint16_t>(sample);
    dspStats.PcmFnv1a64 ^= static_cast<uint8_t>(bits);
    dspStats.PcmFnv1a64 *= 1099511628211ULL;
    dspStats.PcmFnv1a64 ^= static_cast<uint8_t>(bits >> 8U);
    dspStats.PcmFnv1a64 *= 1099511628211ULL;
  }
  dspStats.SamplesMixed += audioSamples.size() / 2U;
  if (!launch.AudioPcmDumpPath.empty()) {
    pcmDumpSamples.insert(pcmDumpSamples.end(), audioSamples.begin(),
                          audioSamples.end());
  }
  if (hostAudioStream != nullptr && !audioSamples.empty()) {
    // Stretch, resampling and the device queue run on the audio worker.
    const auto audioOutputStart = std::chrono::steady_clock::now();
    hostAudioStream->Submit(audioSamples);
    phaseTiming.AudioOutputSeconds += SecondsSince(audioOutputStart);
  } else if (hostAudioStream == nullptr && !launch.DisableAudio &&
             audioPlayer != nullptr && audioPlayer->IsInitialized() &&
             !audioSamples.empty()) {
    const auto audioOutputStart = std::chrono::steady_clock::now();
    CpuProbe::Scope cpuAudio(CpuProbe::Phase::AudioOutput);
    const int32_t bufferedBefore = audioPlayer->Buffered();
    const std::vector<int16_t> *outputSamples = &audioSamples;
    if (hostAudioResampler.has_value()) {
      // Keep the host queue at its target by nudging the conversion ratio
      // (at most 0.5%, a few cents) instead of letting rate mismatch end in
      // underruns or dropped chunks.
      const double target =
          std::max<double>(audioPlayer->GetDesiredBuffered(), 1.0);
      hostAudioQueueEstimate =
          hostAudioQueueEstimate < 0.0
              ? static_cast<double>(bufferedBefore)
              : hostAudioQueueEstimate +
                    0.05 * (static_cast<double>(bufferedBefore) -
                            hostAudioQueueEstimate);
      hostAudioResampler->SetRateAdjustment(std::clamp(
          (hostAudioQueueEstimate - target) / target * 0.01, -0.005, 0.005));
      hostAudioResampled.clear();
      hostAudioResampler->Process(audioSamples, hostAudioResampled);
      outputSamples = &hostAudioResampled;
    }
    if (!outputSamples->empty()) {
      audioPlayer->Play(
          reinterpret_cast<const uint8_t *>(outputSamples->data()),
          outputSamples->size() * sizeof(int16_t));
    }
    audioOutputDiagnostics.Observe(
        frameCount, bufferedBefore, audioPlayer->Buffered(),
        outputSamples->size() / 2U, audioPlayer->GetDesiredBuffered());
    phaseTiming.AudioOutputSeconds += SecondsSince(audioOutputStart);
  }
}

// Runs the guest until it waits and drains the PICA work it submitted during the refresh.
void NativeA32WindowSession::RunGuestRefresh(
    std::chrono::steady_clock::time_point hostFrameGuestStart,
    bool loadBoostCatchingUp) {
  auto &hostServices = *hostServicesStorage;
  auto &process = *processStorage;
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  const auto &picaMemoryView = *picaMemoryViewStorage;
  auto &submissionQueue = *submissionQueueStorage;
  auto &picaSemanticTrace = *picaSemanticTraceStorage;
  // Half-step presents (sm3dl_native_half_step.h): this call finishes a
  // refresh that the previous pass paused in its first guest run, or it may
  // pause the one it starts.
  const bool resumingRefresh = std::exchange(guestRefreshInterrupted, false);
  const bool mayPauseRefresh =
      std::exchange(halfStepArmed, false) && !resumingRefresh;
  if (!resumingRefresh) {
    interruptedRefreshSeconds = 0.0;
    // PPF unblocks the current guest refresh, not the next presentation.
    // The dependency capture keeps its plans for the complete visual frame.
    (void)FlushNativeDependencies();
  }
  // GX worker: the guest run also comes back when the worker has finished a
  // request, so that its completion reaches the guest while other guest
  // threads still have work, and the drain loop below goes on until the
  // guest waits, the worker has nothing left and nothing is pending.
  auto *const gxWorker =
      gxWorkerStorage.has_value() ? &*gxWorkerStorage : nullptr;
  const std::atomic<bool> *const gxAttention =
      gxWorker != nullptr ? &gxWorker->Attention() : nullptr;
  if (gxWorker != nullptr && !resumingRefresh) {
    // config/gx_hold_early (SM3DL_GX_HOLD_EARLY on the desktop; on unless
    // it starts with 0, turned by the comparison cycle's "gxhold" and the
    // settings menu): a hold after a raw texture copy ends after 30 refreshes without
    // a read of a deferred range instead of 240 (NativePicaGxWorker).
    static const bool gxHoldEarlyConfigured = [] {
#if defined(__SWITCH__)
      if (std::FILE *file = std::fopen("sdmc:/switch/sm3dl/config/gx_hold_early", "rb")) {
        const int first = std::fgetc(file);
        std::fclose(file);
        return first != '0';
      }
      // On by default since 2026-11-29 (smoother world maps); 0 turns it off.
      return true;
#else
      const char *value = std::getenv("SM3DL_GX_HOLD_EARLY");
      return value == nullptr || value[0] != '0';
#endif
    }();
    const bool gxHoldEarly =
        gxHoldEarlyConfigured != Fast::PicaAbCycle::Toggled(Fast::PicaAbCycle::kGxHold);
    gxWorker->TickRefresh(Sm3dlNativeGame::NativeA32DeferredReadResolves(), gxHoldEarly);
  }
  const auto guestAtWaitBoundary = [&] {
    return processResult.Kind !=
               Sm3dlNativeGame::NativeA32ProcessRunKind::Yielded ||
           process.OnlyBackgroundThreadsReady();
  };
  phaseStart = std::chrono::steady_clock::now();
  const auto guestRefreshStart = phaseStart;
  std::optional<std::chrono::steady_clock::time_point> pauseRefreshAt;
  if (mayPauseRefresh) {
    if (const auto after = halfStepPresents.PauseAfterSeconds()) {
      pauseRefreshAt =
          guestRefreshStart +
          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
              std::chrono::duration<double>(*after));
    }
  }
  // A run that may be paused does not come back for the GX worker: the
  // queue is first drained after the pause, so until then no draw of this
  // refresh has left it (the worker goes on with what it was given; the
  // completions it produces wait for the drain loop).
  processResult = RunUntilGuestWait(
      process, launch.WholeAotBlockBudget,
      pauseRefreshAt.has_value() ? nullptr : gxAttention,
      pauseRefreshAt.has_value() ? &*pauseRefreshAt : nullptr);
  phaseTiming.GuestSeconds += SecondsSince(phaseStart);
  RequireRunnableGuest(processResult);
  if (pauseRefreshAt.has_value() && !guestAtWaitBoundary() &&
      std::chrono::steady_clock::now() >= *pauseRefreshAt) {
    // Paused before any of this refresh's draws left the queue: the pass
    // presents the in-between picture and the next pass finishes the
    // refresh (the first thing it does).
    guestRefreshInterrupted = true;
    interruptedRefreshSeconds = SecondsSince(guestRefreshStart);
    ++halfStepPauses;
    return;
  }

  phaseStart = std::chrono::steady_clock::now();
  const auto picaSubmitStart = phaseStart;
  CpuProbe::Scope cpuQueue(CpuProbe::Phase::PicaQueue);
  size_t drainPassesThisRefresh = 0;
  bool refreshHadNativeDraws = false;
  size_t refreshTraceDraws = 0, refreshTraceTransfers = 0, refreshTraceFills = 0;
  // Load boost: while a low-priority guest thread (a loader) is still ready
  // and the refresh has time left, it gets more slices. The drain loop goes
  // on after each batch, so anything a woken foreground thread submits is
  // handled as in any other pass.
  bool refreshBoosted = false;
  unsigned boostSlices = 0;
  const auto boostLowPriorityThreads = [&]() -> bool {
    constexpr unsigned kSlicesPerBatch = 8U;
    bool ran = false;
    for (unsigned slice = 0; slice < kSlicesPerBatch; ++slice) {
      const bool lowPriorityReady =
          processResult.Kind ==
              Sm3dlNativeGame::NativeA32ProcessRunKind::Yielded &&
          process.OnlyBackgroundThreadsReady();
      if (!loadBoost.Allows(lowPriorityReady,
                            SecondsSince(hostFrameGuestStart),
                            loadBoostCatchingUp, refreshHadNativeDraws)) {
        break;
      }
      const auto sliceStart = std::chrono::steady_clock::now();
      processResult =
          RunUntilGuestWait(process, launch.WholeAotBlockBudget, gxAttention);
      const double boostSliceSeconds = SecondsSince(sliceStart);
      phaseTiming.GuestSeconds += boostSliceSeconds;
      phaseTiming.GuestInsidePicaSubmitSeconds += boostSliceSeconds;
      phaseTiming.PicaSubmitBoostSeconds += boostSliceSeconds;
      RequireRunnableGuest(processResult);
      ran = true;
      ++boostSlices;
    }
    refreshBoosted = refreshBoosted || ran;
    return ran;
  };
  const auto resumeGuestForGxWorker = [&] {
    const auto resumeStart = std::chrono::steady_clock::now();
    processResult =
        RunUntilGuestWait(process, launch.WholeAotBlockBudget, gxAttention);
    const double resumedGuestSeconds = SecondsSince(resumeStart);
    phaseTiming.GuestSeconds += resumedGuestSeconds;
    phaseTiming.GuestInsidePicaSubmitSeconds += resumedGuestSeconds;
    RequireRunnableGuest(processResult);
  };
  while (drainPassesThisRefresh < kMaximumPicaDrainPassesPerRefresh) {
    bool gxWorkerDelivered = false;
    if (gxWorker != nullptr) {
      if (guestAtWaitBoundary()) {
        // Nothing else to do on this thread: wait for the worker.
        const auto waitStart = std::chrono::steady_clock::now();
        gxWorker->WaitIdle();
        phaseTiming.PicaSubmitWaitSeconds += SecondsSince(waitStart);
      }
    }
    const auto deliverStart = std::chrono::steady_clock::now();
    if (gxWorker != nullptr) {
      gxWorker->Attention().store(false, std::memory_order_release);
      gxWorkerDelivered =
          hostServices.DeliverFinishedPicaJobs(process.Memory()) != 0U;
    }
    PublishNativeSceneView();
    auto &draws = drainedDraws;
    std::vector<Sm3dlNativeGame::Sm3dlPicaCompletionSubmission> completions;
    std::vector<Sm3dlNativeGame::Sm3dlPicaDisplayTransferSubmission>
        displayTransfers;
    std::vector<Sm3dlNativeGame::Sm3dlPicaMemoryFillSubmission> memoryFills;
    submissionQueue.TakePendingAll(draws, completions, displayTransfers,
                                   memoryFills);
    phaseTiming.PicaSubmitDeliverSeconds += SecondsSince(deliverStart);
    if (draws.empty() && completions.empty() &&
        displayTransfers.empty() && memoryFills.empty()) {
      if (gxWorker != nullptr) {
        if (gxWorkerDelivered || !guestAtWaitBoundary()) {
          // Interrupts were delivered, or the guest only came back for the
          // worker: it goes on.
          resumeGuestForGxWorker();
          continue;
        }
        if (gxWorker->Busy() || gxWorker->FinishedPending()) {
          continue;  // the next pass waits for the worker
        }
      }
      if (boostLowPriorityThreads()) {
        continue;
      }
      break;
    }
    ++drainPassesThisRefresh;
    ++picaStats.PicaDrainPassCount;
    refreshHadNativeDraws = refreshHadNativeDraws || !draws.empty();
    refreshTraceDraws += draws.size();
    refreshTraceTransfers += displayTransfers.size();
    refreshTraceFills += memoryFills.size();
    const bool suppressTopScreenFrontendBackdrop =
        Sm3dlNativeGame::ShouldSuppressTopScreenFrontendBackdrop(
            launch.UiProfile,
            uiLifecycleBridge.NativeFrontendPresentationActive());
    // The native menu backdrops TopScreen removes: the shared
    // CommonBackground00 of File Select and Name Entry, and the version
    // choice's own background.
    std::array<std::optional<uint32_t>, 2> frontendBackdropPhysicalAddresses{};
    if (suppressTopScreenFrontendBackdrop) {
      const std::array<std::optional<uint32_t>, 2> frontendBackdropGuestAddresses{
          uiLifecycleBridge.NativePauseSharedTextureGuestAddress(
              sm3dl::ui::UiPauseSharedTextureSlot::CommonBackground00),
          uiLifecycleBridge.NativeVersionChoiceBackdropGuestAddress()};
      for (size_t index = 0; index < frontendBackdropGuestAddresses.size();
           ++index) {
        if (frontendBackdropGuestAddresses[index].has_value()) {
          frontendBackdropPhysicalAddresses[index] =
              picaMemoryView.TranslateGuest(
                  *frontendBackdropGuestAddresses[index], 1U);
        }
      }
    }
    const auto usesFrontendBackdrop =
        [&](const Sm3dlNativeGame::Sm3dlPicaDecodedDrawState& state) {
          return std::any_of(
              state.Textures.begin(), state.Textures.end(),
              [&](const auto &texture) {
                return texture.Enabled &&
                       std::any_of(frontendBackdropPhysicalAddresses.begin(),
                                   frontendBackdropPhysicalAddresses.end(),
                                   [&](const auto &address) {
                                     return address.has_value() &&
                                            texture.PhysicalAddress == *address;
                                   });
              });
        };
    std::vector<Sm3dlNativeGame::TopScreenFrontendCanvas>
        frontendBackdropCanvases;
    const auto rememberFrontendBackdropCanvas =
        [&](const Sm3dlNativeGame::Sm3dlPicaDecodedDrawState& state) {
          if (state.Framebuffer.ColorPhysicalAddress != 0U &&
              std::none_of(frontendBackdropCanvases.begin(),
                           frontendBackdropCanvases.end(),
                           [&](const auto& canvas) {
                             return canvas.Matches(state);
                           })) {
            frontendBackdropCanvases.push_back(
                {state.Framebuffer.ColorPhysicalAddress, state.Viewport});
          }
        };
    if (suppressTopScreenFrontendBackdrop) {
      for (const auto &draw : draws) {
        if (usesFrontendBackdrop(draw.State)) {
          rememberFrontendBackdropCanvas(draw.State);
        }
      }
    }
    bool signaledPicaCompletion = false;
    size_t completionIndex = 0;
    size_t memoryFillIndex = 0;
    size_t displayTransferIndex = 0;
    const auto submitMemoryFill =
        [&](const Sm3dlNativeGame::Sm3dlPicaMemoryFillSubmission &fill) {
          picaSemanticTrace.RecordMemoryFill(
              presentationFrameCount, frameCount, fill);
          picaPresentationScheduler.Capture(fill);
          if (fill.CompletionId != 0U) {
            if (!fill.Interrupt.has_value() ||
                !hostServices.SignalPicaInterrupt(process.Memory(),
                                                  *fill.Interrupt)) {
              throw std::runtime_error(
                  "native PICA memory fill completion "
                  "could not enter the GSP relay queue");
            }
            if (*fill.Interrupt ==
                Sm3dlNativeGame::Sm3dlPicaInterruptId::P3d) {
              ++picaStats.CompletedP3dCount;
            } else if (*fill.Interrupt ==
                       Sm3dlNativeGame::Sm3dlPicaInterruptId::Ppf) {
              ++picaStats.CompletedPpfCount;
            }
            ++picaStats.RecordedCompletionCount;
            signaledPicaCompletion = true;
          }
        };
    const auto submitDisplayTransfer =
        [&](const Sm3dlNativeGame::Sm3dlPicaDisplayTransferSubmission
                &transfer) {
          const auto topFramebuffer = hostServices.TopFramebuffer();
          const bool selectedForTop = topFramebuffer.has_value() &&
                                      (transfer.Transfer.OutputAddress ==
                                           topFramebuffer->AddressLeft ||
                                       transfer.Transfer.OutputAddress ==
                                           topFramebuffer->AddressRight);
          picaSemanticTrace.RecordDisplayTransfer(
              presentationFrameCount, frameCount, transfer,
              selectedForTop, suppressTopScreenFrontendBackdrop);
          if (launch.ExtendedDiagnostics) {
            if (displayTransferEvents.size() == 64U) {
              displayTransferEvents.erase(displayTransferEvents.begin());
            }
            displayTransferEvents.push_back({
                {"input_address", transfer.Transfer.InputAddress},
                {"output_address", transfer.Transfer.OutputAddress},
                {"input_physical_address", transfer.InputPhysicalAddress},
                {"output_physical_address",
                 transfer.OutputPhysicalAddress},
                {"input_size", transfer.Transfer.InputSize},
                {"output_size", transfer.Transfer.OutputSize},
                {"flags", transfer.Transfer.Flags},
                {"texture_copy_bytes", transfer.Transfer.TextureCopyBytes},
                {"after_draw_submission_id",
                 transfer.AfterDrawSubmissionId},
                {"signals_guest_interrupt", transfer.SignalInterrupt},
                {"selected_for_top_at_submission", selectedForTop},
                {"topscreen_frontend_backdrop_suppression_active",
                 suppressTopScreenFrontendBackdrop},
            });
            if (transfer.Transfer.TextureCopyBytes != 0U) {
              // Same span the backend writes: byte count plus the per-row
              // gap, so every byte the copy materializes is inside the
              // watch. For a raw copy OutputSize carries the native
              // width/height pair in 16-byte units (see the bridge).
              const uint32_t copySize =
                  transfer.Transfer.TextureCopyBytes & ~15U;
              const uint32_t copyGap =
                  (transfer.Transfer.OutputSize >> 16U) * 16U;
              const uint32_t copyWidth =
                  copyGap == 0U
                      ? copySize
                      : (transfer.Transfer.OutputSize & 0xFFFFU) * 16U;
              if (copySize != 0U && copyWidth != 0U) {
                const uint64_t copyEnd =
                    uint64_t{transfer.OutputPhysicalAddress} + copySize +
                    uint64_t{(copySize - 1U) / copyWidth} * copyGap;
                const auto copySpan = static_cast<size_t>(
                    std::min<uint64_t>(copyEnd, uint64_t{1} << 32) -
                    transfer.OutputPhysicalAddress);
                // The memory object is indexed by guest addresses: the
                // transfer names a physical destination, so it has to be
                // translated before anything can be trapped. A span that
                // does not translate is skipped rather than watched at the
                // wrong address.
                const auto watchGuest = picaMemoryView.Translate(
                    transfer.OutputPhysicalAddress, copySpan);
                if (watchGuest.has_value()) {
                  const std::pair<uint32_t, uint32_t> watched{
                      *watchGuest,
                      *watchGuest + static_cast<uint32_t>(copySpan)};
                  if (std::find(rawCopyWatchRanges.begin(),
                                rawCopyWatchRanges.end(),
                                watched) == rawCopyWatchRanges.end()) {
                    rawCopyWatchRanges.push_back(watched);
                    process.Memory().SetRangeWatch(rawCopyWatchRanges);
                  } else if (!process.Memory().RangeWatchActive()) {
                    process.Memory().SetRangeWatch(rawCopyWatchRanges);
                  }
                }
              }
            }
          }
          picaPresentationScheduler.Capture(transfer);
          if (transfer.SignalInterrupt && transfer.Transfer.TextureCopyBytes == 0U) {
            if (!hostServices.SignalPicaInterrupt(
                    process.Memory(),
                    Sm3dlNativeGame::Sm3dlPicaInterruptId::Ppf)) {
              throw std::runtime_error(
                  "native PICA display transfer completion could not "
                  "enter the GSP relay queue");
            }
            ++picaStats.CompletedPpfCount;
            ++picaStats.RecordedCompletionCount;
            signaledPicaCompletion = true;
          }
          displayTransfersByOutput[transfer.Transfer.OutputAddress] =
              transfer;
          ++picaStats.DisplayTransferCount;
        };
    const auto signalDrawCompletion =
        [&](const Sm3dlNativeGame::Sm3dlPicaCompletionSubmission &completion) {
          if (!hostServices.SignalPicaInterrupt(process.Memory(),
                                                completion.Interrupt)) {
            throw std::runtime_error(
                "native PICA draw completion could not "
                "enter the GSP relay queue");
          }
          if (completion.Interrupt ==
              Sm3dlNativeGame::Sm3dlPicaInterruptId::P3d) {
            ++picaStats.CompletedP3dCount;
          } else if (completion.Interrupt ==
                     Sm3dlNativeGame::Sm3dlPicaInterruptId::Ppf) {
            ++picaStats.CompletedPpfCount;
          }
          ++picaStats.RecordedCompletionCount;
          signaledPicaCompletion = true;
        };
    // A command list that submitted no draw of its own (a pass the
    // single-screen composer dropped, or a list of state only) completes
    // after a draw of an earlier batch: nothing in this batch carries its
    // id, so it is delivered before this batch's draws, like the display
    // transfers below.
    while (completionIndex < completions.size() &&
           completions[completionIndex].AfterDrawSubmissionId <=
               lastSubmittedDrawId) {
      signalDrawCompletion(completions[completionIndex++]);
    }
    while (displayTransferIndex < displayTransfers.size() &&
           displayTransfers[displayTransferIndex].AfterDrawSubmissionId <=
               lastSubmittedDrawId) {
      submitDisplayTransfer(displayTransfers[displayTransferIndex++]);
    }
    // Deferred planning: each draw enters the accumulator as a placeholder
    // (identity and decoded state only) and its plan is built off this
    // thread from the same immutable submission snapshot. Diagnostics that
    // read the plan here (semantic trace, extended diagnostics) keep the
    // serial build.
    std::shared_ptr<Sm3dlNativeGame::Sm3dlPicaDeferredPlanBatch> deferredPlans;
    if (picaPlanBuilder.Deferred() && !draws.empty() &&
        !launch.ExtendedDiagnostics && !picaSemanticTrace.Enabled()) {
      // Swaps vectors with a recycled batch: `draws` comes back empty with
      // capacity for the submission queue to fill next; nothing is copied
      // or allocated per pass.
      deferredPlans = picaPlanBuilder.BeginBatch(draws);
    }
    auto &drawList =
        deferredPlans != nullptr ? deferredPlans->Submissions : draws;
    for (size_t drawIndex = 0; drawIndex < drawList.size(); ++drawIndex) {
      auto &draw = drawList[drawIndex];
      while (memoryFillIndex < memoryFills.size() &&
             memoryFills[memoryFillIndex].BeforeDrawSubmissionId <=
                 draw.Id) {
        submitMemoryFill(memoryFills[memoryFillIndex++]);
      }
      const bool usesCommonBackground =
          suppressTopScreenFrontendBackdrop && usesFrontendBackdrop(draw.State);
      const bool targetsFrontendBackdrop =
          std::any_of(frontendBackdropCanvases.begin(),
                      frontendBackdropCanvases.end(),
                      [&](const auto& canvas) {
                        return canvas.Matches(draw.State);
                      });
      const bool isOpaqueTargetInitialization =
          IsNativeFrontendOpaqueTargetInitializationDraw(draw);
      // The menu's own backdrop stays (config/topscreen_menu_backdrop); only
      // its canvas clear is removed so the upper sky stays beside the menu.
      const bool suppressNativeFrontendBackdropDraw =
          Sm3dlNativeGame::OmitTopScreenFrontendMenuDraw(
              suppressTopScreenFrontendBackdrop, targetsFrontendBackdrop,
              usesCommonBackground, isOpaqueTargetInitialization,
              Sm3dlNativeGame::TopScreenMenuBackdropEnabled());
      if (deferredPlans != nullptr && offload.Plan) {
        // config/offload_plan: the placeholder is written where the
        // accumulator keeps it; no plan is built, moved or copied here.
        const auto placeholderStart = std::chrono::steady_clock::now();
        if (!suppressNativeFrontendBackdropDraw) {
          picaPlanBuilder.FillDeferredPlan(
              deferredPlans, drawIndex,
              picaPresentationScheduler.CaptureInPlace());
        }
        phaseTiming.PicaPlanSeconds += SecondsSince(placeholderStart);
        if (suppressNativeFrontendBackdropDraw) {
          picaStats.NativeMenuBackdropDrawOmissionCount +=
              usesCommonBackground ? 1U : 0U;
          picaStats.NativeMenuClearDrawOmissionCount +=
              isOpaqueTargetInitialization ? 1U : 0U;
        }
      } else {
      Sm3dlNativeGame::Sm3dlPicaVulkanDrawPlan plan;
      auto drawPhaseStart = std::chrono::steady_clock::now();
      if (deferredPlans != nullptr) {
        if (!suppressNativeFrontendBackdropDraw) {
          plan = picaPlanBuilder.MakeDeferredPlan(deferredPlans, drawIndex);
        }
      } else if (!picaPlanBuilder.Build(draw, plan, &error)) {
        throw std::runtime_error("native PICA Vulkan plan failed: " +
                                 error);
      }
      phaseTiming.PicaPlanSeconds += SecondsSince(drawPhaseStart);
      if (deferredPlans == nullptr) {
        picaSemanticTrace.RecordDraw(
            presentationFrameCount, frameCount, draw, plan,
            suppressNativeFrontendBackdropDraw, usesCommonBackground,
            isOpaqueTargetInitialization);
      }
      if (suppressNativeFrontendBackdropDraw) {
        picaStats.NativeMenuBackdropDrawOmissionCount +=
            usesCommonBackground ? 1U : 0U;
        picaStats.NativeMenuClearDrawOmissionCount +=
            isOpaqueTargetInitialization ? 1U : 0U;
      }
      if (launch.ExtendedDiagnostics) {
        drawPhaseStart = std::chrono::steady_clock::now();
        if (drawEvents.size() == 128U) {
          drawEvents.erase(drawEvents.begin());
        }
        nlohmann::json textures = nlohmann::json::array();
        for (size_t slot = 0; slot < draw.State.Textures.size();
             ++slot) {
          const auto &texture = draw.State.Textures[slot];
          if (!texture.Enabled) {
            continue;
          }
          const auto planTexture = std::find_if(
              plan.Textures.begin(), plan.Textures.end(),
              [slot](const auto &candidate) {
                return candidate.Slot == slot;
              });
          const std::span<const uint8_t> nativeBytes =
              planTexture != plan.Textures.end()
                  ? std::span<const uint8_t>(planTexture->NativeBytes)
                  : std::span<const uint8_t>();
          textures.push_back({
              {"slot", slot},
              {"width", texture.Width},
              {"height", texture.Height},
              {"physical_address", texture.PhysicalAddress},
              {"format", texture.Format},
              {"type", texture.Type},
              {"native_byte_count", nativeBytes.size()},
              {"native_byte_hash", HashDiagnosticBytes(nativeBytes)},
              {"native_nonzero_bytes",
               std::count_if(nativeBytes.begin(), nativeBytes.end(),
                             [](const uint8_t byte) {
                               return byte != 0U;
                             })},
          });
        }
        nlohmann::json vertexBindings = nlohmann::json::array();
        for (const auto &binding : plan.VertexBindings) {
          constexpr size_t kDiagnosticByteLimit = 256U;
          const auto bindingBytes = binding.ResolvedBytes();
          const size_t byteCount =
              std::min(bindingBytes.size(), kDiagnosticByteLimit);
          vertexBindings.push_back({
              {"binding", binding.Binding},
              {"byte_stride", binding.ByteStride},
              {"per_instance",
               binding.InputRate ==
                   Sm3dlNativeGame::Sm3dlPicaVertexInputRate::
                       PerInstance},
              {"byte_count", bindingBytes.size()},
              {"prefix_bytes",
               std::vector<uint8_t>(bindingBytes.begin(),
                                    bindingBytes.begin() + byteCount)},
          });
        }
        nlohmann::json defaultAttributes = nlohmann::json::array();
        for (size_t attributeIndex = 0;
             attributeIndex < draw.State.VertexInput.AttributeCount;
             ++attributeIndex) {
          if (!draw.State.VertexInput.Attributes[attributeIndex]
                   .Default) {
            continue;
          }
          defaultAttributes.push_back({
              {"attribute", attributeIndex},
              {"input_register",
               draw.State.ShaderInterface
                   .InputRegisterByAttribute[attributeIndex]},
              {"value", draw.Packet.DefaultAttributes[attributeIndex]},
          });
        }
        const auto &drawRegisters = draw.Packet.Registers;
        constexpr std::array<uint16_t, 6> kTevStageRegisters{
            0x0C0U, 0x0C8U, 0x0D0U, 0x0D8U, 0x0F0U, 0x0F8U};
        nlohmann::json tevStages = nlohmann::json::array();
        for (const uint16_t base : kTevStageRegisters) {
          tevStages.push_back({
              {"base_register", base},
              {"sources", drawRegisters[base]},
              {"modifiers", drawRegisters[base + 1U]},
              {"operations", drawRegisters[base + 2U]},
              {"constant", drawRegisters[base + 3U]},
              {"scales", drawRegisters[base + 4U]},
          });
        }
        drawEvents.push_back({
            {"frame", frameCount},
            {"submission_id", draw.Id},
            {"command_list_address", draw.Packet.CommandListAddress},
            {"command_list_offset_words",
             draw.Packet.CommandListOffsetWords},
            {"topscreen_frontend_backdrop_suppressed",
             suppressNativeFrontendBackdropDraw},
            {"native_frontend_background_texture", usesCommonBackground},
            {"native_frontend_target_initialization",
             isOpaqueTargetInitialization},
            {"vertex_count", draw.State.VertexInput.VertexCount},
            {"vertex_offset", draw.State.VertexInput.VertexOffset},
            {"minimum_vertex_index", draw.MinimumVertexIndex},
            {"maximum_vertex_index", draw.MaximumVertexIndex},
            {"indexed", draw.State.VertexInput.Indexed},
            {"indices_are_16_bit",
             draw.State.VertexInput.IndicesAre16Bit},
            {"attribute_count", draw.State.VertexInput.AttributeCount},
            {"vulkan_base_vertex", plan.BaseVertex},
            {"vulkan_vertex_bindings", plan.VertexBindings.size()},
            {"vertex_shader_key", plan.VertexShader.StateKey},
            {"fragment_shader_key", plan.FragmentShader.StateKey},
            {"vertex_shader_source",
             std::string(plan.ResolvedVertexShaderSource())},
            {"fragment_shader_source",
             std::string(plan.ResolvedFragmentShaderSource())},
            {"vertex_uniform_floats", plan.VertexShader.Uniforms.Floats},
            {"shader_output_mask", draw.State.ShaderInterface.OutputMask},
            {"shader_output_total",
             drawRegisters[0x04FU] & 7U},
            {"geometry_shader_enabled",
             draw.State.ShaderInterface.GeometryShaderEnabled},
            {"geometry_shader_mode",
             drawRegisters[0x229U] & 3U},
            {"shader_output_maps",
             {drawRegisters[0x050U],
              drawRegisters[0x051U],
              drawRegisters[0x052U],
              drawRegisters[0x053U],
              drawRegisters[0x054U],
              drawRegisters[0x055U],
              drawRegisters[0x056U]}},
            {"framebuffer",
             {{"color_address",
               draw.State.Framebuffer.ColorPhysicalAddress},
              {"depth_address",
               draw.State.Framebuffer.DepthPhysicalAddress},
              {"width", draw.State.Framebuffer.Width},
              {"height", draw.State.Framebuffer.Height},
              {"color_format", draw.State.Framebuffer.ColorFormat},
              {"depth_format", draw.State.Framebuffer.DepthFormat},
              {"flipped", draw.State.Framebuffer.Flipped}}},
            {"viewport",
             {{"half_width", draw.State.Viewport.HalfWidth},
              {"half_height", draw.State.Viewport.HalfHeight},
              {"depth_range", draw.State.Viewport.DepthRange},
              {"near_plane", draw.State.Viewport.NearPlane},
              {"z_buffering", draw.State.Viewport.ZBuffering},
              {"corner_x", draw.State.Viewport.CornerX},
              {"corner_y", draw.State.Viewport.CornerY}}},
            {"scissor",
             {{"mode", static_cast<uint32_t>(draw.State.Scissor.Mode)},
              {"x1", draw.State.Scissor.X1},
              {"y1", draw.State.Scissor.Y1},
              {"x2", draw.State.Scissor.X2},
              {"y2", draw.State.Scissor.Y2}}},
            {"topology", static_cast<uint32_t>(draw.State.Topology)},
            {"cull_mode", static_cast<uint32_t>(draw.State.CullMode)},
            {"output_merger",
             {{"fragment_operation_mode",
               plan.State.OutputMerger.FragmentOperationMode},
              {"color_write_mask",
               plan.State.OutputMerger.ColorWriteMask},
              {"logic_operation",
               static_cast<uint32_t>(
                   plan.State.OutputMerger.LogicOperation)},
              {"blend_enabled", plan.State.OutputMerger.Blend.Enabled},
              {"blend_color_equation",
               static_cast<uint32_t>(
                   plan.State.OutputMerger.Blend.ColorEquation)},
              {"blend_source_color",
               static_cast<uint32_t>(
                   plan.State.OutputMerger.Blend.SourceColor)},
              {"blend_destination_color",
               static_cast<uint32_t>(
                   plan.State.OutputMerger.Blend.DestinationColor)},
              {"depth_test_enabled",
               plan.State.OutputMerger.Depth.TestEnabled},
              {"depth_write_enabled",
               plan.State.OutputMerger.Depth.WriteEnabled},
              {"depth_compare",
               static_cast<uint32_t>(
                   plan.State.OutputMerger.Depth.Compare)}}},
            {"textures", std::move(textures)},
            {"vertex_bindings", std::move(vertexBindings)},
            {"default_attributes", std::move(defaultAttributes)},
            {"tev_stages", std::move(tevStages)},
            {"combiner_buffer_color", drawRegisters[0x0FDU]},
        });
        phaseTiming.PicaDiagnosticsSeconds +=
            SecondsSince(drawPhaseStart);
      }
      if (!suppressNativeFrontendBackdropDraw) {
        picaPresentationScheduler.Capture(std::move(plan));
      }
      }
      while (completionIndex < completions.size() &&
             completions[completionIndex].AfterDrawSubmissionId ==
                 draw.Id) {
        signalDrawCompletion(completions[completionIndex++]);
      }
      lastSubmittedDrawId = draw.Id;
      while (
          displayTransferIndex < displayTransfers.size() &&
          displayTransfers[displayTransferIndex].AfterDrawSubmissionId ==
              draw.Id) {
        submitDisplayTransfer(displayTransfers[displayTransferIndex++]);
      }
      ++picaStats.DrawCount;
    }
    // From here on the submissions belong to the plan builder.
    picaPlanBuilder.Publish(std::move(deferredPlans));
    if (completionIndex != completions.size()) {
      throw std::runtime_error(
          "native PICA completion did not match a submitted draw");
    }
    while (memoryFillIndex < memoryFills.size()) {
      submitMemoryFill(memoryFills[memoryFillIndex++]);
    }
    if (displayTransferIndex != displayTransfers.size()) {
      throw std::runtime_error("native PICA display transfer did not "
                               "match a submitted draw");
    }
    {
      const auto flushStart = std::chrono::steady_clock::now();
      signaledPicaCompletion =
          FlushNativeDependencies() || signaledPicaCompletion;
      phaseTiming.PicaSubmitDeliverSeconds += SecondsSince(flushStart);
    }
    if (gxWorker != nullptr) {
      if (signaledPicaCompletion || gxWorkerDelivered ||
          !guestAtWaitBoundary()) {
        resumeGuestForGxWorker();
        continue;
      }
      if (gxWorker->Busy() || gxWorker->FinishedPending()) {
        continue;  // the next pass waits for the worker
      }
      if (boostLowPriorityThreads()) {
        continue;
      }
      break;
    }
    if (!signaledPicaCompletion) {
      if (boostLowPriorityThreads()) {
        continue;
      }
      break;
    }
    phaseStart = std::chrono::steady_clock::now();
    processResult =
        RunUntilGuestWait(process, launch.WholeAotBlockBudget);
    const double resumedGuestSeconds = SecondsSince(phaseStart);
    phaseTiming.GuestSeconds += resumedGuestSeconds;
    phaseTiming.GuestInsidePicaSubmitSeconds += resumedGuestSeconds;
    RequireRunnableGuest(processResult);
  }
  if (drainPassesThisRefresh == kMaximumPicaDrainPassesPerRefresh &&
      (!submissionQueue.PendingDraws().empty() ||
       !submissionQueue.PendingCompletions().empty() ||
       !submissionQueue.PendingDisplayTransfers().empty() ||
       !submissionQueue.PendingMemoryFills().empty())) {
    throw std::runtime_error("native PICA completion chain exceeded "
                             "the per-refresh drain limit");
  }
  picaStats.MaximumPicaDrainPassesPerRefresh = std::max<uint64_t>(
      picaStats.MaximumPicaDrainPassesPerRefresh, drainPassesThisRefresh);
  picaStats.RefreshesWithNativeDraws += refreshHadNativeDraws ? 1U : 0U;
  halfStepPresents.ObserveRefresh(interruptedRefreshSeconds +
                                  SecondsSince(guestRefreshStart));
  loadBoost.FinishRefresh(
      refreshBoosted,
      processResult.Kind == Sm3dlNativeGame::NativeA32ProcessRunKind::Yielded &&
          process.OnlyBackgroundThreadsReady());
#if defined(__SWITCH__)
  // config/cpu_boost_load: fast load while the loader threads have work.
  if (const bool wanted = loadCpuBoost.Observe(refreshBoosted);
      wanted != loadCpuBoostApplied) {
    appletSetCpuBoostMode(wanted ? ApmCpuBoostMode_FastLoad
                                 : ApmCpuBoostMode_Normal);
    loadCpuBoostApplied = wanted;
    ++loadCpuBoostSwitches;
  }
#endif
  {
    // SM3DL_REFRESH_TRACE=1: one line per guest refresh (what the guest
    // sent in it), to compare two runs refresh by refresh.
    static const bool traceRefreshes =
        std::getenv("SM3DL_REFRESH_TRACE") != nullptr;
    static uint64_t tracedRefresh = 0;
    if (traceRefreshes) {
      static const auto traceStart = std::chrono::steady_clock::now();
      std::fprintf(stderr,
                   "SM3DL_REFRESH n=%llu draws=%zu transfers=%zu fills=%zu "
                   "passes=%zu boost=%u paused=%d ms=%lld\n",
                   static_cast<unsigned long long>(tracedRefresh),
                   refreshTraceDraws, refreshTraceTransfers, refreshTraceFills,
                   drainPassesThisRefresh, boostSlices, resumingRefresh ? 1 : 0,
                   static_cast<long long>(
                       std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - traceStart)
                           .count()));
    }
    ++tracedRefresh;
  }
  phaseTiming.PicaSubmitSeconds += SecondsSince(picaSubmitStart);
}

// Presents the host frame: selects the top-screen transfer and replays the visual frame or its samples.
// Render thread. The transition between the two newest game frames is
// prepared and continuous: an in-between picture can be sampled from it.
bool NativeA32WindowSession::InBetweenVisualSampleReady() const {
  return visualInterpolationEnabled && latestVisualTransitionContinuous &&
         previousVisualFrame.has_value() && latestVisualFrame.has_value() &&
         preparedVisualTransition.Ready();
}

// Render thread. The in-between picture of that transition, or (when the
// pacing drops it) the last presented picture again. False: nothing was
// presented.
bool NativeA32WindowSession::PresentInBetweenVisualSample(
    double presentationElapsedSeconds, float visualInterpolationAlpha,
    uint64_t &reducedRefusedThisFrame) {
  auto &api = *apiPointer;
  bool presentedVisualSample = false;
  auto &sample = visualFrameSampleScratch;
  const float sampleAlpha =
      visualSampleCadence.Resolve(
          false, visualInterpolationAlpha);
  // Paced: the in-between frame at full or reduced resolution, or
  // dropped (the step image again) when the pair would not fit.
  // config/fps60_mode: at the locked 30 every in-between frame is
  // dropped (the step image again); otherwise the per-frame
  // governor (which drops single frames only in legacy).
  auto level =
      cadenceGovernor.DropsInBetween()
          ? Sm3dlNativeGame::InterpolatedSampleLevel::Dropped
          : interpolationPacing.Decide();
  if (level == Sm3dlNativeGame::InterpolatedSampleLevel::Dropped) {
    if (lastPresentedVisual.has_value() &&
        picaPresentationScheduler.HasSnapshot(
            lastPresentedVisual->first,
            lastPresentedVisual->second)) {
      const auto started = std::chrono::steady_clock::now();
      if (!picaPresentationScheduler.PresentExisting(
              api, lastPresentedVisual->first,
              lastPresentedVisual->second, &renderError)) {
        throw std::runtime_error(
            "native top-screen dropped in-between frame failed: " +
            renderError);
      }
      rendererTiming->VisualReplaySeconds += SecondsSince(started);
      renderFrameKind = static_cast<uint8_t>(
          Sm3dlNativeGame::RenderFrameKind::Dropped);
      presentedVisualSample = true;
    } else {
      level = Sm3dlNativeGame::InterpolatedSampleLevel::Full;
    }
  }
  if (!presentedVisualSample &&
      preparedVisualTransition.Sample(
          *previousVisualFrame, *latestVisualFrame, sampleAlpha,
          sample, &visualInterpolationTiming)) {
    uint64_t sampleNamespace = kVisualInterpolationRenderTargetNamespace;
    if (level == Sm3dlNativeGame::InterpolatedSampleLevel::Reduced) {
      if (Sm3dlNativeGame::SampleSuitsReducedReplay(
              sample, reducedReplayScratch)) {
        sampleNamespace = kReducedVisualRenderTargetNamespace;
      } else {
        level = Sm3dlNativeGame::InterpolatedSampleLevel::Full;
        ++reducedRefusedThisFrame;
      }
    }
    const auto temporalSample =
        Fast::Sm3dl::BuildNativeFrameTemporalSample(
            frameCompositionPolicy,
            Fast::Sm3dl::NativeFrameTemporalSampleKind::
                Transition,
            previousVisualFrame->Sequence,
            latestVisualFrame->Sequence,
            visualContinuityEpoch, sampleAlpha,
            static_cast<float>(presentationElapsedSeconds));
    ExecuteVisualSample(
        sample,
        Sm3dlNativeGame::
            Sm3dlPicaPresentationExecutionKind::RepeatedFrame,
        true, temporalSample, sampleNamespace);
    renderFrameKind = static_cast<uint8_t>(
        Sm3dlNativeGame::RenderFrameKindOf(level));
    ++visualStats.SamplesPresented;
    visualStats.SampleDrawCount += sample.Draws.size();
    visualStats.InterpolatedDrawCount += sample.InterpolatedDraws;
    visualStats.InterpolatedPerInstanceVertexDrawCount +=
        sample.InterpolatedPerInstanceVertexDraws;
    visualStats.InterpolatedPerVertexDrawCount +=
        sample.InterpolatedPerVertexDraws;
    presentedVisualSample = true;
  }
  return presentedVisualSample;
}

// Render thread, inside the frame-ending command of a pass that ran a whole
// game step (config/fps60_pair): the step picture has been swapped, and the
// in-between picture of the transition that step prepared follows one
// display period later, while the game thread already runs the next step.
// The game thread reserved presentationSerial for it.
void NativeA32WindowSession::PresentPairedInBetweenPicture(
    uint32_t width, uint32_t height, uint64_t presentationSerial,
    double presentationElapsedSeconds, uint64_t spikeGuestFrame) {
  auto &api = *apiPointer;
  auto &window = *windowPointer;
  auto &realtimePacer = *realtimePacerStorage;
  api.UpdateFramebufferParameters(0, width, height, 1, false, true, true,
                                  true);
  if (titleRenderBackend != nullptr) {
    titleRenderBackend->SetPresentationSettingsHeld(true);
  }
  api.StartFrame();
  if (!api.HasActiveFrame()) {
    rendererFrameWasInactive.store(true);
    window.EndFrame();
    realtimePacer.ResetDeadline();
    return;
  }
  picaPresentationScheduler.BeginPresentation(presentationSerial);
  api.StartDrawToFramebuffer(0, 1.0F);
  api.SetClearColor(0.0F, 0.0F, 0.0F, 1.0F);
  api.ClearFramebuffer(true, true);
  api.SetViewport(0, 0, static_cast<int>(width), static_cast<int>(height));
  api.SetScissor(0, 0, static_cast<int>(width), static_cast<int>(height));
  {
    const auto started = std::chrono::steady_clock::now();
    GpuFrameTimer().BeginFrame();
    uint64_t reducedRefused = 0U;
    bool presented = PresentInBetweenVisualSample(
        presentationElapsedSeconds, 0.5F, reducedRefused);
    if (!presented && lastPresentedVisual.has_value() &&
        picaPresentationScheduler.HasSnapshot(lastPresentedVisual->first,
                                              lastPresentedVisual->second)) {
      // No sample: the step picture again rather than a black one.
      if (!picaPresentationScheduler.PresentExisting(
              api, lastPresentedVisual->first, lastPresentedVisual->second,
              &renderError)) {
        throw std::runtime_error(
            "native top-screen paired scanout failed: " + renderError);
      }
      presented = true;
    }
    // The overlay of the step picture (a frame counter) again.
    Fast::ReplayDeferredGui();
    renderFrameCpuMs += SecondsSince(started) * 1000.0;
    if (reducedRefused != 0U) {
      std::lock_guard lock(interpolationPerfMutex);
      interpolationPerf.ReducedRefused += reducedRefused;
    }
  }
  MaybeWriteFramebufferScreenshot(
      hostArgs, api, width, height, static_cast<uint32_t>(presentationSerial),
      screenshotState,
      capturedTemporalSample ? &*capturedTemporalSample : nullptr);
  capturedTemporalSample.reset();
  const uint8_t presentedKind = renderFrameKind;
  FinishRenderFrameCost();
  const auto waitStart = std::chrono::steady_clock::now();
  {
    Sm3dlNativeGame::HangWatch::StageScope hangPacer(
        Sm3dlNativeGame::HangWatch::Stage::RenderPacer);
    realtimePacer.WaitForNextRefresh(1U, false);
  }
  const double pacerWaitSeconds = SecondsSince(waitStart);
  rendererTiming->PacingWaitSeconds += pacerWaitSeconds;
  {
    Sm3dlNativeGame::HangWatch::StageScope hangSwap(
        Sm3dlNativeGame::HangWatch::Stage::RenderSwap);
    window.EndFrame();
  }
  (void)RenderWaitClock().Take();
  retiredVisualFrame.reset();
  ObservePresentCadence(presentedKind);
  ObserveFrameSpike(presentedKind, false, pacerWaitSeconds * 1000.0,
                    spikeGuestFrame, false);
  pairPresentedPictures.fetch_add(1U, std::memory_order_relaxed);
}

void NativeA32WindowSession::PresentVisualFrame(
    const double &presentationElapsedSeconds,
    const float &visualInterpolationAlpha) {
  auto &hostServices = *hostServicesStorage;
  auto &process = *processStorage;
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  auto &api = *apiPointer;
  auto &picaSemanticTrace = *picaSemanticTraceStorage;
  CpuProbe::Scope cpuVisual(CpuProbe::Phase::VisualPresentation);
  const auto visualPresentationStart = std::chrono::steady_clock::now();
  constexpr auto presentationRenderTargetNamespace =
      kVisualInterpolationRenderTargetNamespace;
  const bool lcdForceBlack = hostServices.LcdForceBlack();
  const auto topFramebuffer = hostServices.TopFramebuffer();
  const Sm3dlNativeGame::Sm3dlPicaDisplayTransferSubmission
      *traceSelectedTopTransfer = nullptr;
  if (topFramebuffer.has_value()) {
    auto traceSelected =
        displayTransfersByOutput.find(topFramebuffer->AddressLeft);
    if (traceSelected == displayTransfersByOutput.end() &&
        topFramebuffer->AddressRight != topFramebuffer->AddressLeft) {
      traceSelected =
          displayTransfersByOutput.find(topFramebuffer->AddressRight);
    }
    if (traceSelected != displayTransfersByOutput.end()) {
      traceSelectedTopTransfer = &traceSelected->second;
    }
  }
  picaSemanticTrace.RecordPresentationSelection(
      presentationFrameCount, frameCount, lcdForceBlack,
      topFramebuffer.has_value()
          ? std::optional<uint32_t>(topFramebuffer->AddressLeft)
          : std::nullopt,
      topFramebuffer.has_value()
          ? std::optional<uint32_t>(topFramebuffer->AddressRight)
          : std::nullopt,
      traceSelectedTopTransfer);
  if (!lcdForceBlack) {
    if (topFramebuffer.has_value()) {
      auto selected =
          displayTransfersByOutput.find(topFramebuffer->AddressLeft);
      if (selected == displayTransfersByOutput.end() &&
          topFramebuffer->AddressRight != topFramebuffer->AddressLeft) {
        selected =
            displayTransfersByOutput.find(topFramebuffer->AddressRight);
      }
      if (selected != displayTransfersByOutput.end()) {
        // Guest side: transfer selection, frame completion and the
        // guest-memory reads the renderer needs. The rest runs as one
        // render command, in renderer order.
        const auto topSelection = selected->second;
        std::shared_ptr<Sm3dlNativeGame::Sm3dlPicaVisualFrame>
            completedFrame;
        // Guest frames completed before the selected one while the host
        // fell behind: canonical work and interpolation history only.
        std::shared_ptr<std::vector<Sm3dlNativeGame::Sm3dlPicaVisualFrame>>
            supersededFrames;
        std::vector<Fast::Sm3dl::GrassInteractor> frameActors;
        bool suppressTopScreenBackdrop = false;
        if (topSelection.CompletionId !=
            lastSelectedTopTransferCompletionId) {
          lastSelectedTopTransferCompletionId =
              topSelection.CompletionId;
          ++picaStats.SelectedTopTransferCount;
          // TopScreen draws the relocated lower menu onto the upper target
          // after the upper snapshot: that work completes the same frame.
          const bool relocatedFrontend =
              Sm3dlNativeGame::ShouldSuppressTopScreenFrontendBackdrop(
                  launch.UiProfile,
                  uiLifecycleBridge.NativeFrontendPresentationActive());
          const auto frontendMenuCanvases =
              Sm3dlNativeGame::TopScreenFrontendMenuCanvases();
          auto finishedFrames = picaPresentationScheduler.FinishFrames(
              topSelection, topDisplayOutputs,
              relocatedFrontend
                  ? std::span<const Sm3dlNativeGame::Sm3dlPicaViewportState>(
                        frontendMenuCanvases)
                  : std::span<const Sm3dlNativeGame::Sm3dlPicaViewportState>());
          if (std::find(topDisplayOutputs.begin(), topDisplayOutputs.end(),
                        topSelection.OutputPhysicalAddress) == topDisplayOutputs.end()) {
            if (topDisplayOutputs.size() == 4U)
              topDisplayOutputs.erase(topDisplayOutputs.begin());
            topDisplayOutputs.push_back(topSelection.OutputPhysicalAddress);
          }
          std::optional<Sm3dlNativeGame::Sm3dlPicaVisualFrame> finished;
          if (!finishedFrames.empty()) {
            finished = std::move(finishedFrames.back());
            finishedFrames.pop_back();
            if (!finishedFrames.empty())
              supersededFrames = std::make_shared<
                  std::vector<Sm3dlNativeGame::Sm3dlPicaVisualFrame>>(
                  std::move(finishedFrames));
          }
          if (finished.has_value()) {
            // The grass colliders are read only by the Vulkan/NRI grass;
            // config/offload_actors skips the walk on the GL backend.
            const bool actorsRead =
                !offload.Actors || api.PicaNativeNamespaceObservable();
            if (actorsRead) {
              frameActors = Sm3dlNativeGame::CollectNativeActorInteractions(
                  process.Memory(),
                  sceneViewProbe.Stats().LastPlayStateAddress,
                  finished->Sequence);
            }
            ++visualStats.SnapshotCount;
            suppressTopScreenBackdrop = relocatedFrontend;
            completedFrame =
                std::make_shared<Sm3dlNativeGame::Sm3dlPicaVisualFrame>(
                    std::move(*finished));
            hostFrameCompletedStep = true;
          }
        }
        renderStream.Submit([&, topSelection, completedFrame, supersededFrames,
                             frameActors, suppressTopScreenBackdrop,
                             presentationElapsedSeconds,
                             visualInterpolationAlpha, frameCount = frameCount,
                             guestReferences =
                                 CollectGuestCopyReferences()] {
        if (rendererFrameSkipped) return;
        struct RenderCost {
          double &Total;
          std::chrono::steady_clock::time_point Start =
              std::chrono::steady_clock::now();
          ~RenderCost() { Total += SecondsSince(Start) * 1000.0; }
        } renderCost{renderFrameCpuMs};
        GpuFrameTimer().BeginFrame();
        EnsureInterpolationPacing();
        // Deferred plans of the closed frames are built (or taken from the
        // plan worker) here, on the render thread, before any use.
        if (completedFrame != nullptr) {
          Fast::GlPerf::SectionScope perfResolve(
              Fast::GlPerf::Section::ResolvePlans);
          Sm3dlNativeGame::HangWatch::StageScope hangResolve(
              Sm3dlNativeGame::HangWatch::Stage::RenderResolvePlans);
          if (supersededFrames != nullptr) {
            for (auto &superseded : *supersededFrames) {
              if (!Sm3dlNativeGame::ResolveSm3dlPicaDeferredVisualFrame(
                      superseded, &renderError))
                throw std::runtime_error(renderError);
            }
          }
          if (!Sm3dlNativeGame::ResolveSm3dlPicaDeferredVisualFrame(
                  *completedFrame, &renderError))
            throw std::runtime_error(renderError);
        }
        guestCopyReferences = guestReferences;
        uint64_t nativeReplaysSkippedThisFrame = 0U;
        uint64_t reducedRefusedThisFrame = 0U;
        uint64_t repeatFallbacksThisFrame = 0U;
        bool presentedVisualSample = false;
        bool selectedNewVisualFrame = false;
        {
          if (completedFrame != nullptr && supersededFrames != nullptr) {
            for (auto &superseded : *supersededFrames) {
              if (skipNativeReplay) {
                ++nativeReplaysSkippedThisFrame;
              } else {
                auto &sample = visualFrameSampleScratch;
                (void)Sm3dlNativeGame::ViewSm3dlPicaVisualFrame(
                    superseded, sample, true);
                const auto nativeTemporalSample =
                    Fast::Sm3dl::BuildNativeFrameTemporalSample(
                        frameCompositionPolicy,
                        Fast::Sm3dl::NativeFrameTemporalSampleKind::
                            Authoritative,
                        superseded.Sequence, superseded.Sequence,
                        visualContinuityEpoch, 1.0F,
                        static_cast<float>(presentationElapsedSeconds));
                ExecuteVisualSample(
                    sample,
                    Sm3dlNativeGame::Sm3dlPicaPresentationExecutionKind::
                        NativeFrame,
                    false, nativeTemporalSample,
                    kNativeDependencyRenderTargetNamespace);
              }
              if (visualInterpolationEnabled) {
                Sm3dlNativeGame::ComposeTopScreenFrontendFrame(
                    superseded, suppressTopScreenBackdrop);
                preparedVisualTransition.Reset();
                if (latestVisualFrame.has_value())
                  previousVisualFrame = std::move(latestVisualFrame);
                latestVisualFrame = std::move(superseded);
              }
            }
          }
          if (completedFrame != nullptr) {
            std::optional<Sm3dlNativeGame::Sm3dlPicaVisualFrame>
                currentVisualFrame(std::move(*completedFrame));
            Fast::Sm3dl::GrassInteractionBridge::Instance().PublishFrame(
                currentVisualFrame->Sequence, frameActors);
            selectedNewVisualFrame = true;
            renderFrameKind =
                static_cast<uint8_t>(Sm3dlNativeGame::RenderFrameKind::Step);
            // Dynamic resolution moves with the step frame: the backend
            // applies it at the top-screen target's next colour clear (this
            // step's), and the in-between frame that follows keeps it.
            Fast::PicaGlDynamicScale::gState.Requested =
                dynamicResolutionActive ? dynamicResolution.Scale() : 0.0F;
            // tour19: the scale applies at this frame's colour clear or, if
            // none comes, at its first draw into the target.
            ++Fast::PicaGlDynamicScale::gState.FrameSerial;
            auto &sample = visualFrameSampleScratch;
            // The native namespace exists for read-backs into guest memory;
            // a backend that never reads it (GL/deko3d) skips the replay, a
            // whole scene drawn for nothing (config/native_replay=1 keeps it).
            if (skipNativeReplay) {
              ++nativeReplaysSkippedThisFrame;
            } else {
              // Keep the canonical target complete independently of the
              // delayed visual target. Raw-copy prefixes have already
              // executed; only the native suffix remains here.
              (void)Sm3dlNativeGame::ViewSm3dlPicaVisualFrame(
                  *currentVisualFrame, sample, true);
              const auto nativeTemporalSample =
                  Fast::Sm3dl::BuildNativeFrameTemporalSample(
                      frameCompositionPolicy,
                      Fast::Sm3dl::NativeFrameTemporalSampleKind::
                          Authoritative,
                      currentVisualFrame->Sequence,
                      currentVisualFrame->Sequence, visualContinuityEpoch,
                      1.0F, static_cast<float>(presentationElapsedSeconds));
              ExecuteVisualSample(
                  sample,
                  Sm3dlNativeGame::Sm3dlPicaPresentationExecutionKind::
                      NativeFrame,
                  false, nativeTemporalSample,
                  kNativeDependencyRenderTargetNamespace);
            }
            Sm3dlNativeGame::ComposeTopScreenFrontendFrame(
                *currentVisualFrame, suppressTopScreenBackdrop);
            if (!visualInterpolationEnabled) {
              if (Sm3dlNativeGame::ViewSm3dlPicaVisualFrame(
                      *currentVisualFrame, sample)) {
                const auto temporalSample =
                    Fast::Sm3dl::BuildNativeFrameTemporalSample(
                        frameCompositionPolicy,
                        Fast::Sm3dl::NativeFrameTemporalSampleKind::
                            Authoritative,
                        currentVisualFrame->Sequence,
                        currentVisualFrame->Sequence,
                        visualContinuityEpoch, 1.0F,
                        static_cast<float>(
                            presentationElapsedSeconds));
                ExecuteVisualSample(
                    sample,
                    Sm3dlNativeGame::
                        Sm3dlPicaPresentationExecutionKind::CurrentFrame,
                    true, temporalSample);
                ++visualStats.DirectFramesPresented;
                ++visualStats.SamplesPresented;
                visualStats.SampleDrawCount += sample.Draws.size();
                presentedVisualSample = true;
              }
              // Direct gameplay modes retain no cross-frame matching
              // history. The scheduler keeps only the executed scanout
              // snapshot needed if presentation temporarily outruns
              // simulation.
              preparedVisualTransition.Reset();
              previousVisualFrame.reset();
              retiredVisualFrame.reset();
              latestVisualFrame.reset();
              latestVisualTransitionContinuous = false;
            } else {
              bool resynchronizeVisualNamespace =
                  !latestVisualFrame.has_value();
              if (latestVisualFrame.has_value()) {
                const bool transitionPrepared =
                    preparedVisualTransition.Prepare(
                        *latestVisualFrame, *currentVisualFrame,
                        &visualInterpolationTiming);
                const auto &transition =
                    preparedVisualTransition.Stats();
                const float sampleAlpha =
                    visualSampleCadence.Resolve(
                        true, visualInterpolationAlpha);
                const bool visualSampleReady =
                    transitionPrepared &&
                    preparedVisualTransition.Sample(
                        *latestVisualFrame, *currentVisualFrame,
                        sampleAlpha, sample,
                        &visualInterpolationTiming);
                ++visualStats.TransitionCount;
                visualStats.MatchedDrawCount += transition.MatchedDraws;
                visualStats.StrictUniqueMatchedDrawCount +=
                    transition.StrictUniqueMatchedDraws;
                visualStats.StrictOrdinalMatchedDrawCount +=
                    transition.StrictOrdinalMatchedDraws;
                visualStats.StructuralOrdinalMatchedDrawCount +=
                    transition.StructuralOrdinalMatchedDraws;
                visualStats.PipelineOrdinalMatchedDrawCount +=
                    transition.PipelineOrdinalMatchedDraws;
                visualStats.ChangedContinuousDrawCount +=
                    transition.ChangedContinuousDraws;
                visualStats.ChangedPerInstanceVertexDrawCount +=
                    transition.ChangedPerInstanceVertexDraws;
                visualStats.ChangedPerVertexDrawCount +=
                    transition.ChangedPerVertexDraws;
                visualStats.AmbiguousPreviousDrawCount +=
                    transition.AmbiguousPreviousDraws;
                visualStats.AmbiguousCurrentDrawCount +=
                    transition.AmbiguousCurrentDraws;
                visualStats.UnmatchedPreviousDrawCount +=
                    transition.UnmatchedPreviousDraws;
                visualStats.UnmatchedCurrentDrawCount +=
                    transition.UnmatchedCurrentDraws;
                const double continuityThreshold =
                    visualContinuityTracker.CurrentThreshold();
                const bool continuousTransition =
                    transitionPrepared &&
                    visualContinuityTracker.Accept(transition);
                latestVisualTransitionContinuous = continuousTransition;
                visualStats.DiscontinuityCount +=
                    continuousTransition ? 0U : 1U;
                {
                  const auto &unmatched =
                      preparedVisualTransition.UnmatchedStats();
                  auto &totals = visualUnmatchedTotals;
                  ++totals.Transitions;
                  totals.WithUnmatched +=
                      transition.UnmatchedPreviousDraws +
                                  transition.UnmatchedCurrentDraws !=
                              0U
                          ? 1U
                          : 0U;
                  totals.UnmatchedPrevious += transition.UnmatchedPreviousDraws;
                  totals.UnmatchedCurrent += transition.UnmatchedCurrentDraws;
                  totals.CarriedCurrent += unmatched.CarriedCurrent;
                  totals.InsertedPrevious += unmatched.InsertedPrevious;
                  totals.WithoutCamera += unmatched.WithoutCamera;
                  totals.CameraMeasured += unmatched.CameraMeasured ? 1U : 0U;
                  totals.Discontinuities += continuousTransition ? 0U : 1U;
                }
                if (launch.ExtendedDiagnostics) {
                  if (visualTransitionEvents.size() == 1024U) {
                    visualTransitionEvents.erase(
                        visualTransitionEvents.begin());
                  }
                  visualTransitionEvents.push_back({
                      {"host_frame", frameCount},
                      {"previous_sequence",
                       latestVisualFrame->Sequence},
                      {"current_sequence",
                       currentVisualFrame->Sequence},
                      {"matched_draws", transition.MatchedDraws},
                      {"strict_unique_matched_draws",
                       transition.StrictUniqueMatchedDraws},
                      {"strict_ordinal_matched_draws",
                       transition.StrictOrdinalMatchedDraws},
                      {"structural_ordinal_matched_draws",
                       transition.StructuralOrdinalMatchedDraws},
                      {"pipeline_ordinal_matched_draws",
                       transition.PipelineOrdinalMatchedDraws},
                      {"changed_per_instance_vertex_draws",
                       transition.ChangedPerInstanceVertexDraws},
                      {"changed_per_vertex_draws",
                       transition.ChangedPerVertexDraws},
                      {"unmatched_previous_draws",
                       transition.UnmatchedPreviousDraws},
                      {"unmatched_current_draws",
                       transition.UnmatchedCurrentDraws},
                      {"top_target_matched_draws",
                       transition.TopTargetMatchedDraws},
                      {"matched_draw_coverage",
                       transition.MatchedDrawCoverage},
                      {"median_normalized_continuous_delta",
                       transition.MedianNormalizedContinuousDelta},
                      {"p90_normalized_continuous_delta",
                       transition.P90NormalizedContinuousDelta},
                      {"continuity_threshold", continuityThreshold},
                      {"continuous", continuousTransition},
                  });
                }
                if (continuousTransition && visualSampleReady) {
                  const auto temporalSample =
                      Fast::Sm3dl::BuildNativeFrameTemporalSample(
                          frameCompositionPolicy,
                          Fast::Sm3dl::NativeFrameTemporalSampleKind::
                              Transition,
                          latestVisualFrame->Sequence,
                          currentVisualFrame->Sequence,
                          visualContinuityEpoch, sampleAlpha,
                          static_cast<float>(
                              presentationElapsedSeconds));
                  ExecuteVisualSample(
                      sample,
                      Sm3dlNativeGame::
                          Sm3dlPicaPresentationExecutionKind::
                              InterpolatedFrame,
                      true, temporalSample);
                  ++visualStats.SamplesPresented;
                  visualStats.SampleDrawCount += sample.Draws.size();
                  visualStats.InterpolatedDrawCount +=
                      sample.InterpolatedDraws;
                  visualStats.InterpolatedPerInstanceVertexDrawCount +=
                      sample.InterpolatedPerInstanceVertexDraws;
                  visualStats.InterpolatedPerVertexDrawCount +=
                      sample.InterpolatedPerVertexDraws;
                  presentedVisualSample = true;
                } else {
                  resynchronizeVisualNamespace = true;
                }
              }
              if (resynchronizeVisualNamespace &&
                  Sm3dlNativeGame::ViewSm3dlPicaVisualFrame(
                      *currentVisualFrame, sample)) {
                preparedVisualTransition.Reset();
                ++visualContinuityEpoch;
                const auto temporalSample =
                    Fast::Sm3dl::BuildNativeFrameTemporalSample(
                        frameCompositionPolicy,
                        Fast::Sm3dl::NativeFrameTemporalSampleKind::
                            Resynchronized,
                        currentVisualFrame->Sequence,
                        currentVisualFrame->Sequence,
                        visualContinuityEpoch, 1.0F,
                        static_cast<float>(
                            presentationElapsedSeconds));
                ExecuteVisualSample(
                    sample,
                    Sm3dlNativeGame::
                        Sm3dlPicaPresentationExecutionKind::CurrentFrame,
                    true, temporalSample);
                ++visualStats.NamespaceResyncCount;
                ++visualStats.SamplesPresented;
                visualStats.SampleDrawCount += sample.Draws.size();
                presentedVisualSample = true;
              }
              if (latestVisualFrame.has_value()) {
                retiredVisualFrame = std::move(previousVisualFrame);
                previousVisualFrame = std::move(latestVisualFrame);
              } else {
                latestVisualTransitionContinuous = false;
              }
              latestVisualFrame = std::move(currentVisualFrame);
            }
          }
        }
        if (!selectedNewVisualFrame && !presentedVisualSample &&
            InBetweenVisualSampleReady()) {
          presentedVisualSample = PresentInBetweenVisualSample(
              presentationElapsedSeconds, visualInterpolationAlpha,
              reducedRefusedThisFrame);
        }
        if (!presentedVisualSample &&
            picaPresentationScheduler.HasSnapshot(
                topSelection,
                presentationRenderTargetNamespace)) {
          const auto started = std::chrono::steady_clock::now();
          if (!picaPresentationScheduler.PresentExisting(
                  api, topSelection,
                  presentationRenderTargetNamespace, &renderError)) {
            throw std::runtime_error(
                "native top-screen scheduled scanout failed: " +
                renderError);
          }
          rendererTiming->VisualReplaySeconds += SecondsSince(started);
          ++visualStats.ReusedSnapshotPresentations;
        } else if (!presentedVisualSample && visualInterpolationEnabled &&
                   lastPresentedVisual.has_value() &&
                   picaPresentationScheduler.HasSnapshot(
                       lastPresentedVisual->first,
                       lastPresentedVisual->second)) {
          // The delayed visual namespace holds the previous guest frame,
          // not the one just selected: show the last presented sample
          // again rather than nothing.
          const auto started = std::chrono::steady_clock::now();
          if (!picaPresentationScheduler.PresentExisting(
                  api, lastPresentedVisual->first,
                  lastPresentedVisual->second, &renderError)) {
            throw std::runtime_error(
                "native top-screen repeated scanout failed: " + renderError);
          }
          rendererTiming->VisualReplaySeconds += SecondsSince(started);
          ++visualStats.ReusedSnapshotPresentations;
          ++repeatFallbacksThisFrame;
        }
        const uint64_t supersededThisFrame =
            supersededFrames != nullptr ? supersededFrames->size() : 0U;
        if (nativeReplaysSkippedThisFrame != 0U ||
            reducedRefusedThisFrame != 0U || repeatFallbacksThisFrame != 0U ||
            supersededThisFrame != 0U) {
          std::lock_guard lock(interpolationPerfMutex);
          interpolationPerf.SupersededFrames += supersededThisFrame;
          interpolationPerf.NativeReplaysSkipped += nativeReplaysSkippedThisFrame;
          interpolationPerf.ReducedRefused += reducedRefusedThisFrame;
          interpolationPerf.RepeatFallbacks += repeatFallbacksThisFrame;
        }
        {
          std::lock_guard lock(interpolationPerfMutex);
          interpolationPerf.VisualTiming = visualInterpolationTiming;
          interpolationPerf.Unmatched = visualUnmatchedTotals;
        }
        });
      }
    }

    const bool presentNativeBottomFrontend =
        Sm3dlNativeGame::ShouldPresentNativeBottomFrontend(
            launch.UiProfile,
            uiLifecycleBridge.NativeFrontendPresentationActive());
    const auto bottomFramebuffer = hostServices.BottomFramebuffer();
    const auto findBottomTransfer = [&] {
      auto selected =
          displayTransfersByOutput.find(bottomFramebuffer->AddressLeft);
      if (selected == displayTransfersByOutput.end() &&
          bottomFramebuffer->AddressRight != 0U &&
          bottomFramebuffer->AddressRight !=
              bottomFramebuffer->AddressLeft) {
        selected = displayTransfersByOutput.find(
            bottomFramebuffer->AddressRight);
      }
      return selected;
    };
    // A generic title's lower screen goes over the top one, in a corner
    // (ctr_title_profile.h); SM3DL presents its own through the native
    // frontend below.
    if (titleProfile.BottomScreenPictureInPicture &&
        bottomScreenPictureInPictureVisible &&
        bottomFramebuffer.has_value()) {
      const auto selectedBottom = findBottomTransfer();
      picaStats.BottomScreenTransferHitCount +=
          selectedBottom != displayTransfersByOutput.end() ? 1U : 0U;
      if (selectedBottom != displayTransfersByOutput.end()) {
        renderStream.Submit(
            [&, bottomSelection = selectedBottom->second]() mutable {
              // The executed visual sample is a guest frame behind the
              // latest transfer: show what it executed into this output.
              const auto executed =
                  picaPresentationScheduler.LatestSnapshotCompletion(
                      bottomSelection, presentationRenderTargetNamespace);
              if (rendererFrameSkipped || !executed.has_value()) {
                ++picaStats.BottomScreenSnapshotMissCount;
                return;
              }
              bottomSelection.CompletionId = *executed;
              if (!picaPresentationScheduler.PresentExisting(
                      api, bottomSelection,
                      presentationRenderTargetNamespace, &renderError,
                      Sm3dl::Renderer::PicaPresentationMode::
                          PictureInPicture)) {
                throw std::runtime_error(
                    "lower-screen picture-in-picture presentation "
                    "failed: " + renderError);
              }
              ++picaStats.BottomScreenPictureInPictureCount;
            });
      }
    }
    if (presentNativeBottomFrontend &&
        bottomFramebuffer.has_value()) {
      ++picaStats.NativeFrontendPresentationActiveCount;
      auto selectedBottom = findBottomTransfer();
      picaStats.NativeFrontendBottomTransferHitCount +=
          selectedBottom != displayTransfersByOutput.end() ? 1U : 0U;
      if (selectedBottom != displayTransfersByOutput.end()) {
        renderStream.Submit(
            [&, bottomSelection = selectedBottom->second] {
              if (rendererFrameSkipped ||
                  !picaPresentationScheduler.HasSnapshot(
                      bottomSelection,
                      presentationRenderTargetNamespace)) {
                return;
              }
              if (!picaPresentationScheduler.PresentExisting(
                      api, bottomSelection,
                      presentationRenderTargetNamespace, &renderError)) {
                throw std::runtime_error(
                    "native bottom-screen frontend presentation "
                    "failed: " + renderError);
              }
              ++picaStats.NativeBottomFrontendPresentationCount;
            });
      }
    }
  }
  phaseTiming.VisualPresentationSeconds +=
      SecondsSince(visualPresentationStart);
}

#if defined(SM3DL_DEVELOPER_TOOLS)
void NativeA32WindowSession::UpdateDevFreeCameraTour(uint64_t guestFrame) {
  if (devTourPoses.empty() || devTourIndex >= static_cast<int>(devTourPoses.size()) || devWarp == nullptr) return;
  constexpr uint32_t kStartFrames = 90U;  // the scene's title card fades
  // Held for 45 frames in which the game took the free view (an intro or
  // other cutscene camera does not count), at most 900 frames.
  constexpr uint32_t kHoldFrames = 45U;
  constexpr uint32_t kGiveUpFrames = 900U;
  constexpr float kRadians = 3.14159265F / 180.0F;
  const auto status = devWarp->Status();
  const auto pose = [&](int index) {
    const auto &p = devTourPoses[static_cast<size_t>(index)];
    const float yaw = devTourAnchorYaw * kRadians;
    const std::array<float, 3> forward{std::sin(yaw), 0.0F, std::cos(yaw)};
    const std::array<float, 3> right{std::cos(yaw), 0.0F, -std::sin(yaw)};
    std::array<float, 3> eye{p.Forward, p.Right, p.Up};
    if (!p.Absolute)
      for (size_t axis = 0; axis < 3; ++axis)
        eye[axis] = devTourAnchor[axis] + forward[axis] * p.Forward + right[axis] * p.Right + (axis == 1 ? p.Up : 0.0F);
    const float viewYaw = p.Absolute ? p.Yaw : devTourAnchorYaw + p.Yaw;
    nativeCandidateDispatch.DevFreeCamera->SetPose(eye, viewYaw, p.Pitch);
    devTourAppliedAtPose = nativeCandidateDispatch.DevFreeCamera->AppliedCount();
    std::fprintf(stderr, "SM3DL_DEV_FREECAM_TOUR pose=%d eye=%.1f,%.1f,%.1f yaw=%.1f pitch=%.1f frame=%llu\n", index,
                 eye[0], eye[1], eye[2], viewYaw, p.Pitch, static_cast<unsigned long long>(guestFrame));
  };
  if (devTourIndex < 0) {
    // A boot warp point is requested once gameplay starts: wait for it too.
    if (status.Phase != Sm3dlNativeGame::DevWarpPhase::Idle) devTourAfterWarp = true;
    const bool ready = devTourAfterWarp ? status.Phase == Sm3dlNativeGame::DevWarpPhase::Arrived
                                        : status.Observation.Gameplay && status.Observation.Player;
    if (!ready) {
      devTourFrames = 0;
      return;
    }
    if (++devTourFrames < kStartFrames) return;
    devTourAnchor = {status.Observation.Position[0], status.Observation.Position[1], status.Observation.Position[2]};
    devTourAnchorYaw = static_cast<float>(status.Observation.RotY) * (180.0F / 32768.0F);
    devTourIndex = 0;
    devTourFrames = 0;
    pose(0);
    return;
  }
  ++devTourFrames;
  // Only frames drawn from the main camera count: PlayState +0xA64 is the
  // active camera's index (cameras at +0xA54), 0 the main camera.
  int16_t activeCamera = -1;
  const uint32_t playState = sceneViewProbe.Stats().LastPlayStateAddress;
  if (playState != 0U) (void)processStorage->Memory().Read16(playState + 0xA64U, reinterpret_cast<uint16_t *>(&activeCamera));
  const uint64_t appliedNow = nativeCandidateDispatch.DevFreeCamera->AppliedCount();
  if (activeCamera != 0) devTourAppliedAtPose = appliedNow;
  const uint64_t applied = appliedNow - devTourAppliedAtPose;
  if (applied < kHoldFrames && devTourFrames < kGiveUpFrames) return;
  char name[32];
  std::snprintf(name, sizeof(name), "tour-%02d.bmp", devTourIndex);
  pendingForcedScreenshot = devTourDirectory / name;
  std::fprintf(stderr, "SM3DL_DEV_FREECAM_TOUR capture=%s applied=%llu%s\n",
               pendingForcedScreenshot.string().c_str(), static_cast<unsigned long long>(applied),
               applied < kHoldFrames ? " not-applied" : "");
  devTourFrames = 0;
  if (++devTourIndex < static_cast<int>(devTourPoses.size()))
    pose(devTourIndex);
  else
    std::fprintf(stderr, "SM3DL_DEV_FREECAM_TOUR done\n");
}

void NativeA32WindowSession::UpdateDevLab(uint64_t guestFrame) {
  using Json = nlohmann::json;
  auto &camera = *nativeCandidateDispatch.DevFreeCamera;
  const auto status = devWarp->Status();
  const auto &seen = status.Observation;
  const auto place = [&] {
    return Json{{"frame", guestFrame},
                {"scene", seen.Scene},
                {"room", seen.Room},
                {"position", {seen.Position[0], seen.Position[1], seen.Position[2]}},
                {"yaw", static_cast<float>(seen.RotY) * (180.0F / 32768.0F)},
                {"gameplay", seen.Gameplay}};
  };
  const auto finish = [&](std::string_view result, Json detail) {
    devLab->Answer(*devLabCommand, result, detail);
    devLabCommand.reset();
  };
  const auto vector3 = [](const Json &value) {
    return std::array<float, 3>{value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>()};
  };
  if (!devLabCommand) {
    devLabCommand = devLab->Next();
    if (!devLabCommand) return;
    devLabFrames = 0;
    devLabSawArrival = false;
    const auto &command = *devLabCommand;
    const std::string op = command["op"].get<std::string>();
    try {
      if (op == "warp" && command.contains("better")) {
        // An entrance of the Debug Warp Screen's Better list ([scene, entrance]
        // indices), with age ("child"/"adult") and time ("day"/"night").
        const auto scenes = Sm3dlNativeGame::DevWarpBetterScenes();
        const auto scene = command["better"].at(0).get<size_t>();
        const auto entrance = command["better"].at(1).get<size_t>();
        if (scene >= scenes.size() || entrance >= scenes[scene].Count)
          throw std::out_of_range("no such Better scene/entrance");
        devWarp->WarpTo(Sm3dlNativeGame::DevWarpBetterEntrances()[scenes[scene].First + entrance],
                        command.value("age", std::string("child")) == "adult" ? Sm3dlNativeGame::DevWarpAge::Adult
                                                                               : Sm3dlNativeGame::DevWarpAge::Child,
                        command.value("time", std::string("day")) == "night");
      } else if (op == "warp") {
        // Link respawns at the position in the room (SoH's warp point), facing yaw.
        Sm3dlNativeGame::DevWarpPoint point;
        point.EntranceId = command.value("entrance", 0);
        point.RoomNum = static_cast<int8_t>(command.value("room", 0));
        const auto position = vector3(command.at("position"));
        std::copy(position.begin(), position.end(), point.Position);
        point.RotY = static_cast<int16_t>(std::lround(command.value("yaw", 0.0) * 32768.0 / 180.0));
        devWarp->WarpToPlace("lab " + command.value("id", Json()).dump(), point);
      } else if (op == "camera") {
        camera.SetPose(vector3(command.at("eye")), command.value("yaw", 0.0F), command.value("pitch", 0.0F));
        devLabAppliedAt = camera.AppliedCount();
      } else if (op == "camera_off") {
        camera.SetActive(false);
        finish("ok", place());
      } else if (op == "stick") {
        // Held on the circle pad from the next input frame until another
        // "stick" (x/y in -1..1; y=1 walks forward, 0/0 releases).
        devLabStickX = static_cast<int16_t>(std::lround(std::clamp(command.value("x", 0.0), -1.0, 1.0) * 154.0));
        devLabStickY = static_cast<int16_t>(std::lround(std::clamp(command.value("y", 0.0), -1.0, 1.0) * 154.0));
        // "buttons": 3DS buttons held with it (["R"] raises the shield).
        devLabButtons = 0U;
        static constexpr std::pair<const char *, ThreeDsRecomp::Input::Button> kNames[] = {
            {"A", ThreeDsRecomp::Input::Button::A}, {"B", ThreeDsRecomp::Input::Button::B},
            {"X", ThreeDsRecomp::Input::Button::X}, {"Y", ThreeDsRecomp::Input::Button::Y},
            {"L", ThreeDsRecomp::Input::Button::L}, {"R", ThreeDsRecomp::Input::Button::R},
            {"ZL", ThreeDsRecomp::Input::Button::Zl}, {"ZR", ThreeDsRecomp::Input::Button::Zr}};
        for (const auto &name : command.value("buttons", Json::array())) {
          for (const auto &[label, button] : kNames)
            if (name == label) devLabButtons |= ThreeDsRecomp::Input::ButtonMask(button);
        }
        finish("ok", {{"frame", guestFrame}, {"x", devLabStickX}, {"y", devLabStickY}, {"buttons", devLabButtons}});
      } else if (op == "capture") {
        // Written by the render stream with this frame; the file appears shortly after.
        pendingForcedScreenshot = command.at("path").get<std::string>();
        finish("ok", {{"frame", guestFrame}, {"path", pendingForcedScreenshot.string()}});
      } else if (op == "status") {
        const auto environment = sceneEnvironment->Snapshot();
        auto detail = place();
        detail["playState"] = sceneViewProbe.Stats().LastPlayStateAddress;
        detail["warp"] = status.Message;
        detail["profile"] = {{"file", environment.FileExists ? environment.Path.string() : std::string()},
                             {"enabled", environment.Profile.Enabled},
                             {"revision", environment.Revision},
                             {"error", environment.Error}};
        finish("ok", detail);
      } else if (op == "graphics") {
        // A partial "Graphics" block, applied like an F1 commit (not saved),
        // as the qualification schedule does.
        auto &graphicsSettings = Fast::Sm3dl::GraphicsSettingsRuntime::Instance();
        const auto current = graphicsSettings.Snapshot();
        const auto decoded = Fast::Sm3dl::DeserializeGraphicsSettings(
            Sm3dlNativeGame::MergeScheduledGraphics(Fast::Sm3dl::SerializeGraphicsSettings(current),
                                                    command.at("graphics")),
            current);
        const auto applied = graphicsSettings.Apply(decoded.Value, false);
        const auto issueDetails = [](const auto& issues, const char* phase) {
          auto details = Json::array();
          for (const auto& issue : issues) {
            details.push_back({{"field", issue.Field}, {"message", issue.Message}, {"corrected", issue.Corrected}});
            std::fprintf(stderr, "SM3DL_DEV_LAB_GRAPHICS_ISSUE phase=%s field=\"%s\" corrected=%d message=\"%s\"\n",
                         phase, issue.Field.c_str(), issue.Corrected, issue.Message.c_str());
          }
          return details;
        };
        const auto effective = graphicsSettings.SnapshotForRendering();
        const auto effectiveJson = Fast::Sm3dl::SerializeGraphicsSettings(effective.Value);
        finish(applied.Accepted() && !decoded.UnsupportedFutureVersion ? "ok" : "failed",
               {{"frame", guestFrame}, {"decodeIssues", decoded.Issues.size()},
                {"applyIssues", applied.Issues.size()},
                {"decodeIssueDetails", issueDetails(decoded.Issues, "decode")},
                {"applyIssueDetails", issueDetails(applied.Issues, "apply")},
                {"effectiveSurfaceLighting", effectiveJson["Effects"]["SurfaceLighting"]},
                {"effectiveDirectionalShadows", effectiveJson["Effects"]["DirectionalShadows"]["Mode"]},
                {"effectiveCasterFaces", static_cast<unsigned>(effective.Environment.CasterFaces)}});
      } else if (op == "surface_trace") {
        // The surface-lighting candidates of the next frames, one JSON line each.
        Fast::Renderer3ds::PicaSurfaceDebug::Instance().RequestTrace(command.at("path").get<std::string>(),
                                                                     command.value("frames", 1U),
                                                                     command.value("census", false));
        finish("ok", {{"frame", guestFrame}});
      } else if (op == "surface_exempt") {
        // Candidates first..last keep their native appearance ({} clears).
        Fast::Renderer3ds::PicaSurfaceDebug::Instance().SetExemptRange(command.value("first", 1U),
                                                                       command.value("last", 0U));
        finish("ok", {{"frame", guestFrame}});
      } else if (op == "peek") {
        // Guest memory as hex (at most 4 KiB): finding actor fields.
        const uint32_t address = command.at("address").get<uint32_t>();
        const uint32_t size = std::min(command.value("size", 256U), 4096U);
        std::string hex;
        hex.reserve(size * 2U);
        static constexpr char kDigits[] = "0123456789abcdef";
        bool readable = true;
        for (uint32_t i = 0; i < size && readable; ++i) {
          uint8_t byte = 0;
          readable = processStorage->Memory().Read8(address + i, &byte);
          hex += kDigits[byte >> 4U];
          hex += kDigits[byte & 15U];
        }
        finish(readable ? "ok" : "failed", {{"frame", guestFrame}, {"address", address}, {"hex", hex}});
      } else if (op == "poke16") {
        // One halfword written into guest memory (developer experiments only).
        const uint32_t address = command.at("address").get<uint32_t>();
        const uint16_t value = static_cast<uint16_t>(command.at("value").get<int>());
        const bool written = processStorage->Memory().Write16(address, value);
        finish(written ? "ok" : "failed", {{"frame", guestFrame}, {"address", address}});
      } else if (op == "water") {
        // The scene's water boxes as the renderer receives them.
        const auto water = Sm3dlNativeGame::CaptureNativeWaterBodies(sceneViewProbe.Stats().LastPlayStateAddress, processStorage->Memory());
        Json bodies = Json::array();
        for (uint32_t i = 0; i < water.Count; ++i) {
          const auto &body = water.Bodies[i];
          bodies.push_back({{"min", {body.MinimumXZ[0], body.MinimumXZ[1]}},
                            {"max", {body.MaximumXZ[0], body.MaximumXZ[1]}},
                            {"y", body.SurfaceY},
                            {"properties", body.Properties}});
        }
        auto detail = place();
        detail["water"] = std::move(bodies);
        finish("ok", detail);
      } else if (op == "actors") {
        // The live actors (optionally only some ids): id, params, instance,
        // room, world position and scale.
        Json actors = Json::array();
        std::vector<uint16_t> only;
        if (command.contains("ids"))
          for (const auto &id : command["ids"]) only.push_back(id.get<uint16_t>());
        for (const auto &a : Sm3dlNativeGame::CaptureNativeActors(sceneViewProbe.Stats().LastPlayStateAddress,
                                                                  processStorage->Memory())) {
          if (!only.empty() && std::find(only.begin(), only.end(), a.Id) == only.end()) continue;
          actors.push_back({{"id", a.Id},
                            {"params", a.Params},
                            {"category", a.Category},
                            {"room", a.Room},
                            {"address", a.Address},
                            {"position", {a.Position[0], a.Position[1], a.Position[2]}},
                            {"scale", {a.Scale[0], a.Scale[1], a.Scale[2]}}});
        }
        auto detail = place();
        detail["actors"] = std::move(actors);
        finish("ok", detail);
      } else if (op == "emitters") {
        // The native lights linked now (LightContext), with their owners.
        Json lights = Json::array();
        const uint32_t playState = sceneViewProbe.Stats().LastPlayStateAddress;
        for (const auto &e : Sm3dlNativeGame::CaptureNativeEmitters(playState, processStorage->Memory())) {
          Json light = {{"type", e.Type},
                        {"position", {e.Position[0], e.Position[1], e.Position[2]}},
                        {"direction", {e.Direction[0], e.Direction[1], e.Direction[2]}},
                        {"color", {e.Color[0], e.Color[1], e.Color[2]}},
                        {"radius", e.Radius}};
          if (e.Owner && e.Owner->Kind == "actor")
            light["owner"] = {{"kind", "actor"},
                              {"actorId", e.Owner->ActorId},
                              {"actor", e.Owner->ActorAddress},
                              {"params", e.Owner->Params},
                              {"offset", e.Owner->Offset}};
          else if (e.Owner)
            light["owner"] = {{"kind", e.Owner->Kind}, {"offset", e.Owner->Offset}};
          lights.push_back(std::move(light));
        }
        auto detail = place();
        detail["lights"] = std::move(lights);
        finish("ok", detail);
      } else if (op == "gizmos") {
        sceneEnvironment->ShowLightGizmos(command.value("shown", true));
        finish("ok", {{"frame", guestFrame}});
      } else if (op == "quit") {
        finish("ok", place());
        devLabQuit = true;
      } else if (op != "wait" && op != "gameplay") {
        finish("rejected", {{"reason", "unknown op"}});
      }
    } catch (const std::exception &error) {
      finish("rejected", {{"reason", error.what()}});
    }
    return;
  }
  ++devLabFrames;
  const auto &command = *devLabCommand;
  const std::string op = command["op"].get<std::string>();
  if (op == "warp") {
    // Settled: the given frames after arriving (title cards and fades).
    if (status.Phase == Sm3dlNativeGame::DevWarpPhase::Failed) {
      finish("failed", {{"reason", status.Message}});
    } else if (status.Phase == Sm3dlNativeGame::DevWarpPhase::Arrived) {
      if (!devLabSawArrival) {
        devLabSawArrival = true;
        devLabFrames = 0;
      } else if (devLabFrames >= command.value("settleFrames", 60U)) {
        finish("ok", place());
      }
    } else if (devLabFrames >= 3600U) {
      finish("timeout", {{"reason", status.Message}});
    }
  } else if (op == "camera") {
    // Held until the game took the free view for the given frames from the
    // main camera (PlayState +0xA64, 0): a cutscene camera does not count.
    int16_t activeCamera = -1;
    const uint32_t playState = sceneViewProbe.Stats().LastPlayStateAddress;
    if (playState != 0U)
      (void)processStorage->Memory().Read16(playState + 0xA64U, reinterpret_cast<uint16_t *>(&activeCamera));
    if (activeCamera != 0) devLabAppliedAt = camera.AppliedCount();
    const uint64_t applied = camera.AppliedCount() - devLabAppliedAt;
    if (applied >= command.value("holdFrames", 45U))
      finish("ok", {{"frame", guestFrame}, {"applied", applied}});
    else if (devLabFrames >= command.value("timeoutFrames", 900U))
      finish("timeout", {{"frame", guestFrame}, {"applied", applied}, {"activeCamera", activeCamera}});
  } else if (op == "wait") {
    if (devLabFrames >= command.value("frames", 30U)) finish("ok", place());
  } else if (op == "gameplay") {
    // Until the player is in control (a script started at boot waits here
    // through the title screen and the file select).
    if (seen.Gameplay) finish("ok", place());
  }
}

void NativeA32WindowSession::UpdateInputBench(Sm3dlNativeGame::NativeA32InputFrame &inputFrame) {
  using Bench = Sm3dlNativeGame::InputBench;
  if (inputBench.GetMode() == Bench::Mode::Off || devWarp == nullptr) return;
  const auto warpStatus = devWarp->Status();
  const bool arrived = warpStatus.Phase == Sm3dlNativeGame::DevWarpPhase::Arrived;
  const bool gameplay = warpStatus.Observation.Gameplay;
#if defined(__SWITCH__)
  const bool stop = Fast::Sm3dl::DebugMenuOpen();
  const std::filesystem::path root = "sdmc:/switch/sm3dl";
#else
  const bool stop = false;
  const std::filesystem::path root = ".";
#endif
  const auto event = inputBench.Step(frameCount, gameplay, arrived, stop, inputFrame);
  if (event == Bench::Event::None) return;
  const bool recording = inputBench.GetMode() == Bench::Mode::Record;
  std::ofstream status(root / "logs" / "bench_status.txt", std::ios::trunc);
  if (event == Bench::Event::Started) {
    inputBenchStarted = std::chrono::steady_clock::now();
    status << (recording ? "recording" : "replaying") << " guest_frame=" << frameCount << '\n';
    return;
  }
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - inputBenchStarted).count();
  const uint32_t frames = inputBench.WalkFrame();
  if (recording) {
    std::error_code ignored;
    std::filesystem::create_directories(root / "bench", ignored);
    std::ofstream(root / "bench" / "input.json", std::ios::trunc) << inputBench.Recording().ToJson();
    status << "recorded frames=" << inputBench.Recording().EndFrame()
           << " segments=" << inputBench.Recording().SegmentCount() << " seconds=" << seconds << '\n';
  } else {
    status << "done frames=" << frames << " seconds=" << seconds
           << " guest_fps=" << (seconds > 0.0 ? frames / seconds : 0.0) << '\n';
  }
}

void NativeA32WindowSession::UpdateDevFreeCamera(Sm3dlNativeGame::NativeA32InputFrame &inputFrame) {
  auto &freeCamera = *nativeCandidateDispatch.DevFreeCamera;
  const Uint8 *keys = SDL_GetKeyboardState(nullptr);
  const auto &io = ImGui::GetIO();
#if defined(__SWITCH__)
  // Console build: controller only (Fast3dWindow ignores the keyboard too).
  const bool keyboard = false;
  (void)io;
#else
  const bool keyboard = keys != nullptr && !io.WantCaptureKeyboard;
#endif
  const bool toggle = keyboard && keys[SDL_SCANCODE_F6] != 0U;
  if (toggle && !devFreeCameraToggleHeld) freeCamera.SetActive(!freeCamera.Active());
  devFreeCameraToggleHeld = toggle;
  const auto now = std::chrono::steady_clock::now();
  const float seconds = devFreeCameraLastRefresh.time_since_epoch().count() == 0
      ? 0.0F
      : std::min(std::chrono::duration<float>(now - devFreeCameraLastRefresh).count(), 0.1F);
  devFreeCameraLastRefresh = now;
  // Physical sources, not the game's bindings (its R is the right mouse
  // button): the mouse motion since the last refresh, the pad as it is.
  auto &sources = nativeControlPollingState;
  const float mouseX = static_cast<float>(sources.DevMouseDeltaX);
  const float mouseY = static_cast<float>(sources.DevMouseDeltaY);
  sources.DevMouseDeltaX = sources.DevMouseDeltaY = 0;
  if (!freeCamera.Active()) return;
  // Pad: left stick moves, right stick looks (120 degrees per second), L/R
  // shoulders down/up.
  float forward = sources.DevPadLeftStick[1];
  float right = sources.DevPadLeftStick[0];
  float up = (sources.DevPadRightShoulder ? 1.0F : 0.0F) - (sources.DevPadLeftShoulder ? 1.0F : 0.0F);
  float yaw = -sources.DevPadRightStick[0] * 120.0F * seconds;
  float pitch = sources.DevPadRightStick[1] * 120.0F * seconds;
  float multiplier = 1.0F;
  if (keyboard) {
    // WASD moves, Q/E down/up, Shift faster, Ctrl slower.
    forward += (keys[SDL_SCANCODE_W] ? 1.0F : 0.0F) - (keys[SDL_SCANCODE_S] ? 1.0F : 0.0F);
    right += (keys[SDL_SCANCODE_D] ? 1.0F : 0.0F) - (keys[SDL_SCANCODE_A] ? 1.0F : 0.0F);
    up += (keys[SDL_SCANCODE_E] ? 1.0F : 0.0F) - (keys[SDL_SCANCODE_Q] ? 1.0F : 0.0F);
    if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) multiplier = 4.0F;
    if (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]) multiplier = 0.25F;
  }
  // Right mouse button held: look (0.15 degrees per pixel).
  if (sources.DevMouseRightHeld && !io.WantCaptureMouse) {
    yaw -= mouseX * 0.15F;
    pitch -= mouseY * 0.15F;
  }
  const auto clampAxis = [](float value) { return std::clamp(value, -1.0F, 1.0F); };
  freeCamera.Move(clampAxis(forward), clampAxis(right), clampAxis(up), yaw, pitch, seconds, multiplier);
  // Link stays still: the game sees no pad, sticks or touch.
  inputFrame.Hid.Buttons = 0U;
  inputFrame.Hid.CirclePadX = inputFrame.Hid.CirclePadY = 0;
  inputFrame.Hid.TouchPressed = false;
  inputFrame.CStick = {};
}
#endif

void NativeA32WindowSession::PublishNativeSceneView() {
  auto &process = *processStorage;
  // Guest memory is read here; the scene environment, the duplicate check
  // and the publish belong to the renderer and run in its order.
  auto snapshot = sceneViewProbe.Capture(process.Memory());
  auto environmentTime = snapshot
      ? Sm3dlNativeGame::CaptureSceneEnvironmentTime(snapshot->PlayStateAddress, process.Memory())
      : std::nullopt;
  if (environmentTime)
    environmentTime->Group = Sm3dlNativeGame::CaptureNativeEnvironmentGroup(
        snapshot->PlayStateAddress, process.Memory(), &environmentTime->AuthoredScene);
  // Where Link is (world position +0x28, shape yaw +0xBE: 0 faces +Z,
  // 0x4000 +X), for lights placed from F1.
  std::optional<Sm3dlNativeGame::ScenePlayerPlacement> player;
  if (const uint32_t actor = playerTimingProbe.Stats().LastPlayerAddress; actor != 0U) {
    Sm3dlNativeGame::ScenePlayerPlacement placement;
    uint32_t bits[3]{};
    uint16_t yaw = 0;
    if (process.Memory().Read32(actor + 0x28U, &bits[0]) &&
        process.Memory().Read32(actor + 0x2CU, &bits[1]) &&
        process.Memory().Read32(actor + 0x30U, &bits[2]) &&
        process.Memory().Read16(actor + 0xBEU, &yaw)) {
      for (size_t axis = 0; axis < 3; ++axis)
        placement.Position[axis] = std::bit_cast<float>(bits[axis]);
      placement.Yaw = static_cast<float>(static_cast<int16_t>(yaw)) * (180.0F / 32768.0F);
      if (std::isfinite(placement.Position[0]) && std::isfinite(placement.Position[1]) &&
          std::isfinite(placement.Position[2]))
        player = placement;
    }
  }
  // Light gizmos also show while the developer free camera looks around.
  bool freeCamera = false;
#if defined(SM3DL_DEVELOPER_TOOLS)
  freeCamera = nativeCandidateDispatch.DevFreeCamera->Active();
  if (devEmitterLog && snapshot)
    devEmitterLog->Observe(++devEmitterFrames, snapshot->PlayStateAddress, snapshot->SceneId, process.Memory());
#endif
  renderStream.Submit([&, snapshot, environmentTime, player, freeCamera] {
  Fast::GlPerf::SectionScope perfScene(Fast::GlPerf::Section::SceneEnv);
  if (frameSpikesEnabled && snapshot && snapshot->SceneId.has_value()) {
    // Scene change (warp, door, loading): logs/spikes.txt ctx=load.
    const uint32_t scene = *snapshot->SceneId;
    if (spikeLastScene.has_value() && *spikeLastScene != scene)
      spikeSceneChangePresent = spikePresents;
    spikeLastScene = scene;
  }
  sceneEnvironment->ObserveScene(snapshot ? snapshot->SceneId : std::nullopt,
      environmentTime.value_or(Sm3dlNativeGame::SceneEnvironmentTime{}), player);
  sceneEnvironment->PollProfileFiles();
  const auto shadowSettings = Fast::Sm3dl::GraphicsSettingsRuntime::Instance().SnapshotForRendering();
  picaCompositionTracker.SetRoomShadowShellsEnabled(
      shadowSettings.Environment.CasterFaces == Fast::Renderer3ds::ShadowCasterFaces::InteriorShells &&
      shadowSettings.Value.Effects.DirectionalShadows.Mode == Fast::Sm3dl::DirectionalShadowMode::VirtualShadowMaps);
  sceneEnvironment->PublishLightGizmo(
      snapshot && snapshot->CameraAvailable ? std::optional(snapshot->Eye) : std::nullopt, freeCamera);
  if (!snapshot.has_value() ||
      snapshot->Serial == lastPublishedSceneViewSerial) {
    return;
  }
  const Fast::Sm3dl::TitleSceneViewSubmission view{
      snapshot->GuestFunction,
      snapshot->GuestReturnAddress,
      snapshot->Left,
      snapshot->Right,
      snapshot->Bottom,
      snapshot->Top,
      snapshot->NearPlane,
      snapshot->FarPlane,
      snapshot->Eye,
      snapshot->At,
      snapshot->CameraAvailable,
      // Rooms share their scene's coordinates; another scene is another world.
      snapshot->SceneId.has_value() ? uint64_t{*snapshot->SceneId} + 1U : 0U,
  };
  if (titleRenderBackend != nullptr &&
      titleRenderBackend->PublishSceneView(view)) {
    lastPublishedSceneViewSerial = snapshot->Serial;
    ++publishedSceneViewCount;
  }
  });
}

// Guest memory and guest interrupts belong to the guest. The renderer
// reaches them only from a command the guest waits for (inline or Run);
// anything else would race the running guest, so it fails instead.
void NativeA32WindowSession::RequireStoppedGuest() {
  if (renderStream.InCommand() && !renderStream.InSynchronousCommand()) {
    throw std::runtime_error(
        "renderer reached guest state while the guest was running");
  }
}

std::vector<Fast::Renderer3ds::PicaTextureCopyReference> NativeA32WindowSession::CollectGuestCopyReferences() {
  auto &submissionQueue = *submissionQueueStorage;
  std::vector<Fast::Renderer3ds::PicaTextureCopyReference> references;
  submissionQueue.CollectLiveCopyReferences(references);
  for (const auto& draw : submissionQueue.PendingDraws()) {
    for (const auto& resource : draw.Resources) {
      references.insert(references.end(), resource.CopyReferences.begin(),
                        resource.CopyReferences.end());
    }
  }
  for (const auto& plan : picaPresentationScheduler.PendingDraws()) {
    Sm3dlNativeGame::CollectSm3dlPicaPlanCopyReferences(plan, references);
  }
  return references;
}

void NativeA32WindowSession::PinGpuCopyResources(const Sm3dlNativeGame::Sm3dlPicaVisualFrameViewSample& sample) {
  Fast::GlPerf::SectionScope perfPin(Fast::GlPerf::Section::PinCopy);
  auto &api = *apiPointer;
  pinnedCopyReferences = guestCopyReferences;
  if (previousVisualFrame) {
    Sm3dlNativeGame::CollectSm3dlPicaFrameCopyReferences(
        *previousVisualFrame, pinnedCopyReferences);
  }
  if (latestVisualFrame) {
    Sm3dlNativeGame::CollectSm3dlPicaFrameCopyReferences(
        *latestVisualFrame, pinnedCopyReferences);
  }
  // The active sample may already have left the accumulator, or may be
  // the new frame before it replaces latestVisualFrame.
  for (const auto& draw : sample.Draws) {
    if (draw.BasePlan != nullptr) {
      Sm3dlNativeGame::CollectSm3dlPicaPlanCopyReferences(
          *draw.BasePlan, pinnedCopyReferences);
    }
  }
  if (!api.SetPinnedPicaTextureCopies(pinnedCopyReferences, &renderError)) {
    throw std::runtime_error("native PICA copy retention failed: " + renderError);
  }
}

bool NativeA32WindowSession::FlushNativeDependencies() {
  auto &api = *apiPointer;
  // The accumulator is guest-owned, so whether there is dependency work is
  // known here; only real work waits for the renderer.
  if (!picaPresentationScheduler.ViewDependencyWork(dependencySampleScratch))
    return false;
  // Synchronous: raw copies read and write guest memory and signal PPF
  // while the guest waits.
  bool flushed = false;
  renderStream.Run([&] {
    // Without an acquired image the flush waits; PPF arrives later, as it
    // may on hardware.
    if (rendererFrameSkipped) return;
    // Deferred placeholders this flush executes are built now (the guest
    // waits here anyway); the render worker is idle inside Run.
    uint64_t lastDependencyDraw = 0U;
    for (const auto& draw : dependencySampleScratch.Draws) {
      if (draw.BasePlan != nullptr)
        lastDependencyDraw = std::max(lastDependencyDraw, draw.BasePlan->SubmissionId);
    }
    if (!picaPresentationScheduler.ResolveDeferredDraws(
            lastDependencyDraw,
            [&](Sm3dlNativeGame::Sm3dlPicaVulkanDrawPlan& plan) {
              return Sm3dlNativeGame::ResolveSm3dlPicaDeferredDrawPlan(plan, &renderError);
            })) {
      throw std::runtime_error(renderError);
    }
    guestCopyReferences = CollectGuestCopyReferences();
    PinGpuCopyResources(dependencySampleScratch);
    if (!picaPresentationScheduler.Execute(
            api, dependencySampleScratch, kNativeDependencyRenderTargetNamespace,
            Sm3dlNativeGame::Sm3dlPicaPresentationExecutionKind::DependencyFlush,
            false, &renderError)) {
      throw std::runtime_error("native PICA dependency flush failed: " + renderError);
    }
    flushed = true;
  });
  return flushed;
}

void NativeA32WindowSession::ExecuteVisualSample(const Sm3dlNativeGame::Sm3dlPicaVisualFrameViewSample &sample, Sm3dlNativeGame::Sm3dlPicaPresentationExecutionKind kind, bool present, const Fast::Sm3dl::NativeFrameTemporalSample& temporalSample, uint64_t renderTargetNamespace) {
  auto &api = *apiPointer;
  // Leaving the game: a command already running (a new frame followed by its
  // interpolated sample, a repeated sample of the previous frame) draws
  // nothing more once the exit has begun.
  if (renderStream.ShutdownRequested()) return;
  Fast::GlPerf::SectionScope perfVisual(Fast::GlPerf::Section::VisualSample);
  const auto started = std::chrono::steady_clock::now();
  (void)api.PublishPicaFrameTemporalSample(temporalSample);
  // Only displayed samples advance the grass colliders: the authoritative
  // replay of a new frame is not shown, and taking it as the previous position
  // gave the next displayed sample a backward sweep.
  if (present) Fast::Sm3dl::GrassInteractionBridge::Instance().SelectSample(temporalSample);
  PinGpuCopyResources(sample);
  // config/gpu_timing: step/interp frame and canonical (hidden) draws.
  // A new guest frame is every kind but the repeated (in-between) sample:
  // with interpolation the step frame presents an InterpolatedFrame (the
  // delayed sample at alpha 0), and the native replay may be skipped, so
  // counting only NativeFrame/CurrentFrame classified every step as interp.
  Fast::GlPerf::SampleScope perfSample(
      kind != Sm3dlNativeGame::Sm3dlPicaPresentationExecutionKind::RepeatedFrame,
      present);
  bool executed;
  {
    Fast::GlPerf::SectionScope perfExecute(Fast::GlPerf::Section::Execute);
    executed = picaPresentationScheduler.Execute(
        api, sample, renderTargetNamespace, kind, present, &renderError);
  }
  if (!executed) {
    throw std::runtime_error(
        "native PICA scheduled presentation failed: " + renderError);
  }
  const double elapsed = SecondsSince(started);
  if (present) {
    capturedTemporalSample = temporalSample;
    lastPresentedVisual.emplace(sample.TopTransfer, renderTargetNamespace);
  }
  rendererTiming->PicaBackendSeconds += elapsed;
  rendererTiming->VisualReplaySeconds += elapsed;
}

} // namespace Sm3dlA32Window
