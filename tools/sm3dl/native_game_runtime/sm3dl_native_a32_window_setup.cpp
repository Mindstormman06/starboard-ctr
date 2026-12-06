// Native A32 window session: setup (process image, host services, renderer, UI, initial state).
#include "sm3dl_native_settings_menu_runtime.h"
#include "sm3dl_native_a32_ctr_host.h"
#include "fast/sm3dl/gl_widescreen_menu_policy.h"
#include "sm3dl_native_a32_window_session.h"
#include "sm3dl_native_a32_ctr_save_safety.h"
#include "sm3dl_native_guest_overrides.h"
#include "sm3dl_switch_threads.h"
#if defined(__SWITCH__)
#include <EGL/egl.h>
#include <glad/glad.h>
#include <switch.h>
#include "fast/backends/gfx_sdl.h"
#include <algorithm>
#include <fstream>
#endif
// Deko3dRendererSelected() (sempre falso fora do Switch): o build Linux
// do executável com janela não compilava sem este include.
#include "fast/backends/gfx_deko3d.h"
#include "fast/backends/gfx_pica_raw_texture_copy.h"
#include "sm3dl_native_pica_program_descriptor.h"
#include <cstdlib>
#include <string>
#include <string_view>
#include "sm3dl_native_direct_aot.h"
#include "sm3dl_title_grass_rules.h"
#include "fast/sm3dl/graphics_settings_persistence.h"
#include "fast/sm3dl/gl_widescreen_policy.h"

