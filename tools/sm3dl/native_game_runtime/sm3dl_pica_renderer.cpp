#include "sm3dl_pica_renderer.h"

#include "sm3dl_native_pica_vulkan_bridge.h"
#include "sm3dl_pica_host.h"

#include <array>
#include <utility>

namespace Sm3dlNativeGame {
namespace {

bool Fail(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

Sm3dlSm3dlPicaRendererOptions BindHostScanout(
    Sm3dlSm3dlPicaHost& host,
    Sm3dlSm3dlPicaRendererOptions options) {
    if (!options.ShouldPresentTransfer) {
        options.ShouldPresentTransfer = [&host](const auto& transfer) {
            return host.Scanout().ShouldPresent(
                0U, transfer.Transfer.OutputAddress);
        };
    }
    return options;
}

} // namespace

Sm3dlSm3dlPicaRenderer::Sm3dlSm3dlPicaRenderer(Sm3dl::Renderer::PicaRenderBackend& backend,
                                                     InterruptPublisher publishInterrupt,
                                                     Sm3dlSm3dlPicaRendererOptions options)
    : mBackend(backend), mPublishInterrupt(std::move(publishInterrupt)), mOptions(std::move(options)) {
}

Sm3dlSm3dlPicaRenderer::Sm3dlSm3dlPicaRenderer(Sm3dl::Renderer::PicaRenderBackend& backend,
                                                     Sm3dlSm3dlPicaHost& host,
                                                     Sm3dlSm3dlPicaRendererOptions options)
    : Sm3dlSm3dlPicaRenderer(
          backend,
          [&host](Sm3dlPicaInterruptId interrupt, std::string*) {
              host.PublishCompletedInterrupt(interrupt);
              return true;
          },
          BindHostScanout(host, std::move(options))) {
    mSourceHost = &host;
}

bool Sm3dlSm3dlPicaRenderer::Consume(Sm3dlPicaSubmissionBatch batch, std::string* error) {
    if (!mPublishInterrupt) {
        return Fail(error, "PICA renderer has no interrupt publisher");
    }
    mPresentedOutputDuringConsume.reset();
    if (!PollCompletions(error) || !mDispatcher.Dispatch(std::move(batch), *this, error)) {
        return false;
    }
    return PresentConfiguredScanout(error) && PollCompletions(error);
}

bool Sm3dlSm3dlPicaRenderer::DrainPending(std::string* error) {
    if (mSourceHost == nullptr) {
        return Fail(error, "PICA renderer has no module host source");
    }
    return Consume(mSourceHost->TakePendingBatch(), error);
}

bool Sm3dlSm3dlPicaRenderer::PollCompletions(std::string* error) {
    for (const std::uint64_t completionId : mBackend.TakePicaCompletions()) {
        const auto found = mPendingCompletions.find(completionId);
        if (found == mPendingCompletions.end()) {
            return Fail(error, "renderer returned an unknown PICA completion ID");
        }
        mReadyInterrupts.push_back(found->second);
        mPendingCompletions.erase(found);
    }
    while (!mReadyInterrupts.empty()) {
        if (!mPublishInterrupt(mReadyInterrupts.front(), error)) {
            return false;
        }
        mReadyInterrupts.pop_front();
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::size_t Sm3dlSm3dlPicaRenderer::PendingCompletionCount() const noexcept {
    return mPendingCompletions.size() + mReadyInterrupts.size();
}

std::uint64_t Sm3dlSm3dlPicaRenderer::RetainedScanoutPresentationCount() const noexcept {
    return mRetainedScanoutPresentationCount;
}

const Sm3dlSm3dlPicaBatchStats& Sm3dlSm3dlPicaRenderer::Stats() const noexcept {
    return mDispatcher.Stats();
}

bool Sm3dlSm3dlPicaRenderer::SubmitDraw(Sm3dlPicaDrawSubmission& draw, std::string* error) {
    Sm3dlPicaVulkanDrawPlan plan;
    return BuildSm3dlPicaVulkanDrawPlanAndConsumeResources(draw, plan, error, &mShaderCache) &&
           SubmitSm3dlPicaVulkanDrawPlan(mBackend, plan, error, mOptions.RenderTargetNamespace);
}

bool Sm3dlSm3dlPicaRenderer::SubmitDisplayTransfer(const Sm3dlPicaDisplayTransferSubmission& transfer,
                                                      std::string* error) {
    const bool present = mOptions.ShouldPresentTransfer && mOptions.ShouldPresentTransfer(transfer);
    // Real ordered execution: a raw copy that still owes the guest its bytes
    // materializes here; a restored or replayed transfer never does.
    const bool materializeGuest =
        transfer.Transfer.TextureCopyBytes != 0U && transfer.SignalInterrupt;
    if (!SubmitSm3dlPicaVulkanDisplayTransfer(mBackend, transfer, present, error,
                                              mOptions.RenderTargetNamespace,
                                              materializeGuest)) {
        return false;
    }
    mDisplayTransfersByOutput.insert_or_assign(transfer.Transfer.OutputAddress, transfer);
    if (present) {
        mPresentedOutputDuringConsume = transfer.Transfer.OutputAddress;
    }
    return true;
}

bool Sm3dlSm3dlPicaRenderer::PresentConfiguredScanout(std::string* error) {
    if (mSourceHost == nullptr || mSourceHost->Scanout().LcdForceBlack()) {
        return true;
    }
    const auto framebuffer = mSourceHost->Scanout().Framebuffer(0U);
    if (!framebuffer.has_value()) {
        return true;
    }
    const std::array<std::uint32_t, 2> addresses{ framebuffer->addressLeft, framebuffer->addressRight };
    for (const std::uint32_t address : addresses) {
        if (address == 0U || mPresentedOutputDuringConsume == address) {
            continue;
        }
        const auto transfer = mDisplayTransfersByOutput.find(address);
        if (transfer == mDisplayTransfersByOutput.end()) {
            continue;
        }
        if (!SubmitSm3dlPicaVulkanDisplayTransfer(mBackend, transfer->second, true, error,
                                                  mOptions.RenderTargetNamespace)) {
            return false;
        }
        mPresentedOutputDuringConsume = address;
        ++mRetainedScanoutPresentationCount;
        break;
    }
    return true;
}

bool Sm3dlSm3dlPicaRenderer::SubmitMemoryFill(const Sm3dlPicaMemoryFillSubmission& fill, std::string* error) {
    return SubmitSm3dlPicaVulkanMemoryFill(mBackend, fill, error, mOptions.RenderTargetNamespace);
}

bool Sm3dlSm3dlPicaRenderer::QueueCompletion(std::uint64_t completionId, Sm3dlPicaInterruptId interrupt,
                                                std::string* error) {
    if (completionId == 0U || mPendingCompletions.contains(completionId)) {
        return Fail(error, "PICA renderer completion ID is invalid or pending");
    }
    if (!mBackend.QueuePicaCompletion(completionId, error)) {
        return false;
    }
    mPendingCompletions.emplace(completionId, interrupt);
    return true;
}

} // namespace Sm3dlNativeGame
