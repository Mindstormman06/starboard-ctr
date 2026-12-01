// Harness for the port's own deko3d device layer (gfx_deko3d_device.cpp, linked
// as built for the game) without the game: frames whose "scene" is a grid of
// scissored clears into an offscreen target, submitted in parts with
// Device::SubmitScenePart (config/deko3d_early_submit), then the window
// acquire, a clear of the window image and the present, as the renderer does.
//
// It checks, per case:
//   - the picture: every cell of the grid has the colour of the last clear
//     into it, read back from the offscreen target (parts keep GPU state and
//     order);
//   - the parts a frame accepted (the limit of 12, the room for marks);
//   - the device's perf line (part_submits_per_frame, gpu_idle_ms, ...);
//   - heap growth over the case (the command buffer's control memory).
// Report: sdmc:/switch/sm3dl/logs/dk3device.txt. The screen shows a moving
// blue-to-red tint while the cases run (about 20 seconds) and then three
// seconds of green (every case OK) or red (a case failed); no text, because
// libnx's text console cannot take the window after a deko3d swapchain had
// it (in Ryujinx: DequeueBuffer NoInit and an abort). The device writes its
// own log to sdmc:/switch/sm3dl/logs/deko3d.txt and reads its config files
// (config/deko3d_swapchain_images, deko3d_present_thread, ...) like the game.
//
// Written 2026-12-01 in a cloud session and run there in Ryujinx 1.3.3 with a
// software Vulkan driver (functional check only: the emulator's GPU
// timestamps are not times). Build: port/dk3device/build.sh.
#include "gfx_deko3d_device.h"

#include "fast/backends/gfx_deko3d.h"

#include <malloc.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

using Fast::Deko3d::Device;

std::string gReport;