namespace Sm3dlA32Window {

namespace {

std::vector<Sm3dlNativeGame::Sm3dlPicaPhysicalMemoryRegion>
BuildPicaMemoryRegions(
    const Sm3dlNativeGame::NativeA32ProcessImageManifest &manifest) {
  std::vector<Sm3dlNativeGame::Sm3dlPicaPhysicalMemoryRegion> regions{
      {0x20000000U, manifest.LinearHeapBaseAddress, manifest.LinearHeapSize}};
  for (const auto &region : manifest.SystemRegions) {
    if (region.Name == "ctr_vram") {
      regions.push_back({0x18000000U, region.Address, region.MappedSize});
      break;
    }
  }
  return regions;
}

#if defined(__SWITCH__)
constexpr const char *kSwitchAudioSampleRatePath =
    "sdmc:/switch/sm3dl/config/audio_sample_rate";
constexpr const char *kSwitchAudioDumpFlagPath =
    "sdmc:/switch/sm3dl/config/audio_dump";
constexpr const char *kSwitchAudioDumpPath =
    "sdmc:/switch/sm3dl/logs/audio_dump.wav";
constexpr uint32_t kSwitchAudioDumpSeconds = 60U;
// Horizon's renderer runs at 48 kHz: handing it 48 kHz PCM leaves no rate
// conversion outside the game's own resampler.
constexpr uint32_t kSwitchDefaultAudioSampleRate = 48000U;
// Frames per SDL device buffer. devkitPro's SDL (audren backend) keeps two
// such buffers and queues at most one per 5 ms renderer frame, so a buffer must
// last well over 5 ms: the former 160 frames (4.9 ms at 32728 Hz) delivered
// 32000 frames/s for a 32728 Hz voice and starved it continuously.
// SWITCHAUDIO_PlayDevice queues buffer i behind the playing one and polls, one
// renderer frame at a time, until i plays: the thread then has one buffer
// minus up to two 5 ms frames (polling and the renderer's lead) to queue the
// next. 512 frames (10.7 ms) left ~1 ms; the console's host queue grew as if
// the device drained 5-10% below 48 kHz, i.e. the voice ran dry between
// buffers (heard as grain). 1024 frames (21.3 ms) leave ~11 ms.
constexpr uint32_t kSwitchAudioDeviceFrames = 1024U;

// config/audio_sample_rate: a number in Hz (8000-192000); absent or invalid
// selects 48000. "32728" restores the former output at the DSP's own rate.
uint32_t ReadSwitchAudioSampleRate() {
  std::ifstream input(kSwitchAudioSampleRatePath);
  if (!input) {
    return kSwitchDefaultAudioSampleRate;
  }
  long long value = 0;
  if (!(input >> value) || value < 8000 || value > 192000) {
    std::fprintf(stderr, "audio: ignoring invalid %s\n",
                 kSwitchAudioSampleRatePath);
    return kSwitchDefaultAudioSampleRate;
  }
  return static_cast<uint32_t>(value);
}

// config/audio_device_frames: frames per SDL device buffer (256-4096). The
// audren backend keeps only two such buffers, so this is the slack the SDL
// audio thread has before the voice runs dry.
uint32_t ReadSwitchAudioDeviceFrames() {
  std::ifstream input("sdmc:/switch/sm3dl/config/audio_device_frames");
  long long value = 0;
  if (!input || !(input >> value) || value < 256 || value > 4096) {
    return kSwitchAudioDeviceFrames;
  }
  return static_cast<uint32_t>(value);
}
#endif

// config/audio_target_frames: device frames the host audio stream holds
// queued (512-16384; absent = the player's 2480). Less is less delay between
// picture and sound (about 21 ms per 1024 frames at 48 kHz, on top of the
// device's own two buffers) and more risk of the queue running dry
// (crackle) when the game delivers its audio in bursts.
std::optional<int32_t> ReadAudioTargetFrames() {
#if defined(__SWITCH__)
  std::ifstream input("sdmc:/switch/sm3dl/config/audio_target_frames");
  long long value = 0;
  if (!input || !(input >> value) || value < 512 || value > 16384) return std::nullopt;
  return static_cast<int32_t>(value);
#else
  const char *text = std::getenv("SM3DL_AUDIO_TARGET_FRAMES");
  if (text == nullptr) return std::nullopt;
  const long long value = std::strtoll(text, nullptr, 10);
  if (value < 512 || value > 16384) return std::nullopt;
  return static_cast<int32_t>(value);
#endif
}

// Host audio stream switches: on the Switch config/audio_thread and
// config/audio_stretch ("0" turns each off; absent = on); on the desktop
// SM3DL_AUDIO_THREAD / SM3DL_AUDIO_STRETCH ("1" turns each on).
bool ReadHostAudioSwitch(const char *configName, const char *environmentName) {
#if defined(__SWITCH__)
  (void)environmentName;
  std::ifstream input(std::string("sdmc:/switch/sm3dl/config/") + configName);
  if (!input) {
    return true;
  }
  std::string value;
  input >> value;
  return value != "0";
#else
  (void)configName;
  const char *value = std::getenv(environmentName);
  return value != nullptr && std::string_view(value) == "1";
#endif
}

} // namespace

void NativeA32WindowSession::Setup() {
  // Before any settings load: configurations older than schema 15 take the
  // title's shipped grass source and mask rules.
  Fast::Sm3dl::InstallTitleGrassRuleDefaults(Sm3dlNativeGame::Sm3dlTitleGrassRuleDefaults());
  if (launch.Host.Renderer != "opengl" &&
      launch.Host.Renderer != "nri" &&
      launch.Host.Renderer != "vulkan") {
    throw std::runtime_error(
        "the native process requires the OpenGL or NRI/Vulkan backend");
  }

  topScreenConfigRuntime =
      std::make_shared<Sm3dlNativeGame::TopScreenUiConfigRuntime>(
          launch.TopScreenConfigPath, launch.TopScreenConfig);
  controlConfigRuntime =
      std::make_shared<Sm3dlNativeGame::NativeControlConfigRuntime>(
          launch.ControlConfigPath, launch.ControlConfig);
  activeTopScreenConfig =
      topScreenConfigRuntime->Snapshot().Config;
#if defined(__SWITCH__)
  gSwitchUiProfile = Sm3dlNativeGame::Sm3dlUiProfileName(launch.UiProfile);
  gSwitchGameplayTiming =
      Sm3dlNativeGame::GameplayTimingModeName(launch.GameplayTiming);
  gSwitchControlProfile = Sm3dlNativeGame::NativeControlProfileName(
      controlConfigRuntime->Snapshot().Config.Profile);
  gSwitchPresentationRateHz = launch.PresentationRateHz;
  gSwitchWholeAotBlockBudget = launch.WholeAotBlockBudget;
  gSwitchPicaGeometryCacheEnabled =
      !launch.DisableOpenGlPicaGeometryCache;
#endif

  manifest = Sm3dlNativeGame::LoadNativeA32ProcessImageManifest(
      launch.A32ProcessManifestPath, &error);
  if (!manifest.has_value()) {
    throw std::runtime_error(error);
  }
#if defined(__SWITCH__)
  WriteSwitchBootStage("manifest_loaded");
#endif
  titleProfile = Sm3dlNativeGame::SelectCtrTitleProfile(manifest->TitleId);
  genericTitle = !titleProfile.LegacyGuestHooks;
  std::fprintf(stderr,
               "SM3DL_TITLE_PROFILE title_id=%016llx profile=%s\n",
               static_cast<unsigned long long>(manifest->TitleId.value_or(0U)),
               std::string(titleProfile.Name).c_str());
  if (!titleProfile.TopScreenUi &&
      launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen) {
    throw std::runtime_error(
        "--ui-profile topscreen is unsupported for this title");
  }

  if (!launch.ScenarioId.empty()) {
    scenarioCatalog =
        Sm3dlNativeGame::LoadNativeScenarioCatalog(launch.ScenarioCatalogPath);
    const auto *recipe = Sm3dlNativeGame::FindNativeScenarioRecipe(
        *scenarioCatalog, launch.ScenarioId);
    if (recipe == nullptr) {
      throw std::runtime_error("unknown structural scenario: " +
                               launch.ScenarioId);
    }
    scenarioBootstrap.emplace(scenarioCatalog->Runtime, *recipe);
    std::cout << "sm3dl_native_game: structural scenario " << recipe->Id
              << " selects " << recipe->ScenePath << " entrance "
              << recipe->EntranceIndex << '\n';
  }

  if (!launch.TopScreenTextureOverridePackPath.empty()) {
    const auto fontPath = launch.TopScreenTextureOverridePackPath.parent_path() / "font_coverage.zip";
    if (std::filesystem::is_regular_file(fontPath)) {
      hdFontsLoaded = hdFonts.Load(fontPath, &error);
      if (!hdFontsLoaded) std::cerr << "HD font coverage unavailable; re-run Forge: " << error << '\n';
    }
  }
  if (!launch.TopScreenTextureOverridePackPath.empty()) {
    if (!topScreenTextureOverridePack.Load(
            launch.TopScreenTextureOverridePackPath, &error)) {
      throw std::runtime_error("cannot load TopScreen texture overrides: " +
                               error);
    }
    topScreenTextureOverridePackPointer = &topScreenTextureOverridePack;
#if defined(__SWITCH__)
    gSwitchTopScreen211Assets =
        topScreenTextureOverridePack.FindProfileTexture(
            Sm3dlNativeGame::kTopScreen211MenuAtlasSemantic) != nullptr &&
        topScreenTextureOverridePack.FindProfileTexture(
            "sm3dl/topscreen/2.1.1/font_atlas") != nullptr;
#endif
  }

  picaFrontend.SetDiagnosticHistoryEnabled(false);
  picaCompositionDomain =
      Sm3dlNativeGame::Sm3dlPicaCompositionDomain::Unknown;
  // sm3dl_game_language.json: the builds before the rename wrote
  // game_language.json in their own format beside it; it is read once and left
  // as it is, so the fallback NRO (an earlier build) keeps starting.
  languageSettings = std::make_shared<Sm3dlNativeGame::GameLanguageSettings>(
      std::filesystem::path(launch.Host.ConfigurationPath).parent_path() / "sm3dl_game_language.json",
      std::vector<Sm3dlNativeGame::GameLanguage>{{"en", "English", 1U}},
      std::filesystem::path(launch.Host.ConfigurationPath).parent_path() / "game_language.json");
  hostConfig.SystemLanguage = languageSettings->SystemId();
  hostConfig.ResourceLimitValues = manifest->ResourceLimitValues;
  hostConfig.ResourceCurrentValues = manifest->ResourceCurrentValues;
  hostConfig.LinearHeapBaseAddress = manifest->LinearHeapBaseAddress;
  hostConfig.LinearHeapSize = manifest->LinearHeapSize;
  hostConfig.HeapBaseAddress = manifest->HeapBaseAddress;
  hostConfig.HeapSize = manifest->HeapSize;
  hostConfig.RomFsImagePath = manifest->RomFsImagePath;
  hostConfig.RomFsImageOffset = manifest->RomFsImageOffset;
  hostConfig.RomFsImageSize = manifest->RomFsImageSize;
  hostConfig.ExeFsDirectory = manifest->ExeFsDirectory;
  hostConfig.PicaFrontend = &picaFrontend;
  // GX worker (sm3dl_native_pica_gx_worker.h): made here because the host
  // services keep the pointer; it takes requests only once enabled below.
  hostConfig.PicaAsync = &gxWorkerStorage.emplace(picaFrontend);
  hostConfig.PicaCompositionDomain = &picaCompositionDomain;
  hostConfig.PicaCompositionProvider = &picaCompositionTracker;
  const bool defaultDesktopSave = launch.SaveDataDirectory.empty();
  hostConfig.SaveDataDirectory = Sm3dlNativeGame::ResolveCtrTitleSaveDataDirectory(
      defaultDesktopSave
          ? launch.A32ProcessManifestPath.parent_path() /
                "sm3dl_native_savedata"
          : launch.SaveDataDirectory,
      true, manifest->TitleId);
  if (defaultDesktopSave) {
    Sm3dlNativeGame::MigrateLegacyCtrSaveDataIfNeeded(
        hostConfig.SaveDataDirectory,
        Sm3dlNativeGame::LegacyDesktopSaveDataDirectory(
            launch.A32ProcessManifestPath.parent_path()));
  } else if (Sm3dlNativeGame::CtrLexicalDirectory(hostConfig.SaveDataDirectory) ==
             std::filesystem::path(Sm3dlNativeGame::kSm3dlSwitchSaveDataDirectory)) {
    Sm3dlNativeGame::MigrateLegacyCtrSaveDataIfNeeded(
        hostConfig.SaveDataDirectory,
        Sm3dlNativeGame::LegacySwitchSaveDataDirectory(manifest->TitleId));
  }
  saveDataDirectory = hostConfig.SaveDataDirectory;
  // Save states default to a folder beside the executable on Windows and beside
  // the save data elsewhere; --quick-state pins one file for scripted runs.
#if defined(_WIN32)
  constexpr bool kSavestatesBesideExecutable = true;
#else
  constexpr bool kSavestatesBesideExecutable = false;
#endif
  savestateLibrary = std::make_shared<Sm3dlNativeGame::SavestateLibrary>(
      std::filesystem::path(launch.Host.ConfigurationPath).parent_path() / "savestates.json",
      Sm3dlNativeGame::DefaultSavestateDirectory(
          kSavestatesBesideExecutable,
          std::filesystem::path(std::u8string(
              reinterpret_cast<const char8_t *>(Ship::Context::GetAppBundlePath().c_str()))),
          hostConfig.SaveDataDirectory),
      launch.QuickStatePath);
  quickStatePath = launch.QuickStatePath.empty() ? savestateLibrary->Directory()
                                                 : launch.QuickStatePath;
  savestateCompatibility = Sm3dlNativeGame::NativeA32SavestateCompatibility{
      manifest->CodeBinSha256,
      manifest->ProcessName,
      std::string(sm3dl::recomp::kA32SourceSnapshotId),
  };
  hostConfig.StubUnknownServices = titleProfile.StubUnknownServices;
  hostConfig.KernelWaitTimeouts = titleProfile.KernelWaitTimeouts;
  // SM3DL_FIXED_DATE_MS: RTC fixo (ms desde a época CTR "1900") mais o
  // relógio virtual, como no boot probe; sem a variável, o relógio do host.
  if (const char *fixedDate = std::getenv("SM3DL_FIXED_DATE_MS")) {
    hostConfig.FixedDateTimeMilliseconds =
        std::string_view(fixedDate) == "probe"
            ? titleProfile.ProbeDateTimeMilliseconds
            : std::strtoull(fixedDate, nullptr, 10);
  }
  hostConfig.DetailedSvcDiagnostics = launch.ExtendedDiagnostics;
  hostConfig.ProfileRuntime = launch.ProfileA32Runtime;
  // SM3DL_GUEST_STATE_DUMP=<N>: despejo do estado das threads do guest a
  // cada N VBlanks no stderr (sm3dl_native_a32_guest_state_dump.h).
  if (const auto interval = Sm3dlNativeGame::ParseGuestStateDumpInterval(
          std::getenv("SM3DL_GUEST_STATE_DUMP"))) {
    hostConfig.CollectIpcNameCounts = true;
    guestStateDumper =
        std::make_unique<Sm3dlNativeGame::GuestStateDumper>(*interval);
    guestStateDumper->SetMemoryRanges(Sm3dlNativeGame::ParseGuestMemoryRanges(
        std::getenv("SM3DL_GUEST_STATE_MEM")));
  }
  // Fronteira de quadro pelo perfil de título. O SM3DL segue nos PCs de
  // sempre e o host não recebe provedor (FrameBoundary nulo): Zelda igual.
  frameBoundaryProvider =
      Sm3dlNativeGame::MakeFrameBoundaryProvider(titleProfile);
  if (frameBoundaryProvider->Source() ==
      Sm3dlNativeGame::CtrFrameBoundarySource::GspPresent) {
    hostConfig.FrameBoundary = frameBoundaryProvider.get();
  }
  hostConfig.BackupSaveDataOnOpen = true;
  auto &hostServices = hostServicesStorage.emplace(std::move(hostConfig));
  // Make the session's verified save backup before gameplay starts so the
  // game's first save write does not stall waiting on backup I/O (B35).
  hostServices.PrepareSessionSaveBackup();
  frameRateContract =
      Sm3dlNativeGame::ResolveNativeFrameRateContract(
          launch.GameplayTiming, launch.PresentationRateHz);
  savestateCompatibility.GameplayTiming = frameRateContract.Mode;
#if defined(__SWITCH__)
  gSwitchVisualInterpolation = frameRateContract.VisualInterpolationAllowed;
  // The homebrew arguments always name the timing and presentation rate
  // (config/fps60); they, not the graphics settings, set the pacing here.
  launchFrameRateMode = Sm3dlNativeGame::ResolveLaunchFrameRateMode(
      launch.GameplayTiming, launch.PresentationRateHz);
#else
  // SM3DL_LAUNCH_FRAME_RATE=1: as on the console, the arguments
  // (--gameplay-timing, --presentation-rate) set the pacing instead of the
  // graphics settings (testing config/fps60's path with the desktop OpenGL).
  if (std::getenv("SM3DL_LAUNCH_FRAME_RATE") != nullptr) {
    launchFrameRateMode = Sm3dlNativeGame::ResolveLaunchFrameRateMode(
        launch.GameplayTiming, launch.PresentationRateHz);
  }
#endif
  auto &frameRatePolicy = frameRatePolicyStorage.emplace(frameRateContract);
  widescreenProjection.HdFonts = hdFontsLoaded ? &hdFonts : nullptr;
  widescreenProjection.FrameRatePolicy = &frameRatePolicy;
  widescreenProjection.FrameBoundary = frameBoundaryProvider.get();
  widescreenProjection.SceneViewProbe = &sceneViewProbe;
  widescreenProjection.PlayerTimingProbe = &playerTimingProbe;
  widescreenProjection.TemporalEventLedger = &temporalEventLedger;
  if (frameRateContract.Mode ==
      Sm3dlNativeGame::GameplayTimingMode::Enhanced60) {
    widescreenProjection.PlayerTemporalBridge = &playerTemporalBridge;
  }
  widescreenProjection.CollectExtendedDiagnostics = launch.ExtendedDiagnostics;
  widescreenProjection.ProfileA32Blocks = launch.ProfileA32Blocks;
  widescreenProjection.TraceA32Blocks = !launch.A32BlockTracePath.empty();
  {
    // Perfil por função do código guest e chave das substituições nativas.
    // Os dois só leem arquivos de configuração; sem eles nada muda.
    std::filesystem::path guestProfileConfig;
#if defined(__SWITCH__)
    guestProfileConfig = "sdmc:/switch/sm3dl/config/guest_profile";
    const std::filesystem::path guestProfileOutput =
        "sdmc:/switch/sm3dl/logs/guest_profile.txt";
    const std::filesystem::path guestFunctionMap =
        "sdmc:/switch/sm3dl/config/guest_functions.txt";
    std::error_code overridesError;
    Sm3dlNativeGame::SetSm3dlGuestOverridesActive(!std::filesystem::exists(
        "sdmc:/switch/sm3dl/config/guest_overrides_off", overridesError));
#else
    if (const char *path = std::getenv("SM3DL_GUEST_PROFILE")) {
      guestProfileConfig = path;
    }
    const std::filesystem::path guestProfileOutput = "guest_profile.txt";
    const std::filesystem::path guestFunctionMap = "guest_functions.txt";
    if (const char *overrides = std::getenv("SM3DL_GUEST_OVERRIDES")) {
      Sm3dlNativeGame::SetSm3dlGuestOverridesActive(
          std::string_view(overrides) != "0");
    }
#endif
    // As substituições de guest_overrides.json são PCs do SM3DL.
    if (!titleProfile.GuestOverrides)
      Sm3dlNativeGame::SetSm3dlGuestOverridesActive(false);
    // Perfil de pico (config/guest_spike_ms; desligado por padrão): liga o
    // perfil em todos os quadros mesmo sem config/guest_profile (aí sem o
    // relatório periódico) e grava logs/guest_spikes.txt e
    // logs/guest_spikes_summary.txt (sm3dl_guest_spike_profile.h).
    std::filesystem::path guestSpikeConfig;
#if defined(__SWITCH__)
    guestSpikeConfig = "sdmc:/switch/sm3dl/config/guest_spike_ms";
    const std::filesystem::path guestSpikeLog =
        "sdmc:/switch/sm3dl/logs/guest_spikes.txt";
    const std::filesystem::path guestSpikeSummary =
        "sdmc:/switch/sm3dl/logs/guest_spikes_summary.txt";
#else
    if (const char *path = std::getenv("SM3DL_GUEST_SPIKE_MS"))
      guestSpikeConfig = path;
    const std::filesystem::path guestSpikeLog = "guest_spikes.txt";
    const std::filesystem::path guestSpikeSummary = "guest_spikes_summary.txt";
#endif
    std::error_code spikeError;
    const bool guestSpikeFile =
        !guestSpikeConfig.empty() &&
        std::filesystem::exists(guestSpikeConfig, spikeError);
#if defined(SM3DL_GUEST_SPIKE_DEFAULT_MS)
    // Profiling build (CMake SM3DL_GUEST_SPIKE_DEFAULT_MS, with
    // SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=ON): the spike profile is on without
    // the config file, so the normal build, which refuses a run that needs
    // block hooks, never sees a file it cannot honour.
    const bool guestSpikes = true;
#else
    const bool guestSpikes = guestSpikeFile;
#endif
    Sm3dlNativeGame::GuestProfileOptions guestProfileOptions;
    bool guestProfileOn = Sm3dlNativeGame::GuestBlockProfiler::LoadConfig(
        guestProfileConfig, guestProfileOutput, guestFunctionMap,
        &guestProfileOptions);
    if (!guestProfileOn && guestSpikes) {
      guestProfileOptions = {};
      guestProfileOptions.DumpEveryHostFrames = 0U; // só o perfil de pico
      guestProfileOptions.OutputPath = guestProfileOutput;
      guestProfileOptions.FunctionMapPath = guestFunctionMap;
      guestProfileOn = true;
    }
    if (guestProfileOn) {
      // Segmento de texto do SM3DL (ExHeader): 0x00100000..0x004CA000.
      guestProfiler.Start(guestProfileOptions, 0x00100000U, 0x003CA000U);
      guestProfiler.SetAppendix([](std::ostream &out) {
        out << Sm3dlNativeGame::DescribeSm3dlGuestOverrides();
      });
    }
    if (guestSpikes && guestProfiler.Active()) {
      Sm3dlNativeGame::GuestSpikeConfig spikeConfig;
      std::string text;
      if (guestSpikeFile) {
        std::ifstream file(guestSpikeConfig);
        std::getline(file, text, '\0');
      }
#if defined(SM3DL_GUEST_SPIKE_DEFAULT_MS)
      if (!guestSpikeFile)
        text = std::to_string(SM3DL_GUEST_SPIKE_DEFAULT_MS) + " 400";
#endif
      Sm3dlNativeGame::ParseGuestSpikeConfig(text, &spikeConfig);
      const bool on = guestProfiler.EnableSpikes(spikeConfig, guestSpikeLog,
                                                 guestSpikeSummary);
      std::fprintf(stderr,
                   "SM3DL_GUEST_SPIKES enabled=%d threshold_ms=%.2f "
                   "load_ms=%.2f\n",
                   on ? 1 : 0, spikeConfig.ThresholdMs, spikeConfig.LoadMs);
    }
  }
  auto &blockTraceWriter = blockTraceWriterStorage.emplace(
      launch.A32BlockTracePath, widescreenProjection);
  blockEntryHooks = std::vector<uint32_t>{
      kMtx4x4BuildFrustum,
      kMtx4x4BuildOrthographicProjectionRotated,
      Sm3dlNativeGame::kSm3dlPlayerUpdateEntry,
      Sm3dlNativeGame::kSm3dlMeshCommandPacketSubmitEntry,
  };
  const auto frameBoundaryHooks = frameBoundaryProvider->GuestHookPcs();
  blockEntryHooks.insert(blockEntryHooks.end(), frameBoundaryHooks.begin(),
                         frameBoundaryHooks.end());
  const auto actorVisibilityHooks =
      Sm3dlNativeGame::NativeActorVisibilityHookPcs();
  blockEntryHooks.insert(blockEntryHooks.end(), actorVisibilityHooks.begin(),
                         actorVisibilityHooks.end());
  widescreenProjection.ActorVisibility.Diagnostics =
      std::getenv("SM3DL_ACTOR_VISIBILITY_DIAGNOSTICS") != nullptr;
  picaCompositionHooks =
      Sm3dlNativeGame::Sm3dlNativePicaCompositionHookPcs();
  blockEntryHooks.insert(blockEntryHooks.end(),
                         picaCompositionHooks.begin(),
                         picaCompositionHooks.end());
  if (widescreenProjection.PlayerTemporalBridge != nullptr) {
    const auto temporalHooks =
        Sm3dlNativeGame::NativeA32PlayerTemporalHookPcs();
    blockEntryHooks.insert(blockEntryHooks.end(), temporalHooks.begin(),
                           temporalHooks.end());
  }
  typedGameplayObservableExitHooks =
      Sm3dlNativeGame::Sm3dlTypedGameplayObservableExitPoints();
#if !defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  blockEntryHooks.insert(blockEntryHooks.end(),
                         typedGameplayObservableExitHooks.begin(),
                         typedGameplayObservableExitHooks.end());
#endif
  const auto &uiLifecycleEntries =
      Sm3dlNativeGame::Sm3dlNativeUiLifecycleBridge::GuestEntryPoints();
  blockEntryHooks.insert(blockEntryHooks.end(), uiLifecycleEntries.begin(),
                         uiLifecycleEntries.end());
  if (launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen) {
    const std::array topScreenHooks{
        Sm3dlNativeGame::kTopScreenQuestMaterializedHook,
        Sm3dlNativeGame::kTopScreenQuestSubmitModelsHook,
        Sm3dlNativeGame::kTopScreenQuestDrawHook,
        0x00300588U,
        0x002FEABCU,
        0x00311364U,
        kPauseProjectionPrepare,
        kPauseUiDraw,
        kPauseUiDrawReturn,
        kPauseRendererVisibilityNativeDraw,
        kPauseIconBuild};
    // Texture payloads are patched when the native pause owner has loaded
    // them, before its update can submit HUD or pause draws.
    blockEntryHooks.push_back(kPauseUiUpdate);
    blockEntryHooks.insert(blockEntryHooks.end(), topScreenHooks.begin(),
                           topScreenHooks.end());
    const std::array topScreenSourcePortHooks{
        kPauseTouchButtonsDrawCall,
        kPauseTouchButtonsTouchBranch,
        kPauseLowerScreenBlock,
        kPauseUiNativeUpdateCall,
        kPauseProjectionPrepareCall,
        kPauseAlternateViewportDrawCall,
        kPauseConditionalDrawCall,
        kPauseRoutedCommandCallA,
        kPauseRoutedCommandCallB,
        kPauseOverlayViewportDrawCall,
        kPauseAlternateRendererUpdateCall,
        kPauseSceneSevenDrawCall,
        kPauseSceneViewportDrawCall,
        kPauseSceneFiveDrawCall,
        Sm3dlNativeGame::kTopScreenSystemPageBoundary,
        kPauseTouchButtonsHeldDownQuery,
        kPauseTouchCoordinateUpdateCall,
        kPauseRendererVisibilityCall,
        kPauseControllerDrawCall,
        kTopScreenCameraNormal1Scalar,
        kTopScreenCameraFovScalar,
        kTopScreenCameraUpdateEntry,
        kTopScreenCameraUpdatePatchSite,
        kTopScreenGameplayCompositionPrefix,
        Sm3dlNativeGame::kTopScreenPageProjectionUploadCall,
        Sm3dlNativeGame::kTopScreenItemsPageDrawCall,
        Sm3dlNativeGame::kTopScreenItemsCursorDrawCallA,
        Sm3dlNativeGame::kTopScreenItemsCursorDrawCallB,
    };
    blockEntryHooks.insert(blockEntryHooks.end(),
                           topScreenSourcePortHooks.begin(),
                           topScreenSourcePortHooks.end());
    for (const auto &contract :
         Sm3dlNativeGame::TopScreenVerifiedControlFlowContracts()) {
      blockEntryHooks.push_back(contract.Entry);
    }
    for (const auto &contract :
         Sm3dlNativeGame::TopScreenVerifiedFloatLoadContracts()) {
      blockEntryHooks.push_back(contract.Entry);
    }
    for (const auto pc : Sm3dlNativeGame::TopScreenDungeonMapIconCoordinateSites())
      blockEntryHooks.push_back(pc);
    const auto itemHooks = Sm3dlNativeGame::TopScreenItemDispatchEntries();
    blockEntryHooks.insert(blockEntryHooks.end(), itemHooks.begin(), itemHooks.end());
    blockEntryHooks.push_back(Sm3dlNativeGame::kTopScreenInputUpdateBoundary);
  }
  if (launch.ExtendedDiagnostics) {
    const std::array diagnosticHooks{
        kEnMagInit,
        kEnMagUpdate,
        kEnMagDraw,
        kPauseUiUpdate,
        kPauseUiDraw,
        kFileSelectUpdate,
        kFileSelectInit,
        kFileChooseInit,
        kPlayTransitionUpdate,
        kFileSelectActivate,
        kBlockingQueuePop,
        kBlockingQueuePush,
        kRendererCommandQueueProcessPending,
        kBlockingQueueTryPush,
        kTaskQueueTakeFirstFromPriority,
        kTaskQueueEnqueuePriorityNode,
        kTaskQueueWorkerDrainPriorityNodes,
        kNngxP3dCallback,
        kNngxCommonInterruptHandler,
        kNngxCmdlistCompletionDispatch,
        kRendererGlobalCallbackAfterLookup,
    };
    blockEntryHooks.insert(blockEntryHooks.end(), diagnosticHooks.begin(),
                           diagnosticHooks.end());
  }
  std::sort(blockEntryHooks.begin(), blockEntryHooks.end());
  if (hdFontsLoaded) blockEntryHooks.push_back(Sm3dlNativeGame::kNativeQbfA4Blit);
  std::sort(blockEntryHooks.begin(), blockEntryHooks.end());
  blockEntryHooks.erase(
      std::unique(blockEntryHooks.begin(), blockEntryHooks.end()),
      blockEntryHooks.end());
#if defined(__SWITCH__)
  gSwitchBlockHookCount = blockEntryHooks.size();
  gSwitchBlockHooksSorted =
      std::is_sorted(blockEntryHooks.begin(), blockEntryHooks.end());
  gSwitchBlockHooksContainProcessEntry = std::binary_search(
      blockEntryHooks.begin(), blockEntryHooks.end(), 0x00100000U);
#endif
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  enableCompiledFunctions = true;
#else
  enableCompiledFunctions = !launch.DisableCompiledFunctions;
#endif
  wholeAotAvailable =
      Sm3dlNativeGame::Sm3dlWholeAotAvailable();
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  if (!wholeAotAvailable) {
    throw std::runtime_error(
        "whole-AOT product mode requires the audited generated backend");
  }
  enableWholeAot = true;
#else
  enableWholeAot = enableCompiledFunctions &&
                              !launch.DisableWholeAot &&
                              wholeAotAvailable;
#endif
  if (enableCompiledFunctions && !launch.DisableWholeAot &&
      !wholeAotAvailable) {
    std::cerr
        << "Warning: whole-AOT was requested but is not linked. "
           "Guest execution will use substantially slower fallback paths.\n";
  }
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  enableMassAot = false;
#else
  enableMassAot = enableCompiledFunctions &&
                             !launch.DisableMassAot &&
                             Sm3dlNativeGame::Sm3dlMassAotAvailable();
#endif
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  enableTrueAot = false;
#else
  enableTrueAot =
      enableCompiledFunctions && !launch.DisableTrueAotBlocks;
#endif
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  enableManualCompiledFunctions = true;
#else
  enableManualCompiledFunctions =
      !launch.DisableManualCompiledFunctions;
#endif
  if (genericTitle) {
    // Mass/true AOT, núcleos manuais e typed gameplay são PCs do code.bin do
    // SM3DL: em outro título cairiam no meio de funções quaisquer.
    enableMassAot = false;
    enableTrueAot = false;
    if (!titleProfile.ManualCompiledFunctions)
      enableManualCompiledFunctions = false;
  }
  trueAotEntries = Sm3dlNativeGame::Sm3dlTrueAotBlockEntryPoints();
  compiledFunctionEntries =
      Sm3dlNativeGame::Sm3dlCompiledFunctionEntryPoints(
          enableWholeAot,
          enableCompiledFunctions && enableManualCompiledFunctions);
  typedGameplayEntries =
      Sm3dlNativeGame::Sm3dlTypedGameplayEntryPoints();
  if (enableMassAot) {
    const auto massAotEntries = Sm3dlNativeGame::Sm3dlMassAotBlockEntryPoints();
    nativeCandidateEntries.insert(nativeCandidateEntries.end(),
                                  massAotEntries.begin(), massAotEntries.end());
    Sm3dlNativeGame::ResetSm3dlMassAotStats();
  }
  if (enableCompiledFunctions && !genericTitle) {
    nativeCandidateEntries.insert(nativeCandidateEntries.end(),
                                  typedGameplayEntries.begin(),
                                  typedGameplayEntries.end());
  }
  if (enableCompiledFunctions) {
    nativeCandidateEntries.insert(nativeCandidateEntries.end(),
                                  compiledFunctionEntries.begin(),
                                  compiledFunctionEntries.end());
    Sm3dlNativeGame::ResetSm3dlTypedGameplayStats();
    Sm3dlNativeGame::ResetSm3dlCompiledFunctionStats();
    Sm3dlNativeGame::SetSm3dlCompiledFunctionProfilingEnabled(
        launch.ProfileA32Runtime);
  }
  if (enableTrueAot) {
    nativeCandidateEntries.insert(nativeCandidateEntries.end(),
                                  trueAotEntries.begin(), trueAotEntries.end());
    Sm3dlNativeGame::ResetSm3dlTrueAotBlockStats();
  }
#if !defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  wholeAotObservableExitBlocks.push_back(
      Sm3dlNativeGame::kSm3dlMeshCommandPacketSubmitEntry);
  wholeAotObservableExitBlocks.insert(
      wholeAotObservableExitBlocks.end(), picaCompositionHooks.begin(),
      picaCompositionHooks.end());
