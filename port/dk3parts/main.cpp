// deko3d probe for config/deko3d_early_submit (no game, no shaders, no window):
// what happens on the hardware when a frame's commands are submitted in parts.
// It answers, with numbers in sdmc:/switch/sm3dl/logs/dk3parts.txt and on the
// screen:
//
//   1. state: a render target and a scissor set in one submitted list still
//      apply to a clear in the next list (checked by reading pixels back);
//   2. marks: the GPU's wait between two parts, as the port measures it (a
//      bottom-of-pipeline timestamp at the end of a part, another one first
//      thing in the next part), against the CPU's own sleep;
//   3. top/bottom: a top-of-pipeline timestamp recorded right after busy work
//      against the bottom timestamp at the end of that work, without and with
//      a full barrier before the bottom stamp (the port's late_scene_frames
//      reads the gap of the second form);
//   4. cost: the CPU time of one finish-list + submit + flush;
//   5. control memory: heap growth per frame with 12, 40 and 100 lists per
//      frame (deko3d's dkCmdBufClear puts back only the newest chunk).
//
// GPU work without shaders: full clears of a 2048x2048 RGBA8 target.
// The program draws nothing to the screen while it measures (about 20
// seconds); afterwards it frees the GPU objects and prints the report with
// the text console.
//
// Not covered: the port's window acquire between a frame's scene and its
// swap commands (a wait for the display's buffer inside the queue); this
// program has no swapchain.
//
// Written 2026-12-01 in a cloud session: compiled and linked with devkitA64,
// never run. Build and run: port/dk3parts/build.sh (see there).
#include <switch.h>
#include <deko3d.h>

#include <malloc.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

std::string gReport;