void Line(const char* format, ...) {
    char line[1600];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    gReport += line;
    gReport += '\n';
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/logs/dk3device.txt", "a")) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

constexpr uint32_t kSide = 512U;  // offscreen target
constexpr uint32_t kGrid = 8U;    // 8 x 8 cells of 64 x 64
constexpr uint32_t kCell = kSide / kGrid;

struct Case {
    const char* Name;
    uint32_t Draws;        // clears per frame (cell = draw % 64: later draws overwrite earlier ones)
    uint32_t PerPart;      // a part after every PerPart draws (0: none)
    bool MarkEveryDraw;    // a GPU mark after every draw (uses up the frame's marks)
    uint32_t SleepUs;      // CPU sleep after each accepted part
    uint32_t ExpectParts;  // accepted parts per frame (0xFFFFFFFF: only reported)
};

// The colour of draw `draw` of frame `frame`, as bytes (exact in RGBA8).
void ColourOf(uint32_t frame, uint32_t draw, uint8_t rgb[3]) {
    rgb[0] = static_cast<uint8_t>((draw * 37U + frame * 3U + 11U) & 0xFFU);
    rgb[1] = static_cast<uint8_t>((draw * 91U + 5U) & 0xFFU);
    rgb[2] = static_cast<uint8_t>(0x40U + (draw & 0x7FU));
}

struct Harness {
    Device Dev;
    DkMemBlock TargetMemory = nullptr;
    DkMemBlock Readback = nullptr;
    DkImage Target{};
    DkImageView View{};
    uint64_t Frames = 0;
    uint32_t Failures = 0;

    bool Setup(uint32_t width, uint32_t height) {
        std::string error;
        if (!Dev.Create(width, height, &error)) {
            Line("FAIL: Device::Create: %s", error.c_str());
            return false;
        }
        DkImageLayoutMaker layoutMaker;
        dkImageLayoutMakerDefaults(&layoutMaker, Dev.Handle());
        layoutMaker.flags = DkImageFlags_UsageRender;
        layoutMaker.format = DkImageFormat_RGBA8_Unorm;
        layoutMaker.dimensions[0] = kSide;
        layoutMaker.dimensions[1] = kSide;
        DkImageLayout layout;
        dkImageLayoutInitialize(&layout, &layoutMaker);
        const uint32_t size = Fast::Deko3d::AlignUp(static_cast<uint32_t>(dkImageLayoutGetSize(&layout)),
                                                    DK_MEMBLOCK_ALIGNMENT);
        TargetMemory = Dev.MakeBlock(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "harness target");
        Readback = Dev.MakeBlock(Fast::Deko3d::AlignUp(kSide * kSide * 4U, DK_MEMBLOCK_ALIGNMENT),
                                 DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, "harness readback");
        if (TargetMemory == nullptr || Readback == nullptr) {
            Line("FAIL: harness memory");
            return false;
        }
        dkImageInitialize(&Target, &layout, TargetMemory, 0);
        dkImageViewDefaults(&View, &Target);
        return true;
    }

    // Reads the offscreen target back (the frame's commands so far go to the
    // GPU and are waited for) and compares every cell with the last draw into it.
    uint32_t WrongCells(uint32_t frame, uint32_t draws) {
        DkCmdBuf cmd = Dev.Cmd();
        dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        const DkImageRect rect = {0, 0, 0, kSide, kSide, 1};
        const DkCopyBuf destination = {dkMemBlockGetGpuAddr(Readback), 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &View, &rect, &destination, 0);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        Dev.Submit();
        dkQueueWaitIdle(Dev.Queue());
        const auto* pixels = static_cast<const uint8_t*>(dkMemBlockGetCpuAddr(Readback));
        uint32_t wrong = 0;
        for (uint32_t cell = 0; cell < kGrid * kGrid; ++cell) {
            // The last draw into this cell (cells of draws that did not happen stay black).
            uint8_t expect[3] = {0, 0, 0};
            if (cell < draws) {
                uint32_t last = cell;
                while (last + kGrid * kGrid < draws) last += kGrid * kGrid;
                ColourOf(frame, last, expect);
            }
            const uint32_t x = (cell % kGrid) * kCell + kCell / 2U;
            const uint32_t y = (cell / kGrid) * kCell + kCell / 2U;
            const uint8_t* pixel = pixels + (static_cast<size_t>(y) * kSide + x) * 4U;
            if (pixel[0] != expect[0] || pixel[1] != expect[1] || pixel[2] != expect[2]) {
                if (wrong++ == 0U) {
                    Line("  frame %u cell %u: read %u,%u,%u expected %u,%u,%u", frame, cell, pixel[0], pixel[1],
                         pixel[2], expect[0], expect[1], expect[2]);
                }
            }
        }
        return wrong;
    }

    void Run(const Case& test, uint32_t frames) {
        const struct mallinfo before = mallinfo();
        uint64_t accepted = 0, refused = 0, wrongCells = 0, checked = 0, gpuFrames = 0;
        uint32_t minParts = 0xFFFFFFFFU, maxParts = 0;
        for (uint32_t frame = 0; frame < frames && appletMainLoop(); ++frame, ++Frames) {
            Dev.BeginFrame();
            DkCmdBuf cmd = Dev.Cmd();
            dkCmdBufBindRenderTarget(cmd, &View, nullptr);
            const DkScissor full = {0, 0, kSide, kSide};
            dkCmdBufSetScissors(cmd, 0, &full, 1);
            dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0F, 0.0F, 0.0F, 1.0F);
            Dev.Mark(Device::GpuMark::Fill);
            uint32_t parts = 0;
            for (uint32_t draw = 0; draw < test.Draws; ++draw) {
                const uint32_t cell = draw % (kGrid * kGrid);
                const DkScissor box = {(cell % kGrid) * kCell, (cell / kGrid) * kCell, kCell, kCell};
                dkCmdBufSetScissors(cmd, 0, &box, 1);
                uint8_t rgb[3];
                ColourOf(frame, draw, rgb);
                dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, static_cast<float>(rgb[0]) / 255.0F,
                                        static_cast<float>(rgb[1]) / 255.0F, static_cast<float>(rgb[2]) / 255.0F,
                                        1.0F);
                if (test.MarkEveryDraw) {
                    Dev.Mark((draw & 1U) != 0U ? Device::GpuMark::Stencil : Device::GpuMark::Draws);
                }
                if (test.PerPart != 0U && (draw + 1U) % test.PerPart == 0U) {
                    if (Dev.SubmitScenePart(Device::GpuMark::Draws)) {
                        ++parts;
                        if (test.SleepUs != 0U) svcSleepThread(static_cast<int64_t>(test.SleepUs) * 1000LL);
                    } else {
                        ++refused;
                    }
                }
            }
            accepted += parts;
            minParts = parts < minParts ? parts : minParts;
            maxParts = parts > maxParts ? parts : maxParts;
            if (frame % 16U == 7U) {
                wrongCells += WrongCells(frame, test.Draws);
                ++checked;
            }
            // The window: acquired after the scene, cleared, presented.
            const DkImageView& window = Dev.AcquireWindow(nullptr);
            dkCmdBufBindRenderTarget(cmd, &window, nullptr);
            const DkScissor screen = {0, 0, Dev.Width(), Dev.Height()};
            dkCmdBufSetScissors(cmd, 0, &screen, 1);
            const float phase = static_cast<float>(Frames % 120U) / 120.0F;
            dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, phase, 0.3F, 1.0F - phase, 1.0F);
            Fast::Deko3dTagFrame(1U, 1.0, 0U);
            Dev.EndFrame(nullptr);
            Fast::Deko3dGpuFrame gpuFrame;
            while (Fast::Deko3dTakeGpuFrame(gpuFrame)) ++gpuFrames;
        }
        const struct mallinfo after = mallinfo();
        const bool queueFailed = dkQueueIsInErrorState(Dev.Queue());
        const bool partsOk = test.ExpectParts == 0xFFFFFFFFU || (minParts == test.ExpectParts && maxParts == test.ExpectParts);
        const bool ok = !queueFailed && wrongCells == 0U && partsOk;
        Line("%s  %-28s %u draws, part every %u%s%s: parts per frame %u..%u (refused %llu), wrong cells %llu in %llu "
             "checked frames, GPU frames %llu, heap %+ld bytes%s",
             ok ? "OK  " : "FAIL", test.Name, test.Draws, test.PerPart, test.MarkEveryDraw ? ", a mark per draw" : "",
             test.SleepUs != 0U ? ", CPU sleep per part" : "", minParts == 0xFFFFFFFFU ? 0U : minParts, maxParts,
             static_cast<unsigned long long>(refused), static_cast<unsigned long long>(wrongCells),
             static_cast<unsigned long long>(checked), static_cast<unsigned long long>(gpuFrames),
             static_cast<long>(after.uordblks) - static_cast<long>(before.uordblks),
             queueFailed ? "; QUEUE IN ERROR STATE" : "");
        Line("      %s", Fast::Deko3dPerfReport(Frames).c_str());
        (void)accepted;
        if (!ok) ++Failures;
    }

    // The verdict on the screen: green or red for `frames` frames.
    void ShowVerdict(uint32_t frames) {
        for (uint32_t frame = 0; frame < frames && appletMainLoop(); ++frame) {
            Dev.BeginFrame();
            DkCmdBuf cmd = Dev.Cmd();
            const DkImageView& window = Dev.AcquireWindow(nullptr);
            dkCmdBufBindRenderTarget(cmd, &window, nullptr);
            const DkScissor screen = {0, 0, Dev.Width(), Dev.Height()};
            dkCmdBufSetScissors(cmd, 0, &screen, 1);
            dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, Failures != 0U ? 0.8F : 0.0F,
                                    Failures != 0U ? 0.0F : 0.6F, 0.0F, 1.0F);
            Dev.EndFrame(nullptr);
        }
    }

    void Teardown() {
        if (Dev.Valid()) Dev.WaitIdle();
        if (TargetMemory != nullptr) dkMemBlockDestroy(TargetMemory);
        if (Readback != nullptr) dkMemBlockDestroy(Readback);
        Dev.Destroy();
    }
};

} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    std::remove("sdmc:/switch/sm3dl/logs/dk3device.txt");
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
    const uint32_t width = docked ? 1920U : 1280U;
    const uint32_t height = docked ? 1080U : 720U;
    Line("dk3device: the port's deko3d device layer with scene parts (%s, window %ux%u)",
         docked ? "docked" : "handheld", width, height);
    {
        Harness harness;
        if (harness.Setup(width, height)) {
            constexpr uint32_t kFrames = 240U;
            // The limit of parts per frame and of marks come from the port's
            // headers: 12 parts, 64 marks (a part needs two marks; the frame's
            // first clear takes one).
            const uint32_t marks = Device::kMaxGpuMarks;
            const uint32_t limit = Fast::Deko3d::kEarlySubmitMaxPartsPerFrame;
            // With a mark per draw and a part every 8 draws: before part k
            // (1-based) the frame has used 1 + 8k + 2(k - 1) marks.
            uint32_t withMarks = 0;
            for (uint32_t k = 1; k <= 8U; ++k) {
                const uint32_t used = (1U + 8U * k + 2U * (k - 1U)) < marks ? (1U + 8U * k + 2U * (k - 1U)) : marks;
                if (used + 2U <= marks && withMarks < limit) ++withMarks;
            }
            const Case cases[] = {
                {"no parts", 64U, 0U, false, 0U, 0U},
                {"8 parts", 64U, 8U, false, 0U, 8U},
                {"8 parts, second layer", 128U, 16U, false, 0U, 8U},
                {"more parts than allowed", 128U, 4U, false, 0U, limit},
                {"marks run out", 64U, 8U, true, 0U, withMarks},
                {"8 parts, CPU sleeps 1 ms", 64U, 8U, false, 1000U, 8U},
                {"no parts again", 64U, 0U, false, 0U, 0U},
            };
            for (const Case& test : cases) harness.Run(test, kFrames);
            Line("%s", harness.Failures == 0U ? "all cases OK" : "FAILED cases above");
            harness.ShowVerdict(180U);
        } else {
            Line("FAILED: setup");
        }
        harness.Teardown();
    }
    Line("done");
    return 0;
}
