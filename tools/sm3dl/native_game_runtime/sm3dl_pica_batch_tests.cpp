#include "sm3dl_pica_batch.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void Fail(std::string_view message) {
    std::cerr << "sm3dl_pica_batch_tests: " << message << '\n';
    std::exit(1);
}

void Require(bool condition, std::string_view message) {
    if (!condition) {
        Fail(message);
    }
}

class RecordingSink final : public Sm3dlNativeGame::Sm3dlSm3dlPicaBatchSink {
  public:
    bool SubmitDraw(Sm3dlNativeGame::Sm3dlPicaDrawSubmission& draw, std::string*) override {
        Events.push_back("draw:" + std::to_string(draw.Id));
        return true;
    }

    bool SubmitDisplayTransfer(const Sm3dlNativeGame::Sm3dlPicaDisplayTransferSubmission& transfer,
                               std::string*) override {
        Events.push_back("transfer:" + std::to_string(transfer.CompletionId));
        return true;
    }

    bool SubmitMemoryFill(const Sm3dlNativeGame::Sm3dlPicaMemoryFillSubmission& fill, std::string*) override {
        Events.push_back("fill:" + std::to_string(fill.CompletionId));
        return true;
    }

    bool QueueCompletion(std::uint64_t completionId, Sm3dlNativeGame::Sm3dlPicaInterruptId, std::string*) override {
        Events.push_back("complete:" + std::to_string(completionId));
        return true;
    }

    std::vector<std::string> Events;
};

} // namespace

int main() {
    using namespace Sm3dlNativeGame;
    Sm3dlPicaSubmissionBatch batch;
    batch.Draws = { { 1U, Sm3dlPicaDrawPacket{} }, { 2U, Sm3dlPicaDrawPacket{} } };
    batch.Completions = {
        { 12U, 1U, Sm3dlPicaInterruptId::P3d },
        { 15U, 2U, Sm3dlPicaInterruptId::P3d },
    };
    batch.DisplayTransfers = {
        { 10U, 0U, 0U, 0U, {}, true },
        { 13U, 1U, 0U, 0U, {}, true },
    };
    batch.MemoryFills = {
        { 11U, 1U, 0U, 0U, 0U, 0U, Sm3dlPicaInterruptId::Psc0 },
        { 0U, 2U, 0U, 0U, 0U, 0U, std::nullopt },
    };

    RecordingSink sink;
    Sm3dlSm3dlPicaBatchDispatcher dispatcher;
    std::string error;
    Require(dispatcher.Dispatch(std::move(batch), sink, &error), error);
    const std::vector<std::string> expected = {
        "transfer:10", "complete:10", "fill:11", "complete:11", "draw:1",      "complete:12",
        "transfer:13", "complete:13", "fill:0",  "draw:2",      "complete:15",
    };
    Require(sink.Events == expected, "CTR fill/draw/transfer/completion ordering changed");
    Require(dispatcher.LastSubmittedDrawId() == 2U && dispatcher.Stats().Batches == 1U &&
                dispatcher.Stats().Draws == 2U && dispatcher.Stats().DisplayTransfers == 2U &&
                dispatcher.Stats().MemoryFills == 2U && dispatcher.Stats().Completions == 5U,
            "batch accounting is inconsistent");

    Sm3dlPicaSubmissionBatch continuation;
    continuation.DisplayTransfers = {
        { 16U, 2U, 0U, 0U, {}, true },
    };
    Require(dispatcher.Dispatch(std::move(continuation), sink, &error) &&
                sink.Events[sink.Events.size() - 2U] == "transfer:16" && sink.Events.back() == "complete:16",
            "cross-batch draw dependency was not retained");

    Sm3dlSm3dlPicaBatchDispatcher invalidDispatcher;
    Sm3dlPicaSubmissionBatch invalid;
    invalid.Completions = {
        { 1U, 99U, Sm3dlPicaInterruptId::P3d },
    };
    Require(!invalidDispatcher.Dispatch(std::move(invalid), sink, &error) && invalidDispatcher.IsFaulted() &&
                !error.empty(),
            "orphan completion did not fault before submission");
    return 0;
}