#endif
#if !defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  if (enableCompiledFunctions && !launch.DisableTypedGameplay) {
    wholeAotObservableExitBlocks.insert(
        wholeAotObservableExitBlocks.end(),
        typedGameplayObservableExitHooks.begin(),
        typedGameplayObservableExitHooks.end());
  }
#endif
  // Sorted TopScreen entries the product hook owns (product builds only).
  std::vector<uint32_t> productTopScreenBlocks;
  if (launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen) {
    topScreenSourcePortBlocks = {
        kPauseTouchButtonsDrawCall,       kPauseTouchButtonsTouchBranch,
        kPauseTouchButtonsHeldDownQuery,
        kPauseLowerScreenBlock,           kPauseUiNativeUpdateCall,
        kPauseProjectionPrepareCall,
        kPauseAlternateViewportDrawCall,  kPauseConditionalDrawCall,
        kPauseRoutedCommandCallA,         kPauseRoutedCommandCallB,
        kPauseOverlayViewportDrawCall,    kPauseAlternateRendererUpdateCall,
        kPauseSceneSevenDrawCall,         kPauseSceneViewportDrawCall,
        kPauseSceneFiveDrawCall,          kPauseUiDrawReturn,
        Sm3dlNativeGame::kTopScreenSystemPageBoundary,
        kPauseTouchCoordinateUpdateCall,  kPauseRendererVisibilityCall,
        kPauseControllerDrawCall,         kTopScreenCameraNormal1Scalar,
        kTopScreenCameraFovScalar,
        kTopScreenCameraUpdateEntry,      kTopScreenCameraUpdatePatchSite,
        kTopScreenTitleLogoFadeHoldPrefix,
        Sm3dlNativeGame::kTopScreenPageProjectionUploadCall,
        Sm3dlNativeGame::kTopScreenItemsPageDrawCall,
        Sm3dlNativeGame::kTopScreenItemsCursorDrawCallA,
        Sm3dlNativeGame::kTopScreenItemsCursorDrawCallB};
    for (const auto &contract :
         Sm3dlNativeGame::TopScreenVerifiedControlFlowContracts()) {
      topScreenSourcePortBlocks.push_back(contract.Entry);
    }
    for (const auto &contract :
         Sm3dlNativeGame::TopScreenVerifiedFloatLoadContracts()) {
      topScreenSourcePortBlocks.push_back(contract.Entry);
    }
    const auto mapIconSites =
        Sm3dlNativeGame::TopScreenDungeonMapIconCoordinateSites();
    topScreenSourcePortBlocks.insert(topScreenSourcePortBlocks.end(),
                                    mapIconSites.begin(), mapIconSites.end());
    const auto itemEntries = Sm3dlNativeGame::TopScreenItemDispatchEntries();
    topScreenSourcePortBlocks.insert(topScreenSourcePortBlocks.end(),
                                    itemEntries.begin(), itemEntries.end());
    topScreenSourcePortBlocks.push_back(kTopScreenGameplayCompositionPrefix);
    topScreenSourcePortBlocks.push_back(Sm3dlNativeGame::kTopScreenInputUpdateBoundary);
    // These source ports are reached from inside large AOT regions. Make
    // their native entries observable so execution returns to the dispatcher
    // before applying the typed replacement. Keep this list sorted because
    // the whole-AOT block-entry callback uses binary_search.
    const std::array topScreenObservableExitBlocks{
        kTopScreenCameraNormal1Scalar,
        kTopScreenCameraUpdateEntry,
        kTopScreenGameplayCompositionPrefix,
        kTopScreenTitleLogoFadeHoldPrefix,
    };
#if !defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
    wholeAotObservableExitBlocks.insert(
        wholeAotObservableExitBlocks.end(),
        topScreenObservableExitBlocks.begin(),
        topScreenObservableExitBlocks.end());
#else
    // The product runs the same TopScreen source port as developer builds:
    // every block is an observable exit of the whole-AOT graph, because the
    // product keeps whole-AOT execution through pause routes.
    wholeAotObservableExitBlocks.insert(wholeAotObservableExitBlocks.end(),
                                       topScreenObservableExitBlocks.begin(),
                                       topScreenObservableExitBlocks.end());
    wholeAotObservableExitBlocks.insert(wholeAotObservableExitBlocks.end(),
                                       topScreenSourcePortBlocks.begin(),
                                       topScreenSourcePortBlocks.end());
    productTopScreenBlocks = topScreenSourcePortBlocks;
    productTopScreenBlocks.push_back(kPauseRendererVisibilityNativeDraw);
    productTopScreenBlocks.insert(productTopScreenBlocks.end(), itemEntries.begin(),
                                  itemEntries.end());
    std::sort(productTopScreenBlocks.begin(), productTopScreenBlocks.end());
    // The whole-AOT graph reports only its block starts: a hook or resume pc
    // that is not an entry of the title module would silently never run.
    // tools/sm3dl/native_a32_runtime/whole_aot_observed_sites.json makes the
    // generator start a block at each of them.
    {
      std::vector<uint32_t> required = productTopScreenBlocks;
      for (const auto &contract :
           Sm3dlNativeGame::TopScreenVerifiedControlFlowContracts())
        required.push_back(contract.Target);
      for (const auto &contract :
           Sm3dlNativeGame::TopScreenVerifiedFloatLoadContracts())
        required.push_back(contract.Entry + 4U);
      for (const auto pc : mapIconSites)
        required.push_back(pc + 4U);
      required.push_back(kTopScreenCameraFovScalar + 4U);
      const auto entries = Sm3dlNativeGame::Sm3dlWholeAotEntryPoints();
      std::vector<uint32_t> sortedEntries(entries.begin(), entries.end());
      std::sort(sortedEntries.begin(), sortedEntries.end());
      std::string missing;
      for (const uint32_t pc : required) {
        if (!std::binary_search(sortedEntries.begin(), sortedEntries.end(), pc)) {
          char text[16];
          std::snprintf(text, sizeof(text), " 0x%08X", pc);
          missing += text;
        }
      }
      if (!missing.empty())
        throw std::runtime_error(
            "the title module does not start a block at the TopScreen sites" + missing +
            "; rebuild it with whole_aot_observed_sites.json");
    }
#endif
    wholeAotObservableExitBlocks.push_back(Sm3dlNativeGame::kTopScreenInputUpdateBoundary);
    wholeAotObservableExitBlocks.push_back(kPauseRendererVisibilityNativeDraw);
    wholeAotObservableExitBlocks.insert(wholeAotObservableExitBlocks.end(),
                                       itemEntries.begin(), itemEntries.end());
    nativeCandidateEntries.insert(nativeCandidateEntries.end(),
                                  topScreenSourcePortBlocks.begin(),
                                  topScreenSourcePortBlocks.end());
  }
  if (genericTitle) {
    // Só os ganchos da fronteira de quadro do perfil (o do GSP não pede
    // nenhum): todos os outros são PCs do SM3DL (projeção, PlayState,
    // composição PICA, UI, typed gameplay, diagnósticos).
    blockEntryHooks.assign(frameBoundaryHooks.begin(), frameBoundaryHooks.end());
    // Frame interpolation: this title's view matrix is in c90-c92.
    Sm3dlNativeGame::SetSm3dlPicaVisualNw4cViewMatrixUniforms(true);
    std::sort(blockEntryHooks.begin(), blockEntryHooks.end());
    picaCompositionHooks = {};
    typedGameplayObservableExitHooks = {};
    wholeAotObservableExitBlocks.clear();
  }
  std::sort(wholeAotObservableExitBlocks.begin(),
            wholeAotObservableExitBlocks.end());
  wholeAotObservableExitBlocks.erase(
      std::unique(wholeAotObservableExitBlocks.begin(),
                  wholeAotObservableExitBlocks.end()),
      wholeAotObservableExitBlocks.end());
  // Título genérico: rotinas da biblioteca do RVCT que a descoberta deixa de
  // fora (CFG aberto pelo helper __fpl com literal depois do BL) rodam
  // nativas, achadas pelos bytes no segmento executável.
  std::vector<Sm3dlNativeGame::CtrLibraryNativeEntry> libraryNatives;
  if (genericTitle) {
    std::ifstream codeBin(manifest->CodeBinPath, std::ios::binary);
    for (const auto &segment : manifest->Segments) {
      if (!segment.Executable || segment.FileSize == 0U || !codeBin)
        continue;
      std::vector<uint8_t> bytes(segment.FileSize);
      codeBin.clear();
      codeBin.seekg(static_cast<std::streamoff>(segment.FileOffset));
      if (!codeBin.read(reinterpret_cast<char *>(bytes.data()),
                        static_cast<std::streamsize>(bytes.size())))
        continue;
      Sm3dlNativeGame::FindCtrLibraryNatives(segment.Address, bytes,
                                            libraryNatives);
    }
    for (const auto &entry : libraryNatives) {
      std::fprintf(stderr, "SM3DL_LIBRARY_NATIVE pc=0x%08X %s\n", entry.Pc,
                   entry.Kind == Sm3dlNativeGame::CtrLibraryNative::AeabiF2ulz
                       ? "__aeabi_f2ulz"
                       : "?");
      nativeCandidateEntries.push_back(entry.Pc);
    }
  }
  std::sort(nativeCandidateEntries.begin(), nativeCandidateEntries.end());
  nativeCandidateEntries.erase(
      std::unique(nativeCandidateEntries.begin(), nativeCandidateEntries.end()),
      nativeCandidateEntries.end());
  Sm3dlNativeGame::ConfigureSm3dlNativeA32Candidates(
      nativeCandidateEntries);
  auto &process = processStorage.emplace(
      Sm3dlNativeGame::Sm3dlNativeA32Registry(), hostServices);
  widescreenProjection.TraceMemory = &process.Memory();
  widescreenProjection.ActorVisibility.HostMemory = &process.Memory();
  process.Memory().EnableWriteTraceFingerprint(
      widescreenProjection.TraceA32Blocks);
  auto &uiLifecycleBridge = uiLifecycleBridgeStorage.emplace(
      process.Memory());
  uiLifecycleBridge.SetTopScreenConfig(activeTopScreenConfig);
  uiLifecycleBridge.SetVersionChoiceRevealRequired(
      launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen);
  widescreenProjection.UiLifecycleBridge = &uiLifecycleBridge;
  widescreenProjection.PicaCompositionDomain = &picaCompositionDomain;
  widescreenProjection.PicaCompositionTracker = &picaCompositionTracker;
  widescreenProjection.TopScreenUiProfile =
      launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen;
  widescreenProjection.TopScreenConfig = activeTopScreenConfig;
  const bool blockEntryForAll =
      launch.ProfileA32Blocks || widescreenProjection.TraceA32Blocks;
  if (guestProfiler.Active()) {
    // O perfil vê todos os blocos e repassa à política só os ganchos dela.
    guestProfiler.Chain(&ApplyNativeWidescreenProjectionPolicy,
                        &widescreenProjection, blockEntryHooks,
                        blockEntryForAll);
  }
  nativeBlockEntryPcs =
      blockEntryForAll || guestProfiler.Active()
          ? std::span<const uint32_t>{}
          : std::span<const uint32_t>{blockEntryHooks};
  nativeCandidateDispatch = NativeCandidateDispatchState{
      guestProfiler.Active() ? &Sm3dlNativeGame::GuestBlockProfiler::OnBlockEntry
                             : &ApplyNativeWidescreenProjectionPolicy,
      guestProfiler.Active() ? static_cast<void *>(&guestProfiler)
                             : static_cast<void *>(&widescreenProjection),
      nativeBlockEntryPcs,
      Sm3dlNativeGame::BuildSm3dlMassAotPcFilter(nativeBlockEntryPcs,
                                                 nativeBlockEntryPcs.empty()),
      Sm3dlNativeGame::BuildSm3dlMassAotPcFilter(
          wholeAotObservableExitBlocks, false),
      &process.Memory(),
      {static_cast<float>(frameRateContract.NativeUpdateRate),
       &frameRatePolicy.GameplayClock().Context()},
      enableCompiledFunctions && !launch.DisableTypedGameplay && !genericTitle,
      enableMassAot,
      enableCompiledFunctions,
      enableWholeAot,
      enableManualCompiledFunctions,
      enableTrueAot,
      launch.ProfileA32Runtime,
  };
  // Lista de ganchos vazia quer dizer "avise em todo bloco" para o whole-AOT
  // (Sm3dlAotShouldNotifyBlock) e para o processo. O título genérico não tem
  // gancho nenhum (fronteira pelo GSP): sem callback, senão cada bloco
  // passaria pela política de projeção do SM3DL e pelo caminho lento de
  // entrada de bloco (o Mario não saía do boot: 1 VBlank em 60 s).
  genericTitleWithoutHooks = genericTitle && blockEntryHooks.empty() &&
                             !blockEntryForAll && !guestProfiler.Active();
  if (genericTitleWithoutHooks) {
    nativeCandidateDispatch.BlockEntry = nullptr;
    nativeCandidateDispatch.BlockEntryUser = nullptr;
  }
