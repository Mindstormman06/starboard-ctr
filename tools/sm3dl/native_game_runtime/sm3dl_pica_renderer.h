#pragma once

#include "sm3dl/renderer/pica_render_backend.h"
#include "sm3dl_native_pica_vulkan_plan.h"
#include "sm3dl_pica_batch.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace Sm3dlNativeGame {

class Sm3dlSm3dlPicaHost;

struct Sm3dlSm3dlPicaRendererOptions {
    std::uint64_t RenderTargetNamespace = 0U;
    std::function<bool(const Sm3dlPicaDisplayTransferSubmission&)> ShouldPresentTransfer;
};

// Title adapter from ordered native PICA work to the common 3DS renderer
// contract. The backend may be Vulkan, OpenGL, or a conformance backend.
class Sm3dlSm3dlPicaRenderer final : public Sm3dlSm3dlPicaBatchSink {
  public:
    using InterruptPublisher = std::function<bool(Sm3dlPicaInterruptId, std::string*)>;

    Sm3dlSm3dlPicaRenderer(Sm3dl::Renderer::PicaRenderBackend& backend, InterruptPublisher publishInterrupt,
                              Sm3dlSm3dlPicaRendererOptions options = {});
    Sm3dlSm3dlPicaRenderer(Sm3dl::Renderer::PicaRenderBackend& backend, Sm3dlSm3dlPicaHost& host,
                              Sm3dlSm3dlPicaRendererOptions options = {});

    bool Consume(Sm3dlPicaSubmissionBatch batch, std::string* error = nullptr);
    bool DrainPending(std::string* error = nullptr);
    bool PollCompletions(std::string* error = nullptr);

    std::size_t PendingCompletionCount() const noexcept;
    std::uint64_t RetainedScanoutPresentationCount() const noexcept;
    const Sm3dlSm3dlPicaBatchStats& Stats() const noexcept;

  private:
    bool SubmitDraw(Sm3dlPicaDrawSubmission& draw, std::string* error) override;
    bool SubmitDisplayTransfer(const Sm3dlPicaDisplayTransferSubmission& transfer, std::string* error) override;
    bool SubmitMemoryFill(const Sm3dlPicaMemoryFillSubmission& fill, std::string* error) override;
    bool QueueCompletion(std::uint64_t completionId, Sm3dlPicaInterruptId interrupt, std::string* error) override;
    bool PresentConfiguredScanout(std::string* error);

    Sm3dl::Renderer::PicaRenderBackend& mBackend;
    Sm3dlSm3dlPicaHost* mSourceHost = nullptr;
    InterruptPublisher mPublishInterrupt;
    Sm3dlSm3dlPicaRendererOptions mOptions;
    Sm3dlSm3dlPicaBatchDispatcher mDispatcher;
    Sm3dlPicaVulkanShaderSourceCache mShaderCache;
    std::unordered_map<std::uint32_t, Sm3dlPicaDisplayTransferSubmission> mDisplayTransfersByOutput;
    std::optional<std::uint32_t> mPresentedOutputDuringConsume;
    std::uint64_t mRetainedScanoutPresentationCount = 0U;
    std::unordered_map<std::uint64_t, Sm3dlPicaInterruptId> mPendingCompletions;
    std::deque<Sm3dlPicaInterruptId> mReadyInterrupts;
};

} // namespace Sm3dlNativeGame
