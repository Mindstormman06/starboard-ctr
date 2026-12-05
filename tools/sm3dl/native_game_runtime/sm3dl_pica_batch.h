#pragma once

#include "sm3dl_native_pica_submission.h"

#include <cstdint>
#include <string>

namespace Sm3dlNativeGame {

class Sm3dlSm3dlPicaBatchSink {
  public:
    virtual ~Sm3dlSm3dlPicaBatchSink() = default;
    virtual bool SubmitDraw(Sm3dlPicaDrawSubmission& draw, std::string* error) = 0;
    virtual bool SubmitDisplayTransfer(const Sm3dlPicaDisplayTransferSubmission& transfer, std::string* error) = 0;
    virtual bool SubmitMemoryFill(const Sm3dlPicaMemoryFillSubmission& fill, std::string* error) = 0;
    virtual bool QueueCompletion(std::uint64_t completionId, Sm3dlPicaInterruptId interrupt, std::string* error) = 0;
};

struct Sm3dlSm3dlPicaBatchStats {
    std::uint64_t Batches = 0U;
    std::uint64_t Draws = 0U;
    std::uint64_t DisplayTransfers = 0U;
    std::uint64_t MemoryFills = 0U;
    std::uint64_t Completions = 0U;
};

// Reconstructs the ordering encoded by the native CTR/GSP submission IDs.
// Rendering and guest-interrupt delivery remain responsibilities of the sink.
class Sm3dlSm3dlPicaBatchDispatcher final {
  public:
    bool Dispatch(Sm3dlPicaSubmissionBatch batch, Sm3dlSm3dlPicaBatchSink& sink, std::string* error = nullptr);
    void Reset() noexcept;

    bool IsFaulted() const noexcept;
    std::uint64_t LastSubmittedDrawId() const noexcept;
    const Sm3dlSm3dlPicaBatchStats& Stats() const noexcept;

  private:
    bool mFaulted = false;
    std::uint64_t mLastSubmittedDrawId = 0U;
    Sm3dlSm3dlPicaBatchStats mStats;
};

} // namespace Sm3dlNativeGame