#if defined(SM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS)
  if (!genericTitleWithoutHooks) {
    throw std::runtime_error(
        "this build's generated code does not test for block-entry hooks "
        "(SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=OFF) and this run needs them "
        "(a title with hooks, the guest profiler or a block trace)");
  }
#endif
  nativeCandidateDispatch.LibraryNatives = std::move(libraryNatives);
  nativeCandidateDispatch.TopScreenUiProfile =
      launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen;
  // After the rebuild above, which would discard an earlier assignment.
  nativeCandidateDispatch.ProductTopScreenBlocks = std::move(productTopScreenBlocks);
  if (nativeCandidateDispatch.TopScreenUiProfile) {
    // Depuração: força o Game Over depois de N segundos de jogo (o texto do
    // arquivo é N; vazio = 10). Sem o arquivo/variável, nada muda.
#if defined(__SWITCH__)
    std::ifstream debugGameOver("sdmc:/switch/sm3dl/config/debug_force_game_over");
    if (debugGameOver) {
      std::string text;
      std::getline(debugGameOver, text);
      nativeCandidateDispatch.TopScreenDebugGameOver.RequiredCalls =
          Sm3dlNativeGame::ParseTopScreenDebugGameOverCalls(text);
    }
#else
    if (const char *text = std::getenv("SM3DL_DEBUG_FORCE_GAME_OVER"))
      nativeCandidateDispatch.TopScreenDebugGameOver.RequiredCalls =
          Sm3dlNativeGame::ParseTopScreenDebugGameOverCalls(text);
#endif
  }
  widescreenProjection.TopScreenInput =
      &nativeCandidateDispatch.TopScreenInput;
  widescreenProjection.TopScreenInputClock =
      &nativeCandidateDispatch.TopScreenInputClock;
  widescreenProjection.ObservedExitPc = &nativeCandidateDispatch.ObservedExitPc;
  nativeCandidateDispatch.TopScreenPausePageRedrawActive =
      &widescreenProjection.TopScreenPausePageRedrawActive;
  widescreenProjection.TopScreenItems = &nativeCandidateDispatch.TopScreenItems;
  // After the dispatch state is rebuilt: an earlier pointer would name the
  // free camera that assignment destroyed.
  widescreenProjection.DevFreeCamera = nativeCandidateDispatch.DevFreeCamera.get();
  nativeCandidateDispatch.TopScreenItems.TraceEnabled = launch.ExtendedDiagnostics;
  nativeCandidateDispatch.UiLifecycleBridge = &uiLifecycleBridge;
  nativeCandidateDispatch.PicaCompositionDomain = &picaCompositionDomain;
  nativeCandidateDispatch.TopScreenPauseProjection =
      &uiLifecycleBridge.TopScreenPauseProjection();
  nativeCandidateDispatch.TopScreenConfig = &activeTopScreenConfig;
  Sm3dlNativeGame::ApplyTopScreenFreeCameraConfig(
      nativeCandidateDispatch.TopScreenCamera.Camera, activeTopScreenConfig);
  appliedTopScreenConfigRevision =
      topScreenConfigRuntime->Snapshot().Revision;
  widescreenProjection.TopScreenPauseTargetRoute =
      &nativeCandidateDispatch.TopScreenPauseRoute;
  widescreenProjection.TopScreenTouchCoordinateRoute =
      &nativeCandidateDispatch.TopScreenTouchCoordinateRoute;
  widescreenProjection.WholeAotObservableExitPcs =
      wholeAotObservableExitBlocks;
  process.SetTimingEnabled(launch.ProfileA32Runtime);
  // Guest time per guest thread in logs/perf.txt (config/gpu_timing or
  // config/thread_timing): which thread the audio chain runs on and its cost.
  process.SetThreadTimingEnabled(
      std::ifstream("sdmc:/switch/sm3dl/config/gpu_timing").good() ||
      std::ifstream("sdmc:/switch/sm3dl/config/thread_timing").good());
#if !defined(SM3DL_WHOLE_AOT_PRODUCT_MODE)
  // Native candidates are experimental reconstruction aids.  The product
  // executes the audited whole-AOT graph and never substitutes source-native
  // or typed gameplay implementations for guest functions.
  if (!nativeCandidateEntries.empty()) {
    process.SetNativeBlockCallback(&ExecuteNativeCandidate,
                                   &nativeCandidateDispatch);
  }
#else
  if (nativeCandidateDispatch.TopScreenUiProfile) {
    process.SetNativeBlockCallback(&ExecuteProductTopScreenHook,
                                   &nativeCandidateDispatch);
  }
#endif
  if (!Sm3dlNativeGame::MountNativeA32ProcessImage(
          process, *manifest, std::filesystem::path{}, &error)) {
    throw std::runtime_error(error);
  }
#if defined(__SWITCH__)
  WriteSwitchBootStage("process_image_mounted");
#endif

  picaMemoryRegions = BuildPicaMemoryRegions(*manifest);
  const auto &picaMemoryView = picaMemoryViewStorage.emplace(
      process.Memory(), picaMemoryRegions);
  if (topScreenTextureOverridePackPointer != nullptr) {
    topScreenTextureOverrideRuntime.emplace(topScreenTextureOverridePack,
                                            picaMemoryView);
    widescreenProjection.TopScreenTextureOverrides =
        &*topScreenTextureOverrideRuntime;
  }
  auto &submissionQueue = submissionQueueStorage.emplace(
      picaMemoryView, true);
  // Generated title code links its own checked memory helpers. Only a module
  // advertising the observer contract can preserve GPU/CPU byte ownership.
#if defined(SM3DL_NATIVE_DIRECT_AOT_PLUGIN)
  copyWritesObservable =
      Sm3dlNativeGame::Sm3dlWholeAotPluginObservesMemoryWrites();
#else
  copyWritesObservable = true;
#endif
  if (copyWritesObservable) {
    process.Memory().SetWriteObserver(
        [&](uint32_t address, size_t size) {
          if (!picaMemoryView.SynchronizeGuestWrite(process.Memory(), address, size))
            throw std::runtime_error("cannot make a guest write visible through its physical aliases");
          submissionQueue.NotifyGuestWrite(address, size);
        });
    submissionQueue.BindGuestWriteObservation(
        [&](uint32_t address, size_t size) {
          return process.Memory().ObserveWrites(address, size);
        });
  }
  copyWriteObserverLifetime.emplace(process.Memory());
  if (hdFontsLoaded) submissionQueue.SetTextureSnapshotTransform(
      [&](const Sm3dlNativeGame::Sm3dlPicaTextureState& texture,
          Sm3dlNativeGame::Sm3dlPicaResourceSnapshot& resource) {
        hdFonts.Resolve(picaMemoryView, texture, resource);
      });
  if (topScreenTextureOverrideRuntime.has_value()) {
    submissionQueue.SetTexturePayloadTransform(
        [&](const Sm3dlNativeGame::Sm3dlPicaTextureState &texture,
            std::span<std::uint8_t> payload) {
          topScreenTextureOverrideRuntime->Transform(texture, payload);
        });
  }
  submissionQueue.SetRuntimeProfilingEnabled(launch.ProfileA32Runtime);
  picaFrontend.SetPacketSink(&submissionQueue);
  // Single-screen presentation (ctr_single_screen.h), for the titles whose
  // profile asks for it (ctr_title_profile.h; not SM3DL, which has its own
  // TopScreen frontend). SM3DL_SINGLE_SCREEN=0 (desktop) or
  // config/single_screen_off (Switch) keeps the two-screen stream.
  {
    bool singleScreen = titleProfile.SingleScreen;
    bool singleScreenDebug = false;
    bool singleScreenDebugUpper = false;
    bool dropRightEye = true;
#if defined(__SWITCH__)
    if (std::ifstream("sdmc:/switch/sm3dl/config/single_screen_off")) singleScreen = false;
    singleScreenDebug = static_cast<bool>(std::ifstream("sdmc:/switch/sm3dl/config/single_screen_debug"));
    if (std::ifstream("sdmc:/switch/sm3dl/config/keep_right_eye")) dropRightEye = false;
#else
    if (const char* value = std::getenv("SM3DL_SINGLE_SCREEN")) singleScreen = singleScreen && value[0] != '0';
    if (const char* value = std::getenv("SM3DL_SINGLE_SCREEN_DEBUG")) {
      // 2: the report also lists the upper screen's 2D layer in every scene.
      singleScreenDebug = value[0] == '1' || value[0] == '2';
      singleScreenDebugUpper = value[0] == '2';
    }
    if (const char* value = std::getenv("SM3DL_KEEP_RIGHT_EYE")) dropRightEye = value[0] != '1';
#endif
    // Layout experiments: use one scene's layout whatever the lower screen
    // shows (menu, course, pause, map; ctr_single_screen_layout.h). The world
    // map is only reachable this way until it has a signature.
    std::string forcedSceneName;
#if defined(__SWITCH__)
    if (std::ifstream sceneFile("sdmc:/switch/sm3dl/config/single_screen_scene"); sceneFile) {
      sceneFile >> forcedSceneName;
    }
#else
    if (const char* value = std::getenv("SM3DL_SINGLE_SCREEN_SCENE")) forcedSceneName = value;
#endif
    if (singleScreen) {
      auto& composer = singleScreenComposerStorage.emplace(submissionQueue, picaMemoryView);
      composer.SetDebug(singleScreenDebug);
      composer.SetDebugUpperLayer(singleScreenDebugUpper);
      composer.SetDropRightEye(dropRightEye);
      if (Sm3dlNativeGame::CtrSingleScreenScene forcedScene{};
          Sm3dlNativeGame::ParseCtrSingleScreenScene(forcedSceneName, forcedScene)) {
        composer.SetForcedScene(forcedScene);
        std::fprintf(stderr, "SM3DL_SINGLE_SCREEN forced_scene=%s\n", forcedSceneName.c_str());
      }
      // Widescreen (OpenGL and deko3d; config/widescreen, on by default on
      // the console; SM3DL_GL_WIDESCREEN=1 on the desktop): the title's
      // 240x400 upper target is the one the renderer widens, and the
      // composer places every draw on it.
      // SM3DL_WIDESCREEN_COMPOSER=1: the composer's side alone, with any
      // renderer (measuring its cost on the game thread; the picture is
      // wrong where the renderer does not widen the target).
      const bool composerOnly = std::getenv("SM3DL_WIDESCREEN_COMPOSER") != nullptr;
      if (composerOnly) {
        composer.SetWidescreenFactor(16.0F / 15.0F);
      } else if (launch.Host.Renderer == "opengl" && Fast::Sm3dl::GlWidescreenEnabled()) {
#if defined(__SWITCH__)
        const float wideFactor = Fast::Sm3dl::GlWidescreenFactor(16U, 9U);
#else
        const float wideFactor = Fast::Sm3dl::GlWidescreenFactor(launch.Host.Width, launch.Host.Height);
#endif
        if (wideFactor > 1.0F) {
          Fast::Sm3dl::SetNativeTopScreenTargetWidth(240U);
          composer.SetWidescreenFactor(wideFactor);
          Sm3dlNativeGame::SetNativeA32SingleScreenPresentedWidth(400.0F * wideFactor);
        }
        std::fprintf(stderr, "SM3DL_WIDESCREEN factor=%.4f\n", static_cast<double>(wideFactor));
      }
      picaFrontend.SetPacketSink(&composer);
#if !defined(__SWITCH__)
      // Desktop diagnostics: SM3DL_3D_SLIDER=0..1 sets the 3D slider the
      // title reads.
      if (const char* slider = std::getenv("SM3DL_3D_SLIDER")) {
        Sm3dlNativeGame::SetNativeA32CtrHost3dSlider(std::strtof(slider, nullptr));
      }
#endif
      // A pointer on the upper image goes back to the lower screen through
      // the composer (PollNativeA32Input).
      singleScreenTouchMapper = [&composer](float upperX, float upperY) {
        return composer.MapTouch(upperX, upperY);
      };
      titleProfile.BottomScreenPictureInPicture = false;
      titleProfile.SubRectDisplayTransfers = false;
      std::fprintf(stderr, "SM3DL_SINGLE_SCREEN enabled=1 drop_right_eye=%d\n", dropRightEye ? 1 : 0);
    }
  }
  // CMDBUF_JUMP0/1: listas que chamam sub-rotinas por endereço físico (SM3DL).
  picaFrontend.SetCommandBufferReader(
      Sm3dlNativeGame::MakeSm3dlPicaCommandBufferReader(picaMemoryView));
  picaFrontend.SetCommandBufferViewReader(
      Sm3dlNativeGame::MakeSm3dlPicaCommandBufferViewReader(picaMemoryView));
  // Work off the game thread (config/offload_*, sm3dl_native_offload.h).
  offload = Sm3dlNativeGame::ReadNativeOffloadOptions();
  submissionQueue.SetLeanCapture(offload.Capture);
  {
    // Sub-rectangle transfers become GPU texture copies, which only the
    // Vulkan backend can pin; OpenGL/deko3d keep the CPU path (the bottom
    // screen then shows stale VRAM, which the single-screen layout never
    // presents). SM3DL_SUBRECT_TRANSFERS=0/1 overrides for experiments.
    bool subRectTransfers = titleProfile.SubRectDisplayTransfers &&
                            (launch.Host.Renderer == "vulkan" ||
                             launch.Host.Renderer == "nri");
    if (const char* overrideValue = std::getenv("SM3DL_SUBRECT_TRANSFERS"))
      subRectTransfers = overrideValue[0] == '1';
    submissionQueue.SetSubRectDisplayTransfers(subRectTransfers);
    bool gpuRawCopies = launch.Host.Renderer == "vulkan" ||
                        launch.Host.Renderer == "nri";
#if defined(__SWITCH__)
    if (std::ifstream rawCopiesConfig("sdmc:/switch/sm3dl/config/gpu_raw_copies");
        rawCopiesConfig) {
      std::string text;
      std::getline(rawCopiesConfig, text);
      gpuRawCopies = Fast::PicaRawCopy::ParseGpuRawCopiesConfig(text);
    }
#endif
    if (const char* overrideValue = std::getenv("SM3DL_GPU_RAW_COPIES"))
      gpuRawCopies = Fast::PicaRawCopy::ParseGpuRawCopiesConfig(overrideValue);
    submissionQueue.SetGpuRawTextureCopies(gpuRawCopies);
  }
  picaFrontend.SetInPlaceDrawPackets(offload.Capture);
  picaPresentationScheduler.SetMoveFreeFinish(offload.Plan);
  {
    // GX requests off the game thread. Switch: config/gx_worker (a file;
    // "0" inside turns it off). Desktop: SM3DL_GX_WORKER=1. Not with the
    // diagnostics that read the frontend or the queue between requests.
    bool gxWorkerRequested = false;
#if defined(__SWITCH__)
    {
      std::ifstream gxWorkerConfig("sdmc:/switch/sm3dl/config/gx_worker");
      if (gxWorkerConfig) {
        std::string text;
        std::getline(gxWorkerConfig, text);
        gxWorkerRequested = Sm3dlNativeGame::ParseOffloadSwitch(text);
      }
    }
#else
    if (const char* value = std::getenv("SM3DL_GX_WORKER")) {
      gxWorkerRequested = Sm3dlNativeGame::ParseOffloadSwitch(value) && value[0] != '\0';
    }
#endif
    const bool gxWorkerEnabled =
        gxWorkerRequested && !launch.ExtendedDiagnostics &&
        launch.PicaSemanticTracePath.empty() && !launch.ProfileA32Runtime;
    gxWorkerStorage->SetEnabled(gxWorkerEnabled);
    std::fprintf(stderr, "SM3DL_GX_WORKER enabled=%d requested=%d\n",
                 gxWorkerEnabled ? 1 : 0, gxWorkerRequested ? 1 : 0);
  }
  {
    // Load boost (sm3dl_native_load_boost.h). Switch: on, 11 ms per refresh;
    // config/load_boost_ms holds another number of milliseconds ("0" = off).
    // Desktop: off unless SM3DL_LOAD_BOOST_MS is set, because it makes
    // the length of a load depend on the host's speed and input timelines
    // count frames.
    double loadBoostMilliseconds = 0.0;
#if defined(__SWITCH__)
    loadBoostMilliseconds = Sm3dlNativeGame::NativeLoadBoost::kDefaultBudgetMilliseconds;
    {
      std::ifstream loadBoostConfig("sdmc:/switch/sm3dl/config/load_boost_ms");
      if (loadBoostConfig) {
        std::string text;
        std::getline(loadBoostConfig, text);
        loadBoostMilliseconds = Sm3dlNativeGame::ParseLoadBoostMilliseconds(text, loadBoostMilliseconds);
      }
    }
#else
    if (const char* value = std::getenv("SM3DL_LOAD_BOOST_MS")) {
      loadBoostMilliseconds = Sm3dlNativeGame::ParseLoadBoostMilliseconds(
          value, Sm3dlNativeGame::NativeLoadBoost::kDefaultBudgetMilliseconds);
    }
#endif
    loadBoost.SetBudgetMilliseconds(loadBoostMilliseconds);
    {
      // Optional smaller load-boost cap on refreshes that submitted native
      // draws (for example while saving on the world map). Unset by default
      // (uses load_boost_ms).
      double drawBudgetMilliseconds = -1.0;
#if defined(__SWITCH__)
      std::ifstream drawBoostConfig("sdmc:/switch/sm3dl/config/load_boost_draw_ms");
      if (drawBoostConfig) {
        std::string text;
        std::getline(drawBoostConfig, text);
        drawBudgetMilliseconds = Sm3dlNativeGame::ParseLoadBoostMilliseconds(text, -1.0);
      }
#else
      if (const char* value = std::getenv("SM3DL_LOAD_BOOST_DRAW_MS")) {
        drawBudgetMilliseconds = Sm3dlNativeGame::ParseLoadBoostMilliseconds(value, -1.0);
      }
#endif
      if (drawBudgetMilliseconds >= 0.0) {
        loadBoost.SetDrawBudgetMilliseconds(drawBudgetMilliseconds);
      }
    }
#if defined(__SWITCH__)
    {
      // config/cpu_boost_load (a file; "0" inside turns it off): the
      // system's fast-load mode during loads. Opt-in: it cannot be tried in
      // an emulator, and it lowers the GPU clock while it is on.
      bool cpuBoostLoad = false;
      std::ifstream cpuBoostConfig("sdmc:/switch/sm3dl/config/cpu_boost_load");
      if (cpuBoostConfig) {
        std::string text;
        std::getline(cpuBoostConfig, text);
        cpuBoostLoad = text.empty() || text[0] != '0';
      }
      loadCpuBoost.SetEnabled(cpuBoostLoad && loadBoost.Enabled());
      std::fprintf(stderr, "SM3DL_CPU_BOOST_LOAD enabled=%d\n", loadCpuBoost.Enabled() ? 1 : 0);
    }
#endif
    std::fprintf(stderr, "SM3DL_LOAD_BOOST budget_ms=%.0f draw_ms=%.0f\n",
                 loadBoost.BudgetSeconds() * 1000.0,
                 loadBoost.DrawBudgetSeconds() * 1000.0);
  }
