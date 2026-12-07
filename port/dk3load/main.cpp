// Dump-free Switch harness for the startup loading screen and its handoff to
// the deko3d renderer (no game data required).
//
// Exercises:
//   1. SwitchLoadingScreen::Start(): framebufferCreate + framebufferMakeLinear
//      on nwindowGetDefault(), font loading (system / config/menu_font.ttf /
//      8x8 bitmap fallback), and the dedicated ~30 fps render thread.
//   2. Stepping through real boot stages over ~2.2 s while verifying frames are
//      presented and the animated bottom-right icon produces distinct frame
//      hashes.
//   3. StopSwitchLoadingScreenFramebuffer(): joining the thread, calling
//      framebufferClose(), and verifying idempotency.
//   4. Creating Fast::Deko3d::Device (the port's real swapchain on
//      nwindowGetDefault()) right after framebufferClose() and presenting 12
//      deko3d frames cleanly.
//
// Report: sdmc:/switch/sm3dl/logs/dk3load.txt.
#include "gfx_deko3d_device.h"
#include "sm3dl_switch_loading_screen.h"

#include <switch.h>

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

namespace {

void LogLine(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::fprintf(stderr, "dk3load: %s\n", line);
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/logs/dk3load.txt", "a")) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

} // namespace

int main() {
    using namespace Sm3dlNativeGame;
    std::remove("sdmc:/switch/sm3dl/logs/dk3load.txt");
    LogLine("start applet_type=%d applet_mode=%d",
            static_cast<int>(appletGetAppletType()),
            IsSwitchAppletMode() ? 1 : 0);
    if (IsSwitchAppletMode()) {
        LogLine("FAIL: IsSwitchAppletMode unexpectedly true in Application/Ryujinx mode");
        return 1;
    }

    bool ok = true;
    auto& loading = SwitchLoadingScreen::Instance();
    if (!loading.Start()) {
        LogLine("FAIL: SwitchLoadingScreen::Start returned false");
        return 1;
    }
    const std::string fontSource = loading.FontSource();
    LogLine("started font=%s", fontSource.c_str());

    struct Step {
        const char* Stage;
        const char* Detail;
        int HoldMs;
    };
    const Step steps[] = {
        {"reading_game_files", "Checking manifest", 300},
        {"manifest_loaded", "Mounting executable image", 320},
        {"process_image_mounted", "Preparing runtime", 320},
        {"host_create_context", "Initialising logging and config", 300},
        {"host_base_services", "Mounting host resources", 300},
        {"host_resources", "Configuring controller deck", 300},
        {"host_support_services", "Preparing swapchain handoff", 360},
    };
    for (const Step& step : steps) {
        loading.SetStage(step.Stage, step.Detail);
        std::this_thread::sleep_for(std::chrono::milliseconds(step.HoldMs));
    }

    const uint64_t framesBeforeClose = loading.FramesPresented();
    const uint64_t distinctBeforeClose = loading.DistinctFrameHashes();
    const auto snapBeforeClose = loading.Snapshot();
    LogLine("before_close frames=%llu distinct=%llu stage=%s fraction=%.2f",
            static_cast<unsigned long long>(framesBeforeClose),
            static_cast<unsigned long long>(distinctBeforeClose),
            snapBeforeClose.StageKey.c_str(),
            static_cast<double>(snapBeforeClose.Fraction));

    if (framesBeforeClose < 15U) {
        LogLine("FAIL: too few CPU framebuffer frames (%llu < 15)",
                static_cast<unsigned long long>(framesBeforeClose));
        ok = false;
    }
    if (distinctBeforeClose < 5U) {
        LogLine("FAIL: too few distinct animated frames (%llu < 5)",
                static_cast<unsigned long long>(distinctBeforeClose));
        ok = false;
    }

    // Stop and release libnx Framebuffer before deko3d touches nwindowGetDefault().
    StopSwitchLoadingScreenFramebuffer();
    // Second call must be a clean no-op.
    StopSwitchLoadingScreenFramebuffer();
    if (loading.FramebufferActive()) {
        LogLine("FAIL: framebuffer still marked active after StopAndClose");
        ok = false;
    }
    LogLine("closed framebuffer ok");

    // Verify startup notice framebuffer open/render/close cleanly releases nwindowGetDefault().
    if (!ShowSwitchStartupNotice("Notice self-test", "Checking framebuffer acquire and release.",
                                 "Continuing automatically", false)) {
        LogLine("FAIL: ShowSwitchStartupNotice returned false");
        ok = false;
    } else {
        LogLine("notice_screen ok");
    }

    // Now verify deko3d takes over nwindowGetDefault() at docked 1920x1080 right after the
    // 1280x720 libnx framebuffer (exposes any missing nwindowSetDimensions in Device::Create)
    // and presents cleanly.
    Fast::Deko3d::Device device;
    std::string error;
    uint32_t dekoFrames = 0U;
    if (!device.Create(1920U, 1080U, &error)) {
        LogLine("FAIL: Deko3d Device::Create(1920x1080) after 720p framebufferClose failed: %s", error.c_str());
        ok = false;
    } else {
        constexpr uint32_t kDekoFrames = 12U;
        for (uint32_t frame = 0U; frame < kDekoFrames && appletMainLoop(); ++frame) {
            device.BeginFrame();
            const DkImageView& winView = device.AcquireWindow(nullptr);
            DkCmdBuf cmd = device.Cmd();
            dkCmdBufBindRenderTarget(cmd, &winView, nullptr);
            const DkScissor scissor{0U, 0U, device.Width(), device.Height()};
            dkCmdBufSetScissors(cmd, 0U, &scissor, 1U);
            const float shade = static_cast<float>(frame + 1U) / static_cast<float>(kDekoFrames);
            dkCmdBufClearColorFloat(cmd, 0U, DkColorMask_RGBA, 0.08F, 0.25F + 0.45F * shade, 0.16F, 1.0F);
            device.EndFrame(nullptr);
            ++dekoFrames;
        }
        const bool queueFailed = dkQueueIsInErrorState(device.Queue());
        if (!device.Resize(1280U, 720U, &error)) {
            LogLine("FAIL: deko3d Resize(1280, 720) failed: %s", error.c_str());
            ok = false;
        }
        if (!device.Resize(1920U, 1080U, &error)) {
            LogLine("FAIL: deko3d Resize(1920, 1080) failed: %s", error.c_str());
            ok = false;
        }
        device.Destroy();
        if (queueFailed) {
            LogLine("FAIL: deko3d queue entered error state after framebuffer handoff");
            ok = false;
        } else {
            LogLine("deko3d_handoff frames=%u ok", dekoFrames);
        }
        // Verify ShowSwitchStartupNotice resets NWindow dimensions cleanly after docked 1080p teardown.
        if (!ShowSwitchStartupNotice("Post-deko3d notice self-test",
                                     "Checking framebuffer re-acquire after 1080p deko3d teardown.",
                                     "Continuing automatically", false)) {
            LogLine("FAIL: ShowSwitchStartupNotice after 1080p deko3d teardown returned false");
            ok = false;
        } else {
            LogLine("post_deko3d_notice_screen ok");
        }
    }

    if (ok && dekoFrames == 12U) {
        LogLine("OK: loading screen framebuffer + deko3d handoff passed (font=%s frames=%llu distinct=%llu deko3d_frames=%u)",
                fontSource.c_str(),
                static_cast<unsigned long long>(framesBeforeClose),
                static_cast<unsigned long long>(distinctBeforeClose),
                dekoFrames);
        return 0;
    }
    LogLine("FAIL: dk3load failed");
    return 1;
}
