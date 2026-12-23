// A title that draws both screens into one color target and leaves one of them
// without a draw (a fade, a black screen): its clear must still come before its
// display transfer, or that screen shows the other one's picture.
#include "sm3dl_native_pica_presentation_scheduler.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace Sm3dlNativeGame;

namespace {

constexpr uint32_t kTarget = 0x18000000U;
constexpr uint32_t kTargetEnd = 0x18080000U;
constexpr uint32_t kTopOutput = 0x23427500U;
constexpr uint32_t kBottomOutput = 0x23532F00U;

void Require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "sm3dl_native_pica_fill_order_tests: " << message << '\n';
        std::exit(1);
    }
}

// The shared target holds one letter: what was last written to it.
class ScreenBackend final : public Sm3dl::Renderer::PicaRenderBackend {
  public:
    std::string Target = "?";
    std::string Top = "?";
    std::string Bottom = "?";

    bool UsesPicaCompositionSequence() const noexcept override { return false; }
    bool SubmitPicaDraw(const Sm3dl::Renderer::PicaDrawView& draw, std::string*) override {
        Target = "draw" + std::to_string(draw.SubmissionId);
        return true;
    }
    bool SubmitPicaMemoryFill(const Sm3dl::Renderer::PicaMemoryFillView& fill, std::string*) override {
        if (fill.StartPhysicalAddress == kTarget) Target = "clear";
        return true;
    }
    bool SubmitPicaDisplayTransfer(const Sm3dl::Renderer::PicaDisplayTransferView& transfer,
                                   std::string*) override {
        if (!transfer.Present) (transfer.OutputPhysicalAddress == kTopOutput ? Top : Bottom) = Target;
        return true;
    }
    bool ClearPicaRenderTarget(uint64_t, uint32_t, std::string*) override { return true; }
};

struct Guest {
    Sm3dlPicaPresentationScheduler Scheduler;
    ScreenBackend Backend;
    uint64_t NextDraw = 1U;
    uint64_t NextCompletion = 1U;
    uint64_t Presentation = 0U;
    Sm3dlPicaDisplayTransferSubmission LastTop;

    // As Sm3dlNativePicaSubmissionQueue numbers them: the color fill has no
    // interrupt of its own, the depth fill of the same command does.
    void Clear() {
        Sm3dlPicaMemoryFillSubmission color;
        color.BeforeDrawSubmissionId = NextDraw;
        color.StartPhysicalAddress = kTarget;
        color.EndPhysicalAddress = kTargetEnd;
        color.Control = 0x201U;
        color.BeforeCompletionId = NextCompletion;
        Scheduler.Capture(color);
        auto depth = color;
        depth.StartPhysicalAddress = 0x18300000U;
        depth.EndPhysicalAddress = 0x18380000U;
        depth.CompletionId = NextCompletion++;
        depth.Interrupt = Sm3dlPicaInterruptId::Psc0;
        depth.BeforeCompletionId = NextCompletion;
        Scheduler.Capture(depth);
    }
    void Draw(float height) {
        Sm3dlPicaVulkanDrawPlan plan;
        plan.SubmissionId = NextDraw++;
        plan.VertexCount = 3U;
        plan.State.Framebuffer.ColorPhysicalAddress = kTarget;
        plan.State.Framebuffer.DepthPhysicalAddress = 0x18300000U;
        plan.State.Framebuffer.Width = 256U;
        plan.State.Framebuffer.Height = 512U;
        plan.State.Framebuffer.ColorWriteEnabled = true;
        plan.State.Viewport.HalfWidth = 120.0F;
        plan.State.Viewport.HalfHeight = height / 2.0F;
        Scheduler.Capture(std::move(plan));
    }
    Sm3dlPicaDisplayTransferSubmission Copy(uint32_t output, uint32_t height) {
        Sm3dlPicaDisplayTransferSubmission transfer;
        transfer.CompletionId = NextCompletion++;
        transfer.AfterDrawSubmissionId = NextDraw - 1U;
        transfer.InputPhysicalAddress = kTarget;
        transfer.OutputPhysicalAddress = output;
        transfer.Transfer.InputSize = (512U << 16U) | 256U;
        transfer.Transfer.OutputSize = (height << 16U) | 240U;
        Scheduler.Capture(transfer);
        return transfer;
    }
    void TopScreen(bool draws) {
        Clear();
        if (draws) Draw(400.0F);
        LastTop = Copy(kTopOutput, 400U);
    }
    void BottomScreen(bool draws) {
        Clear();
        if (draws) Draw(320.0F);
        (void)Copy(kBottomOutput, 320U);
    }
    void Present() {
        std::string error;
        const uint32_t outputs[] = {kTopOutput};
        Scheduler.BeginPresentation(++Presentation);
        for (auto& frame : Scheduler.FinishFrames(LastTop, outputs)) {
            Sm3dlPicaVisualFrameViewSample sample;
            Require(ViewSm3dlPicaVisualFrame(frame, sample), "no view of a finished frame");
            const bool executed = Scheduler.Execute(
                Backend, sample, 2U, Sm3dlPicaPresentationExecutionKind::CurrentFrame, true, &error);
            Require(executed, "execute failed: " + error);
        }
    }
};