#if defined(__SWITCH__)
  if (offload.Perf) {
    perfWriter.emplace("sdmc:/switch/sm3dl/logs/perf.txt");
    // One open of the file per second at most (a line per late picture came to 9 opens a second on the console).
    hitchWriter.emplace("sdmc:/switch/sm3dl/logs/hitches.txt", 256U, 1000U);
    (void)hitchWriter->Push("session_start\n");
  }
#endif

  hostArgs = launch.Host;
  hostArgs.AudioSampleRate = Sm3dlNativeGame::NativeA32DspHle::NativeSampleRate;
  hostArgs.AudioSampleLength =
      Sm3dlNativeGame::NativeA32DspHle::SamplesPerFrame;
#if defined(__SWITCH__)
  hostArgs.AudioSampleRate = ReadSwitchAudioSampleRate();
  hostArgs.AudioSampleLength = ReadSwitchAudioDeviceFrames();
#endif
  hostArgs.AudioDesiredBuffered = std::max<int32_t>(
      hostArgs.AudioDesiredBuffered,
      static_cast<int32_t>((static_cast<uint64_t>(hostArgs.AudioSampleRate) *
                                kMinimumHostAudioPrebufferMilliseconds +
                            999U) /
                           1000U));
#if defined(__SWITCH__)
  // ~125 ms of queued audio: the console crackled whenever a frame ran long.
  hostArgs.AudioDesiredBuffered = std::max<int32_t>(hostArgs.AudioDesiredBuffered, 4096);
  {
    // A/B switch for the hand-written guest functions (no rebuild needed).
    std::error_code overridesError;
    if (std::filesystem::exists("sdmc:/switch/sm3dl/config/no_guest_overrides", overridesError)) {
      Sm3dlNativeGame::SetSm3dlGuestOverridesEnabled(false);
    }
  }
#endif
  // The user's profiles beside the configuration; the release's defaults in
  // the runtime resources.
  sceneEnvironment = std::make_shared<Sm3dlNativeGame::SceneEnvironmentRuntime>(
      std::filesystem::path(launch.Host.ConfigurationPath).parent_path() / "environments",
      [](const Fast::Renderer3ds::PicaEnvironmentLighting& environment) {
        Fast::Sm3dl::GraphicsSettingsRuntime::Instance().PublishSceneEnvironment(environment);
      },
      launch.Host.ResourceRoot.empty() ? std::filesystem::path{}
                                       : std::filesystem::path(launch.Host.ResourceRoot) / "environments");
  // F1 order: the scene lights join Lighting > Lights & Shadows; then
  // Controls, HUD and Game (Save states, Language) after the graphics tabs.
  applicationSettingsTabs.push_back(Sm3dlNativeGame::CreateSceneEnvironmentPanel(sceneEnvironment));
#if defined(SM3DL_DEVELOPER_TOOLS)
  if (const char *tour = std::getenv("SM3DL_DEV_FREECAM_TOUR"); tour != nullptr && *tour != '\0') {
    std::string text = tour;
    size_t start = 0;
    while (start < text.size()) {
      const size_t end = std::min(text.find(';', start), text.size());
      DevFreeCameraTourPose pose;
      std::string entry = text.substr(start, end - start);
      if (!entry.empty() && entry.front() == '@') {
        pose.Absolute = true;
        entry.erase(0, 1);
      }
      if (std::sscanf(entry.c_str(), "%f,%f,%f,%f,%f", &pose.Forward, &pose.Right, &pose.Up, &pose.Yaw,
                      &pose.Pitch) == 5)
        devTourPoses.push_back(pose);
      start = end + 1;
    }
    const char *out = std::getenv("SM3DL_DEV_FREECAM_TOUR_OUT");
    devTourDirectory = out != nullptr ? std::filesystem::path(out) : std::filesystem::current_path();
    std::filesystem::create_directories(devTourDirectory);
    // A boot warp point is noticed when it is requested (UpdateDevFreeCameraTour).
    devTourAfterWarp = std::getenv("SM3DL_DEV_WARP") != nullptr;
    std::fprintf(stderr, "SM3DL_DEV_FREECAM_TOUR poses=%zu out=%s\n", devTourPoses.size(),
                 devTourDirectory.string().c_str());
  }
  if (const char *lab = std::getenv("SM3DL_DEV_LAB"); lab != nullptr && *lab != '\0') {
    devLab = std::make_unique<Sm3dlNativeGame::DevLabChannel>(lab);
    std::fprintf(stderr, "SM3DL_DEV_LAB %s\n", lab);
  }
#if defined(__SWITCH__)
  // No environment on the console/emulator: config/dev_lab turns the channel
  // on in sdmc:/switch/sm3dl/lab (warps in one session, e.g. a shader sweep).
  else {
    std::error_code devLabError;
    if (std::filesystem::exists("sdmc:/switch/sm3dl/config/dev_lab", devLabError) && !devLabError) {
      devLab = std::make_unique<Sm3dlNativeGame::DevLabChannel>("sdmc:/switch/sm3dl/lab");
    }
  }
#endif
  if (const char *emitters = std::getenv("SM3DL_DEV_EMITTERS"); emitters != nullptr && *emitters != '\0') {
    devEmitterLog = std::make_unique<Sm3dlNativeGame::NativeEmitterInventoryLog>(emitters);
    std::fprintf(stderr, "SM3DL_DEV_EMITTERS %s\n", emitters);
  }
  // Agents edit scene profiles on disk while the game runs.
  if (const char *reload = std::getenv("SM3DL_ENVIRONMENT_HOT_RELOAD"); reload != nullptr && *reload != '0') {
    sceneEnvironment->SetHotReload(true);
    std::fprintf(stderr, "SM3DL_ENVIRONMENT_HOT_RELOAD enabled\n");
  }
#endif
  applicationSettingsTabs.push_back(
      Sm3dlNativeGame::CreateNativeControlsSettingsPanel(
          controlConfigRuntime,
          launch.UiProfile ==
                  Sm3dlNativeGame::Sm3dlUiProfile::TopScreen
              ? topScreenConfigRuntime
              : nullptr));
  if (launch.UiProfile ==
      Sm3dlNativeGame::Sm3dlUiProfile::TopScreen) {
    applicationSettingsTabs.push_back(
        Sm3dlNativeGame::CreateTopScreenSettingsPanel(
            topScreenConfigRuntime));
  }
  applicationSettingsTabs.push_back(
      Sm3dlNativeGame::CreateSavestatePanel(savestateLibrary));
  applicationSettingsTabs.push_back(Sm3dlNativeGame::CreateGameLanguagePanel(languageSettings));
#if defined(__SWITCH__)
  applicationSettingsTabs.push_back(
      Sm3dlNativeGame::CreateVideoSettingsPanel("sdmc:/switch/sm3dl/config"));
#endif
#if defined(SM3DL_DEVELOPER_TOOLS)
  devWarp = std::make_shared<Sm3dlNativeGame::DevWarpRuntime>(
      std::filesystem::path(launch.Host.ConfigurationPath).parent_path() / "developer-tools.json");
#if defined(__SWITCH__)
  {
    // The input bench (sm3dl_input_bench.h): replay wins over record.
    using Bench = Sm3dlNativeGame::InputBench;
    std::error_code ignored;
    const std::filesystem::path root = "sdmc:/switch/sm3dl";
    if (std::filesystem::exists(root / "config" / "bench_replay", ignored)) {
      try {
        inputBench = Bench(Bench::Mode::Replay,
                           Sm3dlNativeGame::NativeA32InputTimeline::LoadFile(root / "bench" / "input.json"));
      } catch (const std::exception &exception) {
        std::ofstream(root / "logs" / "bench_status.txt", std::ios::trunc)
            << "failed " << exception.what() << '\n';
      }
    } else if (std::filesystem::exists(root / "config" / "bench_record", ignored)) {
      inputBench = Bench(Bench::Mode::Record);
    }
  }
#endif
  applicationSettingsTabs.push_back(
      Sm3dlNativeGame::CreateDevToolsPanel(devWarp, nativeCandidateDispatch.DevFreeCamera,
                                           languageSettings->BootLanguage()));
  // Scripted check of the Better list without the menu:
  // SM3DL_DEV_WARP=<scene>:<entrance>:<child|adult>:<day|night> (list
  // indices), requested when gameplay first starts.
  // SM3DL_DEV_FREECAM=<x>,<y>,<z>,<yaw>,<pitch>: the free camera at a fixed
  // pose from the start (degrees; yaw 0 faces +Z, pitch positive up).
  if (const char *pose = std::getenv("SM3DL_DEV_FREECAM")) {
    std::array<float, 3> eye{};
    float yaw = 0.0F, pitch = 0.0F;
    if (std::sscanf(pose, "%f,%f,%f,%f,%f", &eye[0], &eye[1], &eye[2], &yaw, &pitch) != 5)
      throw std::runtime_error("SM3DL_DEV_FREECAM must be <x>,<y>,<z>,<yaw>,<pitch>");
    nativeCandidateDispatch.DevFreeCamera->SetPose(eye, yaw, pitch);
    std::fprintf(stderr, "SM3DL_DEV_FREECAM pose=%.1f,%.1f,%.1f yaw=%.1f pitch=%.1f\n", eye[0], eye[1], eye[2], yaw, pitch);
  }
  if (const char *script = std::getenv("SM3DL_DEV_WARP")) {
    int scene = -1, entrance = -1;
    char age[8]{}, time[8]{};
    const auto scenes = Sm3dlNativeGame::DevWarpBetterScenes();
    if (std::sscanf(script, "%d:%d:%7[a-z]:%7[a-z]", &scene, &entrance, age, time) != 4 || scene < 0 ||
        scene >= static_cast<int>(scenes.size()) || entrance < 0 ||
        entrance >= static_cast<int>(scenes[static_cast<size_t>(scene)].Count)) {
      throw std::runtime_error("SM3DL_DEV_WARP must be <scene>:<entrance>:<child|adult>:<day|night>");
    }
    devWarp->WarpTo(Sm3dlNativeGame::DevWarpBetterEntrances()[scenes[static_cast<size_t>(scene)].First +
                                                               static_cast<size_t>(entrance)],
                    std::string_view(age) == "adult" ? Sm3dlNativeGame::DevWarpAge::Adult
                                                     : Sm3dlNativeGame::DevWarpAge::Child,
                    std::string_view(time) == "night");
  }