void Line(const char* format, ...) {
    char line[320];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    gReport += line;
    gReport += '\n';
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/logs/dk3parts.txt", "a")) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

void Debug(void*, const char* context, DkResult result, const char* message) {
    Line("deko3d debug: %s: %d: %s", context ? context : "?", static_cast<int>(result), message ? message : "");
}

uint32_t AlignUp(uint32_t value, uint32_t alignment) { return (value + alignment - 1U) & ~(alignment - 1U); }

uint64_t NowNs() { return armTicksToNs(armGetSystemTick()); }

// Report timestamps count GPU ticks (614.4 MHz on the Tegra X1), as the port reads them.
double TicksToMs(int64_t ticks) { return static_cast<double>(ticks) * 625.0 / 384.0 / 1.0e6; }

constexpr uint32_t kTargetSide = 2048U;
constexpr uint32_t kHalf = 1U << 20; // command memory per use
constexpr uint32_t kStampBytes = 16U; // DkCounter report: value, timestamp

struct Probe {
    DkDevice Device = nullptr;
    DkQueue Queue = nullptr;
    DkCmdBuf Cmd = nullptr;
    DkMemBlock CommandMemory = nullptr;
    DkMemBlock TargetMemory = nullptr;
    DkMemBlock Stamps = nullptr;
    DkMemBlock Readback = nullptr;
    DkImage Target{};
    DkImageView View{};
    uint32_t Uses = 0; // alternates the command memory half

    // A fresh list in the half not used last (the GPU is idle whenever this is called).
    void Begin() {
        dkCmdBufClear(Cmd);
        dkCmdBufAddMemory(Cmd, CommandMemory, (Uses++ & 1U) * kHalf, kHalf);
    }
    void Submit() {
        dkQueueSubmitCommands(Queue, dkCmdBufFinishList(Cmd));
        dkQueueFlush(Queue);
    }
    void Stamp(uint32_t index, bool top = false) {
        dkCmdBufReportCounter(Cmd, top ? DkCounter_TimestampPipelineTop : DkCounter_Timestamp,
                              dkMemBlockGetGpuAddr(Stamps) + index * kStampBytes);
    }
    int64_t Read(uint32_t index) const {
        uint64_t ticks = 0;
        std::memcpy(&ticks, static_cast<const uint8_t*>(dkMemBlockGetCpuAddr(Stamps)) + index * kStampBytes + 8U,
                    sizeof(ticks));
        return static_cast<int64_t>(ticks);
    }
    void BindFull() {
        dkCmdBufBindRenderTarget(Cmd, &View, nullptr);
        const DkScissor full = {0, 0, kTargetSide, kTargetSide};
        dkCmdBufSetScissors(Cmd, 0, &full, 1);
    }
    // GPU work: `clears` full clears of the target.
    void Work(uint32_t clears) {
        for (uint32_t i = 0; i < clears; ++i) {
            const float shade = static_cast<float>(i & 7U) / 8.0F;
            dkCmdBufClearColorFloat(Cmd, 0, DkColorMask_RGBA, shade, 0.25F, 1.0F - shade, 1.0F);
        }
    }
    bool Failed(const char* where) {
        if (!dkQueueIsInErrorState(Queue)) return false;
        Line("FAIL: the queue is in error state after %s", where);
        return true;
    }
};

bool Setup(Probe& p) {
    DkDeviceMaker deviceMaker;
    dkDeviceMakerDefaults(&deviceMaker);
    deviceMaker.cbDebug = &Debug;
    deviceMaker.flags = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginUpperLeft;
    p.Device = dkDeviceCreate(&deviceMaker);
    if (p.Device == nullptr) return false;

    // The port's queue settings (Deko3d::Device::Create).
    DkQueueMaker queueMaker;
    dkQueueMakerDefaults(&queueMaker, p.Device);
    queueMaker.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio | DkQueueFlags_DisableZcull;
    queueMaker.commandMemorySize = 1U << 20;
    queueMaker.flushThreshold = 128U << 10;
    queueMaker.perWarpScratchMemorySize = 16U << 10;
    p.Queue = dkQueueCreate(&queueMaker);
    if (p.Queue == nullptr) return false;

    DkMemBlockMaker blockMaker;
    dkMemBlockMakerDefaults(&blockMaker, p.Device, 2U * kHalf);
    blockMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    p.CommandMemory = dkMemBlockCreate(&blockMaker);
    dkMemBlockMakerDefaults(&blockMaker, p.Device, DK_MEMBLOCK_ALIGNMENT);
    blockMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    p.Stamps = dkMemBlockCreate(&blockMaker);
    dkMemBlockMakerDefaults(&blockMaker, p.Device, AlignUp(64U * 64U * 4U, DK_MEMBLOCK_ALIGNMENT));
    blockMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    p.Readback = dkMemBlockCreate(&blockMaker);
    if (p.CommandMemory == nullptr || p.Stamps == nullptr || p.Readback == nullptr) return false;
    std::memset(dkMemBlockGetCpuAddr(p.Stamps), 0, DK_MEMBLOCK_ALIGNMENT);

    DkImageLayoutMaker layoutMaker;
    dkImageLayoutMakerDefaults(&layoutMaker, p.Device);
    layoutMaker.flags = DkImageFlags_UsageRender;
    layoutMaker.format = DkImageFormat_RGBA8_Unorm;
    layoutMaker.dimensions[0] = kTargetSide;
    layoutMaker.dimensions[1] = kTargetSide;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &layoutMaker);
    const uint32_t size =
        AlignUp(static_cast<uint32_t>(dkImageLayoutGetSize(&layout)), dkImageLayoutGetAlignment(&layout));
    dkMemBlockMakerDefaults(&blockMaker, p.Device, AlignUp(size, DK_MEMBLOCK_ALIGNMENT));
    blockMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    p.TargetMemory = dkMemBlockCreate(&blockMaker);
    if (p.TargetMemory == nullptr) return false;
    dkImageInitialize(&p.Target, &layout, p.TargetMemory, 0);
    dkImageViewDefaults(&p.View, &p.Target);

    DkCmdBufMaker cmdMaker;
    dkCmdBufMakerDefaults(&cmdMaker, p.Device);
    p.Cmd = dkCmdBufCreate(&cmdMaker);
    return p.Cmd != nullptr;
}

void Teardown(Probe& p) {
    if (p.Queue != nullptr) dkQueueWaitIdle(p.Queue);
    if (p.Cmd != nullptr) dkCmdBufDestroy(p.Cmd);
    if (p.Queue != nullptr) dkQueueDestroy(p.Queue);
    if (p.TargetMemory != nullptr) dkMemBlockDestroy(p.TargetMemory);
    if (p.Readback != nullptr) dkMemBlockDestroy(p.Readback);
    if (p.Stamps != nullptr) dkMemBlockDestroy(p.Stamps);
    if (p.CommandMemory != nullptr) dkMemBlockDestroy(p.CommandMemory);
    if (p.Device != nullptr) dkDeviceDestroy(p.Device);
    p = Probe{};
}