// presentAfter: which screen's copy the host refresh falls behind.
void TestUndrawnBottom(bool presentAfterTop) {
    Guest guest;
    guest.TopScreen(true);
    guest.BottomScreen(true);
    guest.Present();
    guest.TopScreen(true);  // draw3
    if (presentAfterTop) guest.Present();
    guest.BottomScreen(false);
    if (!presentAfterTop) guest.Present();
    guest.TopScreen(true);  // draw4
    guest.BottomScreen(false);
    guest.Present();
    Require(guest.Backend.Top == "draw4", "top shows " + guest.Backend.Top);
    Require(guest.Backend.Bottom == "clear", "undrawn bottom shows " + guest.Backend.Bottom);
}

void TestUndrawnTop() {
    Guest guest;
    guest.TopScreen(true);
    guest.BottomScreen(true);
    guest.Present();
    guest.TopScreen(false);
    guest.BottomScreen(true);  // draw3
    guest.Present();
    Require(guest.Backend.Top == "clear", "undrawn top shows " + guest.Backend.Top);
}

// Two guest frames behind one host refresh.
void TestSuperseded() {
    Guest guest;
    for (int frame = 0; frame < 3; ++frame) {
        guest.TopScreen(true);
        guest.BottomScreen(false);
    }
    guest.Present();
    Require(guest.Backend.Top == "draw3", "top shows " + guest.Backend.Top);
    Require(guest.Backend.Bottom == "clear", "undrawn bottom shows " + guest.Backend.Bottom);
}

// The guest copies the top screen twice with no draw between (a fade), so both
// copies go out with one visual frame. When the host then selects the second,
// the guest already draws its next frame into the shared target: that work must
// wait for its own copy, not go out with the old one and leave every later
// frame a copy behind (seen after a door, with one refresh per host frame).
void TestCopiedTwice() {
    Guest guest;
    guest.BottomScreen(true);
    guest.TopScreen(true);  // draw2
    const auto first = guest.LastTop;
    const auto second = guest.Copy(kTopOutput, 400U);
    guest.LastTop = first;
    guest.Present();
    Require(guest.Backend.Top == "draw2", "top shows " + guest.Backend.Top);
    auto shown = second;
    for (uint64_t frame = 0U; frame < 3U; ++frame) {
        guest.BottomScreen(true);
        guest.LastTop = shown;
        guest.Present();
        const std::string expected = "draw" + std::to_string(2U + 2U * frame);
        Require(guest.Backend.Top == expected, "top shows " + guest.Backend.Top + ", not " + expected);
        guest.TopScreen(true);
        shown = guest.LastTop;
    }
}

// A screen with draws is unchanged.
void TestDrawn() {
    Guest guest;
    for (int frame = 0; frame < 3; ++frame) {
        guest.TopScreen(true);
        guest.BottomScreen(true);
        guest.Present();
    }
    Require(guest.Backend.Top == "draw5", "top shows " + guest.Backend.Top);
    Require(guest.Backend.Bottom == "draw6" || guest.Backend.Bottom == "draw4",
            "bottom shows " + guest.Backend.Bottom);
}

} // namespace

int main() {
    TestDrawn();
    TestUndrawnBottom(false);
    TestUndrawnBottom(true);
    TestUndrawnTop();
    TestSuperseded();
    TestCopiedTwice();
    std::cout << "sm3dl_native_pica_fill_order_tests: ok\n";
    return 0;
}