#endif
  Fast::Sm3dl::InstallGraphicsSettingsPanelTabs(
      std::move(applicationSettingsTabs));
  InitContextForDemo(hostArgs);
#if defined(__SWITCH__)
  WriteSwitchBootStage("host_context_initialized");
#endif
#if defined(SM3DL_WHOLE_AOT_PRODUCT_MODE) && defined(_WIN32)
  std::string crashDiagnosticsError;
  if (!Sm3dlNativeGame::InstallWholeAotCrashDiagnostics(
          saveDataDirectory / "crashes", &crashDiagnosticsError)) {
    throw std::runtime_error("whole-AOT crash diagnostics failed: " +
                             crashDiagnosticsError);
  }
#endif
  windowPointer = &GetActiveFast3dWindowForDemo();
  auto &window = *windowPointer;
  // Interactive presentation is paced by NativeRealtimeRefreshPacer, not by a
  // second software limiter in SDL. Bounded probes retain their existing policy.
  if (hostArgs.ThroughputBenchmark || hostArgs.FrameLimit == 0U) {
    window.SetTargetFps(0);
  }
  apiPointer = &GetActiveRenderingApiForDemo(window);
  auto &api = *apiPointer;
  programPreparation =
      dynamic_cast<Fast::Renderer3ds::PicaProgramPreparationBackend *>(&api);
  alwaysAvailablePrograms =
      programPreparation != nullptr &&
      programPreparation->UsesAlwaysAvailablePrograms();
  if (programPreparation != nullptr)
    programPreparation->RegisterTitlePassPrograms(
        Sm3dlNativeGame::NativePicaTitlePassPrograms());
  if (programPreparation != nullptr &&
      (launch.PicaParametricTev || alwaysAvailablePrograms)) {
    programPreparation->PrepareNativePicaPrograms(
        Sm3dlNativeGame::NativePicaVertexProgramFamily());
  }
  // Initial preparation: from here until the renderer's startup work is ready
  // and the first frames run within budget, the window shows its progress.
  auto &preparationScreen = preparationScreenStorage.emplace(
      std::chrono::steady_clock::now());
  api.SetNativePicaGeometryCacheEnabled(
      !launch.DisableOpenGlPicaGeometryCache);
  titleRenderBackend =
      dynamic_cast<Fast::Sm3dl::TitleRenderBackend *>(&api);
  gui =
      Ship::Context::GetRawInstance()->GetWindow()->GetGui();
  if (gui == nullptr) {
    throw std::runtime_error("native PICA host has no renderer GUI");
  }
  // In-game settings menu: rows, configured values and the game's own fonts
  // (added to ImGui's atlas before its first frame).
  Sm3dlNativeGame::SettingsMenuRuntime::Init(manifest->RomFsImagePath,
                                             manifest->RomFsImageOffset,
                                             manifest->RomFsImageSize);
#if defined(__SWITCH__)
  WriteSwitchBootStage("opengl_renderer_initialized");
#endif
  auto &nativeUiTextureProvider = nativeUiTextureProviderStorage.emplace(
      picaMemoryView, topScreenTextureOverridePackPointer);
  if (hdFontsLoaded) nativeUiTextureProvider.SetGeneratedTextureTransform(
      [&](const Sm3dlNativeGame::Sm3dlPicaTextureState& texture,
          Sm3dlNativeGame::Sm3dlPicaResourceSnapshot& resource) {
        hdFonts.Resolve(picaMemoryView, texture, resource);
      });
  auto &ocarinaText = ocarinaTextStorage.emplace(process.Memory(), nativeUiTextureProvider);
  nativeCandidateDispatch.OcarinaText = &ocarinaText;
  widescreenProjection.OcarinaText = &ocarinaText;
  auto &pauseTransaction = pauseTransactionStorage.emplace(process.Memory());
  nativeCandidateDispatch.PauseTransaction = &pauseTransaction;
  widescreenProjection.PauseTransaction = &pauseTransaction;
  auto &systemPage = systemPageStorage.emplace(process.Memory());
  nativeCandidateDispatch.SystemPage = &systemPage;
  widescreenProjection.SystemPage = &systemPage;
  auto &itemDescription = itemDescriptionStorage.emplace(process.Memory());
  nativeCandidateDispatch.ItemDescription = &itemDescription;
  widescreenProjection.ItemDescription = &itemDescription;
  auto &wideItems = wideItemsStorage.emplace(process.Memory());
  nativeCandidateDispatch.WideItems = &wideItems;
  auto &uiRenderBackend = uiRenderBackendStorage.emplace(api);
  auto &n64UiRenderer = n64UiRendererStorage.emplace(uiRenderBackend,
                                               &ocarinaText);
  window.SetTextureFilter(Fast::FILTER_LINEAR);
  inputTimeline = Sm3dlNativeGame::NativeA32InputTimeline::LoadFile(
      launch.Host.InputTimelinePath);
  graphicsSettingsSchedule =
      Sm3dlNativeGame::GraphicsSettingsSchedule::LoadFile(
          launch.Host.GraphicsSettingsSchedulePath);
#if defined(__SWITCH__)
  WriteSwitchBootStage("ui_runtime_initialized");
#endif

  UpdateScenePresentation();
  if (guestProfiler.Active()) {
    process.SetBlockEntryCallback(
        &Sm3dlNativeGame::GuestBlockProfiler::OnBlockEntry, &guestProfiler,
        std::vector<uint32_t>{});
  } else if (genericTitleWithoutHooks) {
    process.SetBlockEntryCallback(nullptr, nullptr, std::vector<uint32_t>{});
  } else {
    process.SetBlockEntryCallback(
        &ApplyNativeWidescreenProjectionPolicy, &widescreenProjection,
        launch.ProfileA32Blocks || widescreenProjection.TraceA32Blocks
            ? std::vector<uint32_t>{}
            : blockEntryHooks);
  }
#if defined(__SWITCH__)
  WriteSwitchBootStage("guest_callbacks_initialized");
#endif

  shaderSourceCache.TevMode = launch.PicaParametricTev
      ? Sm3dlNativeGame::Sm3dlPicaTevMode::Parametric
      : Sm3dlNativeGame::Sm3dlPicaTevMode::Specialized;
  shaderSourceCache.UberFragments = alwaysAvailablePrograms;
  {
    // Only Vulkan and the semantic trace read the per-draw dynamic-state and
    // register-file ids (sm3dl_native_pica_program_descriptor.h).
    bool stateIds = launch.Host.Renderer == "vulkan" ||
                    launch.Host.Renderer == "nri" ||
                    !launch.PicaSemanticTracePath.empty();
    if (const char* overrideValue = std::getenv("SM3DL_CANONICAL_STATE_IDS"))
      stateIds = overrideValue[0] == '1';
    Sm3dlNativeGame::SetSm3dlPicaCanonicalStateIdsEnabled(stateIds);
  }
  auto &picaSemanticTrace = picaSemanticTraceStorage.emplace(
      launch.PicaSemanticTracePath);
  picaSemanticTrace.BeginSession(
      launch.Host.Renderer,
      Sm3dlNativeGame::GameplayTimingModeName(launch.GameplayTiming),
      Sm3dlNativeGame::Sm3dlUiProfileName(launch.UiProfile));
  auto &dspHle = dspHleStorage.emplace(
      Sm3dlNativeGame::BuildNativeA32DspPhysicalRegions(*manifest));
  context = Ship::Context::GetRawInstance();
  audio = context != nullptr ? context->GetAudio() : nullptr;
  audioPlayer = audio != nullptr ? audio->GetAudioPlayer() : nullptr;
  if (audioPlayer != nullptr && audioPlayer->IsInitialized() &&
      static_cast<uint32_t>(audioPlayer->GetSampleRate()) !=
          Sm3dlNativeGame::NativeA32DspHle::NativeSampleRate) {
    hostAudioResampler.emplace(
        Sm3dlNativeGame::NativeA32DspHle::NativeSampleRate,
        static_cast<uint32_t>(audioPlayer->GetSampleRate()));
  }
  {
    const bool audioThread = ReadHostAudioSwitch("audio_thread", "SM3DL_AUDIO_THREAD");
    const bool audioStretch = ReadHostAudioSwitch("audio_stretch", "SM3DL_AUDIO_STRETCH");
    if (audioPlayer != nullptr && audioPlayer->IsInitialized() && !launch.DisableAudio &&
        (audioThread || audioStretch)) {
      Sm3dlNativeGame::HostAudioStream::Options options;
      options.InputRate = Sm3dlNativeGame::NativeA32DspHle::NativeSampleRate;
      options.OutputRate = static_cast<uint32_t>(audioPlayer->GetSampleRate());
      Sm3dlNativeGame::SetHostAudioDefaultTargetFrames(audioPlayer->GetDesiredBuffered());
      if (const auto target = ReadAudioTargetFrames()) {
        audioPlayer->SetDesiredBuffered(*target);
        std::fprintf(stderr, "audio: target %d frames (config/audio_target_frames)\n", *target);
      }
      options.TargetFrames = audioPlayer->GetDesiredBuffered();
      options.DeviceFrames = audioPlayer->GetSampleLength();
      options.Thread = audioThread;
      options.Stretch = audioStretch;
      std::shared_ptr<Ship::AudioPlayer> player = audioPlayer;
      Sm3dlNativeGame::HostAudioStream::Sink sink;
      sink.Buffered = [player]() { return player->Buffered(); };
      sink.Play = [player](const int16_t *samples, size_t count) {
        player->Play(reinterpret_cast<const uint8_t *>(samples), count * sizeof(int16_t));
      };
      sink.Flush = [player]() { player->Flush(); };
      hostAudioStream = std::make_unique<Sm3dlNativeGame::HostAudioStream>(options, std::move(sink));
    }
    std::fprintf(stderr, "audio: host stream %s (thread=%d stretch=%d)\n",
                 hostAudioStream != nullptr ? "on" : "off", audioThread ? 1 : 0,
                 audioStretch ? 1 : 0);
  }
#if defined(__SWITCH__)
  std::fprintf(stderr, "audio: DSP %u Hz -> device %d Hz (%s), %d frames per device buffer\n",
               Sm3dlNativeGame::NativeA32DspHle::NativeSampleRate,
               audioPlayer != nullptr ? audioPlayer->GetSampleRate() : 0,
               hostAudioResampler.has_value() ? "game resampler" : "no conversion",
               audioPlayer != nullptr ? audioPlayer->GetSampleLength() : 0);
  {
    std::error_code dumpError;
    auto *sdlPlayer = dynamic_cast<Ship::SDLAudioPlayer *>(audioPlayer.get());
    if (sdlPlayer != nullptr && audioPlayer->IsInitialized() &&
        std::filesystem::exists(kSwitchAudioDumpFlagPath, dumpError)) {
      sdlPlayer->StartPcmCapture(kSwitchAudioDumpPath, kSwitchAudioDumpSeconds);
    }
  }
#endif
#if defined(__SWITCH__)
  WriteSwitchBootStage("audio_runtime_initialized");
#endif
  phaseStart = std::chrono::steady_clock::now();
  auto &presentationScheduler = presentationSchedulerStorage.emplace(
      frameRateContract.SimulationRateHz,
      frameRateContract.Mode ==
              Sm3dlNativeGame::GameplayTimingMode::Enhanced60
          ? Sm3dlNativeGame::NativeSimulationCatchUpPolicy::
                PreserveBoundedDebt
          : Sm3dlNativeGame::NativeSimulationCatchUpPolicy::DropExcess);
  if (const char* watchRange = std::getenv("SM3DL_WATCH_GUEST_RANGE")) {
    unsigned long long start = 0, size = 0;
    const int parsed = std::sscanf(watchRange, "%llx:%llx", &start, &size);
    std::fprintf(stderr,
                 "SM3DL_WATCH_GUEST_RANGE raw='%s' parsed=%d start=0x%llX size=0x%llX\n",
                 watchRange, parsed, start, size);
    if (parsed == 2 && size != 0) {
      rawCopyWatchRanges.emplace_back(static_cast<uint32_t>(start),
                                      static_cast<uint32_t>(start + size));
      process.Memory().SetRangeWatch(rawCopyWatchRanges);
      watchReportRequested = true;
      std::fprintf(stderr, "SM3DL_WATCH_GUEST_RANGE active=%d ranges=%zu\n",
                   process.Memory().RangeWatchActive() ? 1 : 0,
                   process.Memory().WatchedRangeCount());
    }
  }
  if (!launch.LoadStatePath.empty()) {
#if defined(__SWITCH__)
    WriteSwitchBootStage("initial_savestate_loading");
#endif
    Sm3dlNativeGame::NativeA32SavestateRuntimeState restoredRuntime;
    Sm3dlNativeGame::NativeA32SavestateIoResult ioResult;
    if (!Sm3dlNativeGame::LoadNativeA32State(
            launch.LoadStatePath, savestateCompatibility, restoredRuntime,
            process, hostServices, picaFrontend, submissionQueue, dspHle,
            &ioResult, &error)) {
      throw std::runtime_error("native savestate load failed: " + error);
    }
    ApplyLoadedSavestateSettings(restoredRuntime, launch.LoadStateWithSettings);
    if (restoredRuntime.HostSettingsAvailable)
      initialStateHostSettings = restoredRuntime.HostSettingsJson;
    Sm3dlNativeGame::ResetSm3dlTypedGameplayTransientState();
    hdFonts.Reset();
    const auto restoredGravity = hostServices.HidRuntimeProfile().LastAccelerometer;
    nativeControlPollingState.VirtualMotion.RestoreGravity(
        {static_cast<float>(restoredGravity[0]), static_cast<float>(restoredGravity[1]),
         static_cast<float>(restoredGravity[2])});
    nativeControlPollingState.PendingMouseDeltaX = 0;
    nativeControlPollingState.PendingMouseDeltaY = 0;
    nativeControlPollingState.PendingInputSeconds = 0.0;
    picaCompositionTracker.Reset();
    frameCount = restoredRuntime.FrameCount;
    refreshTickRemainder = restoredRuntime.RefreshTickRemainder;
    nextVblankTick = restoredRuntime.NextVblankTick;
    processResult.Kind = static_cast<Sm3dlNativeGame::NativeA32ProcessRunKind>(
        restoredRuntime.ProcessRunKind);
    RestoreSavestateTiming(restoredRuntime);
    ApplySelectedUiProfile();
    if (!api.ResetPicaState(&error)) {
      throw std::runtime_error(
          "native PICA reset before initial savestate restore failed: " +
          error);
    }
    if (titleRenderBackend != nullptr &&
        !titleRenderBackend->ResetTitleState(&error)) {
      throw std::runtime_error(
          "SM3DL renderer reset before initial savestate restore failed: " +
          error);
    }
    RestoreSavestatePicaTextureCache(restoredRuntime);
    RestoreSavestatePicaColorTargets(restoredRuntime);
    RestoreSavestatePicaPresentationState(restoredRuntime);
    RestoreSavestatePicaVisualReplayState(restoredRuntime);
    RestoreSavestateTopScreenTemporalState(restoredRuntime);
    ++savestateStats.LoadCount;
    savestateStats.LoadBytes += ioResult.FileBytes;
    savestateStats.LoadSeconds += SecondsSince(phaseStart);
    savestateStats.ReadSeconds += ioResult.IoSeconds;
    savestateStats.DecodeSeconds += ioResult.DecodeSeconds;
    savestateStats.RestoreSeconds += ioResult.RestoreSeconds;
    std::cout << "sm3dl_native_game: loaded initial state at frame "
              << frameCount << " from " << launch.LoadStatePath.string()
              << '\n';
  } else {
    ApplySelectedUiProfile();
#if defined(__SWITCH__)
    WriteSwitchBootStage("initial_guest_dispatch");
#endif
    processResult =
        RunUntilGuestWait(process, launch.WholeAotBlockBudget);
#if defined(__SWITCH__)
    WriteSwitchBootStage("initial_guest_wait");
#endif
    phaseTiming.GuestSeconds += SecondsSince(phaseStart);
    RequireRunnableGuest(processResult);
  }
  timing = WindowDemoTimingState{};  // its default members read the clock here
  presentationPacingPolicy =
      Fast::Sm3dl::ResolvePresentationPacingPolicy(EffectiveFrameRateMode());
  frameCompositionPolicy =
      ResolveFrameCompositionPolicy(presentationPacingPolicy);
  visualSampleCadence.Configure(
      frameCompositionPolicy.FixedMultiplier()
          ? frameCompositionPolicy.FixedSampleMultiplier
          : 0U);
  auto &realtimePacer = realtimePacerStorage.emplace(
      hostArgs.FrameLimit == 0U && !hostArgs.ThroughputBenchmark,
      presentationPacingPolicy.TargetRateHz);
  realtimePacer.Configure(presentationPacingPolicy.Enabled &&
                              !hostArgs.ThroughputBenchmark,
                          presentationPacingPolicy.TargetRateHz);