// 1. A render target and a scissor from an earlier list apply to a later one.
void TestState(Probe& p) {
    p.Begin();
    p.BindFull();
    dkCmdBufClearColorFloat(p.Cmd, 0, DkColorMask_RGBA, 0.0F, 0.0F, 0.0F, 1.0F);
    const DkScissor box = {16, 16, 32, 32}; // centred in the 64x64 corner read back below
    dkCmdBufSetScissors(p.Cmd, 0, &box, 1);
    p.Submit(); // the target and the scissor stay behind in the GPU
    dkCmdBufClearColorFloat(p.Cmd, 0, DkColorMask_RGBA, 1.0F, 0.0F, 0.0F, 1.0F);
    p.Submit();
    dkCmdBufBarrier(p.Cmd, DkBarrier_Full, 0);
    const DkImageRect rect = {0, 0, 0, 64, 64, 1};
    const DkCopyBuf destination = {dkMemBlockGetGpuAddr(p.Readback), 0, 0};
    dkCmdBufCopyImageToBuffer(p.Cmd, &p.View, &rect, &destination, 0);
    dkCmdBufBarrier(p.Cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    p.Submit();
    dkQueueWaitIdle(p.Queue);
    if (p.Failed("the state test")) return;
    const auto* pixels = static_cast<const uint8_t*>(dkMemBlockGetCpuAddr(p.Readback));
    const auto at = [&](uint32_t x, uint32_t y) { return pixels + (static_cast<size_t>(y) * 64U + x) * 4U; };
    const uint8_t* inside = at(32, 32);
    const uint8_t* outside = at(4, 4);
    const uint8_t* outside2 = at(60, 60);
    const bool ok = inside[0] > 200U && inside[1] < 50U && inside[2] < 50U && outside[0] < 50U && outside2[0] < 50U;
    Line("1 state across lists: %s (inside %u,%u,%u; outside %u,%u,%u and %u,%u,%u)", ok ? "OK" : "FAIL", inside[0],
         inside[1], inside[2], outside[0], outside[1], outside[2], outside2[0], outside2[1], outside2[2]);
}

// GPU time of `clears` full clears (bottom stamps around them), in ms.
double MeasureWork(Probe& p, uint32_t clears) {
    p.Begin();
    p.BindFull();
    p.Stamp(0);
    p.Work(clears);
    p.Stamp(1);
    p.Submit();
    dkQueueWaitIdle(p.Queue);
    return TicksToMs(p.Read(1) - p.Read(0));
}

// 2. Two parts with a CPU sleep between their submits: the GPU's wait as the
// port's Idle mark measures it. sleepMs 0: the second part is queued at once.
void TestIdle(Probe& p, uint32_t clears, uint32_t sleepMs) {
    p.Begin();
    p.BindFull();
    p.Stamp(0);
    p.Work(clears);
    p.Stamp(1); // end of part 1's work
    const uint64_t cpuBegin = NowNs();
    p.Submit();
    if (sleepMs != 0U) svcSleepThread(static_cast<int64_t>(sleepMs) * 1000000LL);
    p.Stamp(2); // the Idle mark: first thing in part 2
    p.BindFull(); // (test 1 is about the state; the timing tests set theirs again)
    p.Work(clears);
    p.Stamp(3);
    p.Submit();
    const double cpuGapMs = static_cast<double>(NowNs() - cpuBegin) / 1.0e6;
    dkQueueWaitIdle(p.Queue);
    if (p.Failed("the idle test")) return;
    Line("2 parts, CPU gap %.2f ms between the submits: part 1 %.2f ms, wait %.2f ms, part 2 %.2f ms", cpuGapMs,
         TicksToMs(p.Read(1) - p.Read(0)), TicksToMs(p.Read(2) - p.Read(1)), TicksToMs(p.Read(3) - p.Read(2)));
}

// 3. A top-of-pipeline stamp in a list submitted right behind busy work,
// against the bottom stamp at the end of that work.
// With `barrier` a full barrier is recorded before the bottom stamp, as the
// renderer does before its scanout: the top stamp of the next list should
// then never come before the bottom stamp (late_scene_frames relies on it).
void TestTopBottom(Probe& p, uint32_t clears, uint32_t sleepMs, bool barrier) {
    p.Begin();
    p.BindFull();
    p.Stamp(0);
    p.Work(clears);
    if (barrier) dkCmdBufBarrier(p.Cmd, DkBarrier_Full, DkInvalidateFlags_Image);
    p.Stamp(1); // bottom: the end of the work
    p.Submit();
    if (sleepMs != 0U) svcSleepThread(static_cast<int64_t>(sleepMs) * 1000000LL);
    p.Stamp(2, true); // top: first thing in the next list
    p.BindFull();
    p.Work(1);
    p.Stamp(3);
    p.Submit();
    dkQueueWaitIdle(p.Queue);
    if (p.Failed("the top/bottom test")) return;
    Line("3 top stamp of the next list minus bottom stamp of the work (%.2f ms of work, CPU sleep %u ms%s): %+.3f ms",
         TicksToMs(p.Read(1) - p.Read(0)), sleepMs, barrier ? ", full barrier before the bottom stamp" : "",
         TicksToMs(p.Read(2) - p.Read(1)));
}

// 4. CPU time of one finish-list + submit + flush (a list with one stamp).
void TestSubmitCost(Probe& p) {
    p.Begin();
    p.BindFull();
    constexpr uint32_t kLists = 200U;
    uint64_t total = 0, worst = 0;
    for (uint32_t i = 0; i < kLists; ++i) {
        p.Stamp(4);
        const uint64_t begin = NowNs();
        p.Submit();
        const uint64_t ns = NowNs() - begin;
        total += ns;
        if (ns > worst) worst = ns;
        if ((i & 15U) == 15U) {
            dkQueueWaitIdle(p.Queue);
            p.Begin(); // keeps the control memory of these lists inside one chunk
            p.BindFull();
        }
    }
    dkQueueWaitIdle(p.Queue);
    if (p.Failed("the submit cost test")) return;
    Line("4 submit (finish list, submit, flush): mean %.1f us, worst %.1f us over %u lists",
         static_cast<double>(total) / kLists / 1000.0, static_cast<double>(worst) / 1000.0, kLists);
}

// 5. Heap growth per frame with `lists` submitted lists between two dkCmdBufClear.
void TestControlMemory(Probe& p, uint32_t lists) {
    constexpr uint32_t kFrames = 1000U;
    dkQueueWaitIdle(p.Queue);
    const struct mallinfo before = mallinfo();
    for (uint32_t frame = 0; frame < kFrames; ++frame) {
        p.Begin();
        for (uint32_t i = 0; i < lists; ++i) {
            p.Stamp(5);
            dkQueueSubmitCommands(p.Queue, dkCmdBufFinishList(p.Cmd));
            if ((i & 7U) == 7U) dkQueueFlush(p.Queue);
        }
        dkQueueFlush(p.Queue);
        dkQueueWaitIdle(p.Queue); // the command memory half is reused two frames later
    }
    const struct mallinfo after = mallinfo();
    if (p.Failed("the control memory test")) return;
    const long growth = static_cast<long>(after.uordblks) - static_cast<long>(before.uordblks);
    Line("5 %3u lists per frame, %u frames: heap in use %+ld bytes (%+.1f per frame)", lists, kFrames, growth,
         static_cast<double>(growth) / kFrames);
}

} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    std::remove("sdmc:/switch/sm3dl/logs/dk3parts.txt");
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
    Line("dk3parts: probe of submits inside a frame (%s)", docked ? "docked" : "handheld");
    Probe probe;
    if (!Setup(probe)) {
        Line("FAIL: setup (device %p queue %p)", static_cast<void*>(probe.Device), static_cast<void*>(probe.Queue));
    } else {
        TestState(probe);
        // Work that takes the GPU about 10 ms: calibrated from 4 clears.
        const double four = MeasureWork(probe, 4U);
        uint32_t clears = 8U;
        if (four > 0.05) {
            const double wanted = 10.0 / (four / 4.0);
            clears = wanted < 2.0 ? 2U : wanted > 400.0 ? 400U : static_cast<uint32_t>(wanted);
        }
        Line("  work: 4 full clears of %ux%u take the GPU %.3f ms; using %u clears per part (%.2f ms measured)",
             kTargetSide, kTargetSide, four, clears, MeasureWork(probe, clears));
        TestIdle(probe, clears, 0U);
        TestIdle(probe, clears, 5U);
        TestIdle(probe, clears, 30U);
        TestTopBottom(probe, clears, 0U, false);
        TestTopBottom(probe, clears, 30U, false);
        TestTopBottom(probe, clears, 0U, true);
        TestTopBottom(probe, clears, 30U, true);
        TestSubmitCost(probe);
        TestControlMemory(probe, 2U);
        TestControlMemory(probe, 12U);
        TestControlMemory(probe, 40U);
        TestControlMemory(probe, 100U);
        Line("how to read it: 1 must be OK. 2: the wait is about the CPU gap minus part 1 (0 when the gap is");
        Line("shorter than part 1), and part 2 equals part 1. 3: without the barrier the top stamp may run");
        Line("ahead of the pipeline at sleep 0 (negative); with the barrier it must be 0 or a little above at");
        Line("sleep 0 and about 30 minus the work at sleep 30 (late_scene_frames reads that gap). 5: 0 per");
        Line("frame at 2 and 12 lists; growth at 40 or 100 lists is deko3d's control memory not being put back.");
    }
    Teardown(probe);
    Line("done");

    // The report on the screen; Plus (or 20 seconds) ends the program.
    consoleInit(nullptr);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    std::printf("%s\nThe same text is in sdmc:/switch/sm3dl/logs/dk3parts.txt.\nPress + to leave.\n", gReport.c_str());
    const uint64_t shown = NowNs();
    while (appletMainLoop() && NowNs() - shown < 20000000000ULL) {
        padUpdate(&pad);
        if ((padGetButtonsDown(&pad) & HidNpadButton_Plus) != 0U) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 0;
}