#if defined(__SWITCH__)
  // No busy-wait tail on the render thread by default (config/thread_layout:
  // pacer_spin_us=N, or the legacy layout's 500 us, for A/B).
  realtimePacer.SetMaximumSpin(std::chrono::microseconds(
      Sm3dlNativeGame::ActiveSwitchThreadLayout().PacerSpinMicroseconds));
  // config/frame_spikes (or config/gpu_timing): logs/spikes.txt, one line per
  // frame that lost its vsync, and the missed_* summary in perf.txt.
#if defined(__SWITCH__)
  // config/audio_deferred: absent = on, "0" = DSP frames before the guest
  // refresh as before (A/B).
  {
    std::ifstream audioDeferredFile("sdmc:/switch/sm3dl/config/audio_deferred");
    const bool present = audioDeferredFile.good();
    std::string text;
    if (present) std::getline(audioDeferredFile, text);
    deferDspAudio = !present || Sm3dlNativeGame::ParseOffloadSwitch(text);
  }
#endif
  // config/pacer_vsync: the pacer follows the display's real vsync (phase
  // and period measured from viGetDisplayVsyncEvent) instead of the CPU's
  // 1/60 s; optional content = offset in ms after the vsync (0-15, default
  // 1). Off by default in this first version (A/B).
  {
    frameSpikesEnabled =
        std::ifstream("sdmc:/switch/sm3dl/config/frame_spikes").good() ||
        std::ifstream("sdmc:/switch/sm3dl/config/gpu_timing").good();
    std::ifstream pacerVsyncFile("sdmc:/switch/sm3dl/config/pacer_vsync");
    pacerVsyncConfigured = pacerVsyncFile.good();
    double offsetMs = 1.0;
    if (pacerVsyncConfigured && (pacerVsyncFile >> offsetMs) &&
        offsetMs >= 0.0 && offsetMs <= 15.0)
      pacerVsyncOffsetMs = offsetMs;
    bool vsyncStarted = false;
    if (frameSpikesEnabled || pacerVsyncConfigured) {
      vsyncStarted = vsyncClock.Start();
      // tour19 (rc 0x1272): no display event -> the window acquire's
      // returns (sm3dl_vsync_clock.h). Valid after ~30 blocked acquires;
      // until then the pacer keeps the CPU clock.
      if (!vsyncStarted && vsyncClock.StartAcquireFallback()) {
        Sm3dlNativeGame::gAcquireVsyncClock.store(&vsyncClock,
                                                   std::memory_order_relaxed);
        vsyncStarted = true;
      }
    }
    if (pacerVsyncConfigured && vsyncStarted) {
      realtimePacer.SetVsyncAnchor(
          [](const void *user, Sm3dlNativeGame::VsyncClockSnapshot *snapshot) {
            *snapshot =
                static_cast<const Sm3dlNativeGame::SwitchVsyncClock *>(user)->Read();
            return snapshot->Valid;
          },
          &vsyncClock,
          std::chrono::nanoseconds(
              static_cast<int64_t>(pacerVsyncOffsetMs * 1.0e6)));
    }
    if (frameSpikesEnabled) {
      spikeWriter.emplace("sdmc:/switch/sm3dl/logs/spikes.txt", 256U, 1000U);
      char header[256];
      std::snprintf(header, sizeof(header),
                    "session_start vsync_clock=%d vsync_source=%s vsync_rc=0x%X "
                    "vsync_rc_module=%u vsync_rc_desc=%u vsync_stage=%u "
                    "pacer_vsync=%d offset_ms=%.2f\n",
                    vsyncStarted ? 1 : 0,
                    vsyncClock.Source() ==
                            Sm3dlNativeGame::VsyncClockSource::DisplayEvent
                        ? "event"
                    : vsyncClock.Source() ==
                            Sm3dlNativeGame::VsyncClockSource::Acquire
                        ? "acquire"
                        : "none",
                    vsyncClock.StartResult(), vsyncClock.StartResult() & 0x1FFU,
                    (vsyncClock.StartResult() >> 9U) & 0x1FFFU,
                    vsyncClock.StartStage(),
                    pacerVsyncConfigured && vsyncStarted ? 1 : 0,
                    pacerVsyncOffsetMs);
      (void)spikeWriter->Push(header);
    }
    std::fprintf(stderr,
                 "SM3DL_FRAME_SPIKES enabled=%d vsync_clock=%d rc=0x%X "
                 "stage=%u source=%u pacer_vsync=%d offset_ms=%.2f\n",
                 frameSpikesEnabled ? 1 : 0, vsyncStarted ? 1 : 0,
                 vsyncClock.StartResult(), vsyncClock.StartStage(),
                 static_cast<unsigned>(vsyncClock.Source()),
                 pacerVsyncConfigured && vsyncStarted ? 1 : 0, pacerVsyncOffsetMs);
  }
#endif
  visualInterpolationEnabled =
      Sm3dlNativeGame::ShouldUseNativeVisualInterpolation(
          frameRateContract,
          frameCompositionPolicy.InterpolationEnabled());
  // The two values above belong to the renderer. The guest detects policy
  // changes against its own copies.
  guestCompositionPolicy = frameCompositionPolicy;
  guestInterpolationEnabled = visualInterpolationEnabled;
  lastPresentationTime = std::chrono::steady_clock::now();
  picaPresentationScheduler.SetTimingEnabled(launch.ExtendedDiagnostics);
#if defined(__SWITCH__)
  // config/skip_bottom_screen (TopScreen only; absent = drawn as before):
  // the lower screen is never shown in that profile
  // (sm3dl_native_bottom_screen_skip.h).
  {
    std::error_code skipBottomError;
    picaPresentationScheduler.SetSkipBottomScreen(
        launch.UiProfile == Sm3dlNativeGame::Sm3dlUiProfile::TopScreen &&
        std::filesystem::exists("sdmc:/switch/sm3dl/config/skip_bottom_screen",
                                skipBottomError));
  }
#endif
  api.SetPicaPhysicalMemoryAccess(
      [&](uint32_t address, std::span<uint8_t> bytes) {
        RequireStoppedGuest();
        return picaMemoryView.Read(address, bytes);
      },
      [&](std::span<const Fast::Renderer3ds::PicaPhysicalMemoryWrite> writes) {
        RequireStoppedGuest();
        // The writeback is the renderer writing the copy itself, not a guest or
        // service access; keep it out of the guest-access counters. Scope, not
        // a pair of calls: an early return must not leave the watch suppressed.
        {
        const Sm3dlNativeGame::NativeA32Memory::RangeWatchSuppression suppressed(
            process.Memory());
        for (const auto& write : writes) {
          if (!picaMemoryView.ForEachGuestAlias(write.Address, write.Bytes.size(),
              [&](uint32_t address, size_t size) { return process.Memory().IsWritable(address, size); }))
            return false;
        }
        for (const auto& write : writes) {
          if (!picaMemoryView.ForEachGuestAlias(write.Address, write.Bytes.size(),
              [&](uint32_t address, size_t) { return process.Memory().WriteBytes(address, write.Bytes); }))
            return false;
        }
        }
        return true;
      },
      [&](std::span<const Fast::Renderer3ds::PicaRawCopySpan> spans,
          Fast::Renderer3ds::PicaRenderBackend::PhysicalMemoryRead reader) {
        RequireStoppedGuest();
        std::vector<std::pair<uint32_t, size_t>> ranges;
        for (const auto& span : spans) {
          if (!picaMemoryView.ForEachGuestAlias(span.DestinationAddress, span.ByteCount,
              [&](uint32_t address, size_t size) { ranges.emplace_back(address, size); return true; }))
            return false;
        }
        return process.Memory().DeferWrites(ranges,
            [&, reader = std::move(reader)](uint32_t address, std::span<uint8_t> bytes) {
              const auto physical = picaMemoryView.TranslateGuest(address, bytes.size());
              if (!physical) return false;
              // The bytes live in a renderer-owned GPU copy: a guest read
              // reaches it after every renderer command before it.
              if (renderStream.InCommand() ||
                  renderStream.CurrentMode() ==
                      Sm3dlNativeGame::NativeRenderCommandStream::Mode::Inline) {
                return reader(*physical, bytes);
              }
              bool read = false;
              renderStream.Run([&] { read = reader(*physical, bytes); });
              return read;
            });
      },
      [&](uint64_t) {
        RequireStoppedGuest();
        if (!hostServices.SignalPicaInterrupt(process.Memory(), Sm3dlNativeGame::Sm3dlPicaInterruptId::Ppf)) return false;
        ++picaStats.CompletedPpfCount;
        ++picaStats.RecordedCompletionCount;
        return true;
      },
      [&]() {
        RequireStoppedGuest();
        return process.Memory().MaterializeDeferredWrites();
      });
  physicalMemoryAccessLifetime.emplace(api);
  rendererTiming = &phaseTiming;
  // Declared after every renderer-owned local the commands reference: leaving
  // the loop (normally or by exception) stops the worker before they die.
  renderStreamStop.emplace(renderStream);

  benchmark = NativeA32BenchmarkWindow{};  // its default members read the clock here
  pacingTrace = std::getenv("SM3DL_PACING_TRACE");
  measurePacing = pacingTrace && std::string_view(pacingTrace) == "1";
  benchmarkFrameTimes = (hostArgs.ThroughputBenchmark || measurePacing)
      ? std::make_unique<Fast::Renderer::FrameTimeDistribution>() : nullptr;
  lastCompletedFrameTime = std::chrono::steady_clock::now();
  cpuProbeEnvironment = std::getenv("SM3DL_PROFILE_CPU_LEDGER");
  cpuProbeRequested = CpuProbe::BuildEnabled && cpuProbeEnvironment &&
      std::string_view(cpuProbeEnvironment) == "1";

  parallelPresentationEnvironment =
      std::getenv("SM3DL_PARALLEL_PRESENTATION");
  // Harnesses override the launch choice: "0" serial, "1" parallel.
  parallelPresentation =
      parallelPresentationEnvironment != nullptr &&
              (std::string_view(parallelPresentationEnvironment) == "0" ||
               std::string_view(parallelPresentationEnvironment) == "1")
          ? std::string_view(parallelPresentationEnvironment) == "1"
          : launch.ParallelPresentation;
  // An OpenGL context is current only on the thread that created it; the
  // worker would issue GL calls without one (glCreateShader returns 0 and
  // glGetString null, as first seen on the Switch homebrew).
  // The Switch can opt back in: the GL context then moves to the worker.
  bool openGlWorker = false;
  if (hostArgs.Renderer == "opengl") {
#if defined(__SWITCH__)
    std::error_code optInError;
    // On by default since it moved ~10 ms of GL work off the game thread on
    // the console; config/serial_presentation turns it off.
    openGlWorker = parallelPresentation &&
        !std::filesystem::exists("sdmc:/switch/sm3dl/config/serial_presentation", optInError);
#endif
    parallelPresentation = openGlWorker;
  }
  fast3dGui = dynamic_cast<Fast::Fast3dGui*>(gui.get());
  if (parallelPresentation) {
    // Renderer timings accumulate apart and merge once the stream drains.
    rendererTiming = &workerPhaseTiming;
    renderStream.SetMode(
        Sm3dlNativeGame::NativeRenderCommandStream::Mode::Worker);
    // deko3d (config/renderer): no GL context to move; its objects are not
    // bound to a thread.
    if (openGlWorker && !Fast::Deko3dRendererSelected()) {
      // Release the context here and make it current on the render worker,
      // which from now on issues every renderer command.
      SDL_Window* glWindow = SDL_GL_GetCurrentWindow();
      SDL_GLContext glContext = SDL_GL_GetCurrentContext();
#if defined(__SWITCH__)
      std::ofstream glTrace("sdmc:/switch/sm3dl/logs/glthread.txt", std::ios::trunc);
      glTrace << "main thread=" << threadGetCurHandle() << " sdl_window=" << glWindow
              << " sdl_ctx=" << glContext << " egl_ctx=" << eglGetCurrentContext()
              << " egl_draw=" << eglGetCurrentSurface(EGL_DRAW)
              << " gl_version=" << (glGetString(GL_VERSION) != nullptr) << '\n';
#endif
      const int releaseResult = SDL_GL_MakeCurrent(glWindow, nullptr);
#if defined(__SWITCH__)
      glTrace << "release=" << releaseResult << " err=" << SDL_GetError()
              << " egl_ctx_after=" << eglGetCurrentContext() << " egl_error=" << eglGetError() << '\n';
      glTrace.flush();
#else
      (void)releaseResult;
#endif
      // Run() executes on the calling thread once the queue drains; only
      // Submit() reaches the worker. Drain() then waits for it (and rethrows).
      renderStream.Submit([glWindow, glContext] {
        const int result = SDL_GL_MakeCurrent(glWindow, glContext);
#if defined(__SWITCH__)
        std::ofstream trace("sdmc:/switch/sm3dl/logs/glthread.txt", std::ios::app);
        trace << "worker thread=" << threadGetCurHandle() << " make_current=" << result
              << " err=" << SDL_GetError() << " egl_error=" << eglGetError()
              << " egl_ctx=" << eglGetCurrentContext() << " sdl_ctx=" << SDL_GL_GetCurrentContext()
              << " gl_version=" << (glGetString(GL_VERSION) != nullptr ? reinterpret_cast<const char*>(glGetString(GL_VERSION)) : "(null)")
              << '\n';
#endif
        if (result != 0) {
          throw std::runtime_error(std::string("render worker GL context: ") + SDL_GetError());
        }
#if defined(__SWITCH__)
        // config/gl_thread: Mesa's GL thread behind this worker (A/B).
        Fast::StartSwitchMesaGlThread();
#endif
      });
      renderStream.Drain();
    }
#if defined(__SWITCH__)
    // config/frames_in_flight=2 is ignored: on the console (fps60fix.nro,
    // tour3b) it froze at the first warp with the game and render threads
    // inside malloc (heap corrupted: state shared by the two threads assumes
    // the guest at most one frame ahead of the renderer). The stream supports
    // it (SetMaxFramesInFlight, tested); the session does not yet.
    {
      std::error_code framesInFlightError;
      if (std::filesystem::exists("sdmc:/switch/sm3dl/config/frames_in_flight",
                                  framesInFlightError)) {
        std::fprintf(stderr, "SM3DL frames_in_flight ignorado (1 quadro em voo)\n");
      }
      renderStream.SetMaxFramesInFlight(1U);
    }
#endif
    // config/early_frame_slot: present = on, content "0" = off (A/B).
    {
      std::ifstream earlySlotFile(
#if defined(__SWITCH__)
          "sdmc:/switch/sm3dl/config/early_frame_slot"
#else
          "config/early_frame_slot"
#endif
      );
      if (earlySlotFile.is_open()) {
        std::string value;
        std::getline(earlySlotFile, value);
        earlyFrameSlot = value.empty() || value[0] != '0';
      }
      std::fprintf(stderr, "SM3DL early_frame_slot=%d\n",
                   earlyFrameSlot ? 1 : 0);
    }
    // The ImGui overlay (and the display composition it triggers) renders
    // in renderer order, from a copy of each frame's draw data.
    if (fast3dGui != nullptr) {
      fast3dGui->SetRendererRouting(
          {[&](std::function<void()> work) { renderStream.Run(std::move(work)); },
           [&](std::function<void()> work) {
             renderStream.Submit(std::move(work));
           }});
    }
  }
  // The routing refers to this loop's stream: removed on every exit.
  guiRendererRoutingReset.emplace(parallelPresentation ? fast3dGui : nullptr);
  // Deferred PICA planning: the guest thread queues each drained draw as a
  // placeholder and its plan is built by a background worker or, at the
  // latest, by the render command that executes it. Only with the render
  // worker (the serial loop keeps the original order of work).
  // Switch: on by default; config/serial_pica turns it off for A/B, and
  // config/pica_plan_render_thread builds on the render thread without the
  // extra worker. Desktop: SM3DL_DEFERRED_PICA_PLAN=1 (worker) or =render.
  {
    bool deferredPicaPlans = false;
    bool picaPlanWorker = true;
#if defined(__SWITCH__)
    std::error_code picaPlanError;
    deferredPicaPlans = !std::filesystem::exists(
        "sdmc:/switch/sm3dl/config/serial_pica", picaPlanError);
    picaPlanWorker = !std::filesystem::exists(
        "sdmc:/switch/sm3dl/config/pica_plan_render_thread", picaPlanError);
#else
    const char* deferredPicaPlanEnvironment =
        std::getenv("SM3DL_DEFERRED_PICA_PLAN");
    if (deferredPicaPlanEnvironment != nullptr) {
      const std::string_view value(deferredPicaPlanEnvironment);
      deferredPicaPlans = value == "1" || value == "render";
      picaPlanWorker = value == "1";
    }
#endif
    // Texture decode moved off the render thread (the hitches entering a new
    // area). The OpenGL and deko3d backends take the decoded mips. Switch:
    // config/no_texture_predecode turns it off.
    bool predecodeTextures =
        std::string_view(apiPointer->GetName()) == "OpenGL" ||
        std::string_view(apiPointer->GetName()) == "deko3d";
#ifdef __SWITCH__
    predecodeTextures = predecodeTextures &&
        !std::filesystem::exists(
            "sdmc:/switch/sm3dl/config/no_texture_predecode", picaPlanError);
#endif
    picaPlanBuilder.SetPredecodeTextures(predecodeTextures);
    picaPlanBuilder.Configure(deferredPicaPlans && parallelPresentation,
                              picaPlanWorker);
  }

  // Paced interpolation (config/fps60; sm3dl_native_interpolation_pacing.h)
  // and the native replay. Switch: config/interp_pacing ("0": every
  // in-between frame drawn, as before), config/interp_scale (e.g. "1.5":
  // in-between frames that do not fit at full resolution are drawn at that
  // scale), config/interp_scale_mode ("always": every in-between frame
  // reduced), config/native_replay ("1": replay the native namespace even on
  // a backend that never reads it), config/fps60_mode (presentation
  // cadence). Desktop: SM3DL_INTERP_PACING, SM3DL_INTERP_SCALE,
  // SM3DL_INTERP_SCALE_MODE, SM3DL_NATIVE_REPLAY, SM3DL_FPS60_MODE.
  {
    const auto readText = [](const char* file, const char* environment)
        -> std::optional<std::string> {
#if defined(__SWITCH__)
      (void)environment;
      std::ifstream input(std::string("sdmc:/switch/sm3dl/config/") + file);
      if (!input) return std::nullopt;
      std::string text;
      std::getline(input, text);
      return text;
#else
      (void)file;
      const char* value = std::getenv(environment);
      return value != nullptr ? std::optional<std::string>(value) : std::nullopt;
#endif
    };
    const auto trimmed = [](std::string text) {
      while (!text.empty() && (text.back() == '\r' || text.back() == '\n' ||
                               text.back() == ' ' || text.back() == '\t'))
        text.pop_back();
      return text;
    };
    auto& options = interpolationPacingOptions;
    if (const auto text = readText("interp_pacing", "SM3DL_INTERP_PACING"))
      options.KeepGameSpeed = trimmed(*text) != "0";
    // Half-step presents (sm3dl_native_half_step.h): config/fps60_half_step
    // (any content but "0"), SM3DL_FPS60_HALF_STEP. Only with frame
    // interpolation. Its in-between pictures are the point of the mode, so
    // none is dropped to keep the game's speed (as config/interp_pacing=0).
    {
      bool halfStepRequested = false;
      if (const auto text = readText("fps60_half_step", "SM3DL_FPS60_HALF_STEP"))
        halfStepRequested = trimmed(*text) != "0";
      // Pair presents (config/fps60_pair, SM3DL_FPS60_PAIR; "0" turns
      // them off): on with frame interpolation. With them a step needs no
      // pause, so half-step presents stay off unless pairs are off.
      bool pairRequested = true;
      if (const auto text = readText("fps60_pair", "SM3DL_FPS60_PAIR"))
        pairRequested = trimmed(*text) != "0";
      fps60PairPresents = pairRequested && guestInterpolationEnabled;
      std::fprintf(stderr, "SM3DL_FPS60_PAIR enabled=%d\n", fps60PairPresents ? 1 : 0);
      const bool halfStepEnabled =
          halfStepRequested && guestInterpolationEnabled && !fps60PairPresents;
      halfStepPresents.SetEnabled(halfStepEnabled);
      if (halfStepEnabled) options.KeepGameSpeed = false;
      std::fprintf(stderr, "SM3DL_FPS60_HALF_STEP enabled=%d requested=%d\n",
                   halfStepEnabled ? 1 : 0, halfStepRequested ? 1 : 0);
    }
    if (const auto text = readText("interp_scale", "SM3DL_INTERP_SCALE"))
      options.ReducedScaleText = trimmed(*text);
    if (const auto text = readText("interp_margin_ms", "SM3DL_INTERP_MARGIN_MS"))
      options.MarginText = trimmed(*text);
    if (const auto text =
            readText("interp_scale_mode", "SM3DL_INTERP_SCALE_MODE"))
      options.ReducedAlways = trimmed(*text) == "always";
    if (const auto text = readText("native_replay", "SM3DL_NATIVE_REPLAY"))
      options.ForceNativeReplay = trimmed(*text) == "1";
    // Draws that exist in only one of two guest frames (culling/LOD while
    // the camera turns fast; sm3dl_native_pica_visual_frame.h): the step
    // frame shows the previous guest frame itself (config/interp_exact_step)
    // and the in-between frame moves unpartnered draws with the measured
    // camera (config/interp_carry_unmatched). Both on; "0" restores the old
    // sample (A/B of the flicker at 60 FPS). Desktop:
    // SM3DL_INTERP_EXACT_STEP, SM3DL_INTERP_CARRY_UNMATCHED.
    {
      Sm3dlNativeGame::Sm3dlPicaVisualTransitionOptions transitionOptions;
      transitionOptions.ExactStep = true;
      transitionOptions.CarryUnmatched = true;
      if (const auto text = readText("interp_exact_step", "SM3DL_INTERP_EXACT_STEP"))
        transitionOptions.ExactStep = trimmed(*text) != "0";
      if (const auto text =
              readText("interp_carry_unmatched", "SM3DL_INTERP_CARRY_UNMATCHED"))
        transitionOptions.CarryUnmatched = trimmed(*text) != "0";
      preparedVisualTransition.SetOptions(transitionOptions);
    }
    // config/dynamic_resolution (SM3DL_DYNAMIC_RESOLUTION): present = on;
    // optional text = lowest scale (sm3dl_native_dynamic_resolution.h).
    if (const auto text =
            readText("dynamic_resolution", "SM3DL_DYNAMIC_RESOLUTION")) {
      options.DynamicResolution = true;
      options.DynamicResolutionText = trimmed(*text);
    }
    // config/fps60_mode: legacy (default), adaptive, strict60 (A/B of the
    // presentation cadence, sm3dl_native_cadence_governor.h). Without it,
    // config/interp_pacing=0 keeps its meaning (every in-between frame
    // drawn): strict60.
    if (const auto text = readText("fps60_mode", "SM3DL_FPS60_MODE")) {
      options.Fps60Mode = Sm3dlNativeGame::ParseFps60Mode(trimmed(*text));
    } else if (!options.KeepGameSpeed) {
      options.Fps60Mode.Mode = Sm3dlNativeGame::Fps60Mode::Strict60;
    }
  }

#if defined(__SWITCH__)
  WriteSwitchBootStage("runtime_loop");
#endif
}

void NativeA32WindowSession::ApplyTopScreenConfigSnapshot() {
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  const auto snapshot = topScreenConfigRuntime->Snapshot();
  if (snapshot.Revision == appliedTopScreenConfigRevision) {
    return;
  }
  activeTopScreenConfig = snapshot.Config;
  appliedTopScreenConfigRevision = snapshot.Revision;
  uiLifecycleBridge.SetTopScreenConfig(activeTopScreenConfig);
  widescreenProjection.TopScreenConfig = activeTopScreenConfig;
  Sm3dlNativeGame::ApplyTopScreenFreeCameraConfig(
      nativeCandidateDispatch.TopScreenCamera.Camera,
      activeTopScreenConfig);
  if (!activeTopScreenConfig.FreeCameraEnabled) {
    nativeCandidateDispatch.TopScreenCameraInput.Reset();
  }
}

void NativeA32WindowSession::SetTopScreenSessionMinimapVisible(bool visible) {
  auto &uiLifecycleBridge = *uiLifecycleBridgeStorage;
  activeTopScreenConfig.MinimapVisible = visible;
  uiLifecycleBridge.SetTopScreenConfig(activeTopScreenConfig);
  widescreenProjection.TopScreenConfig = activeTopScreenConfig;
}

void NativeA32WindowSession::ApplySelectedUiProfile() {
  auto &process = *processStorage;
  if (launch.UiProfile != Sm3dlNativeGame::Sm3dlUiProfile::TopScreen) {
    return;
  }
  Sm3dlNativeGame::TopScreenLayoutApplyStats layoutStats;
  if (!Sm3dlNativeGame::ApplyTopScreenVerifiedLayout(process.Memory(),
                                                     &layoutStats, &error)) {
    throw std::runtime_error(
        "TopScreen source-port layout rejected the process image: " + error);
  }
  Sm3dlNativeGame::TopScreenRuntimeGeometryApplyStats geometryStats;
  if (layoutStats.WordsChanged != 0U &&
      !Sm3dlNativeGame::RebindTopScreenVerifiedRuntimeGeometry(
          process.Memory(), &geometryStats, &error)) {
    throw std::runtime_error(
        "TopScreen source-port runtime geometry rejected the process "
        "image: " +
        error);
  }
  std::cout << "TopScreen source-port layout: contracts="
            << layoutStats.ContractsChecked
            << " words=" << layoutStats.WordsWritten
            << " changed_words=" << layoutStats.WordsChanged
            << " rebound_streams=" << geometryStats.StreamsRebound
            << " rebound_quads=" << geometryStats.QuadsRebound << '\n';
}

void NativeA32WindowSession::UpdateScenePresentation() {
  auto &window = *windowPointer;
  uint32_t sceneWidth = std::max<uint32_t>(1, window.GetWidth());
  const uint32_t sceneHeight = std::max<uint32_t>(1, window.GetHeight());
  // The Vulkan scene target takes the window's shape. The OpenGL one keeps
  // the native 5:3 (letterboxed) unless its widescreen option widens it by
  // GlWidescreenFactor, so the frustum must widen by exactly that much. The
  // deko3d targets follow the GL rule (gfx_deko3d_pica_targets.cpp).
  if (apiPointer != nullptr &&
      (std::string_view(apiPointer->GetName()) == "OpenGL" ||
       std::string_view(apiPointer->GetName()) == "deko3d")) {
    const float factor = Fast::Sm3dl::GlWidescreenEnabled()
                             ? Fast::Sm3dl::GlWidescreenFactor(sceneWidth, sceneHeight)
                             : 1.0F;
    sceneWidth = std::max<uint32_t>(
        1U, static_cast<uint32_t>(std::lround(
                static_cast<float>(sceneHeight) *
                Fast::Sm3dl::kNativeTopScreenAspect * factor)));
  }
  widescreenProjection.Projection.Presentation =
      Fast::Sm3dl::ResolveScenePresentationPolicy(sceneWidth, sceneHeight);
  const auto graphics = Fast::Sm3dl::GraphicsSettingsRuntime::Instance().Snapshot();
  widescreenProjection.Projection.FovMultiplier = graphics.FovMultiplier;
  auto &visibility = widescreenProjection.ActorVisibility;
  visibility.ExtendedDrawDistance = graphics.ExtendedDrawDistance;
  visibility.Presentation = widescreenProjection.Projection.Presentation;
  visibility.FovMultiplier = graphics.FovMultiplier;
}

bool NativeA32WindowSession::WidescreenMenuCornersActive() {
  if (apiPointer == nullptr || windowPointer == nullptr ||
      std::string_view(apiPointer->GetName()) != "OpenGL" ||
      !nativeCandidateDispatch.TopScreenUiProfile ||
      !uiLifecycleBridgeStorage.has_value() ||
      !uiLifecycleBridgeStorage->NativeFrontendPresentationActive() ||
      !Fast::Sm3dl::GlWidescreenEnabled() ||
      !Fast::Sm3dl::GlWidescreenMenusEnabled() ||
      !Fast::Sm3dl::GlWidescreenMenuCornersEnabled()) {
    return false;
  }
  auto &window = *windowPointer;
  return Fast::Sm3dl::GlWidescreenFactor(window.GetWidth(), window.GetHeight()) > 1.0F;
}

Fast::Sm3dl::FrameRateMode NativeA32WindowSession::EffectiveFrameRateMode() const {
  return launchFrameRateMode.has_value()
             ? *launchFrameRateMode
             : Fast::Sm3dl::GraphicsSettingsRuntime::Instance()
                   .Snapshot()
                   .FrameRate;
}

Fast::Renderer3ds::PicaFrameCompositionPolicy NativeA32WindowSession::ResolveFrameCompositionPolicy(const Fast::Sm3dl::PresentationPacingPolicy& pacing) {
  auto policy = pacing.Composition;
  policy.NativeRateHz = frameRateContract.SimulationRateHz;
  if (!frameRateContract.VisualInterpolationAllowed) {
    policy.Interpolation =
        Fast::Sm3dl::NativeVisualInterpolationMode::Disabled;
    policy.FixedSampleMultiplier = 1U;
  }
  return policy;
}

} // namespace Sm3dlA32Window
