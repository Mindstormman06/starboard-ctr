#pragma once

#include "sm3dl_native_pica_presentation_scheduler.h"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

struct Sm3dlPicaVisualReplayState {
    Sm3dlPicaPresentationSchedulerState Scheduler;
    Sm3dlPicaVisualContinuityTrackerState Continuity;
    std::optional<Sm3dlPicaVisualFrame> PreviousFrame;
    std::optional<Sm3dlPicaVisualFrame> LatestFrame;
    bool LatestTransitionContinuous = false;
    std::map<uint32_t, Sm3dlPicaDisplayTransferSubmission>
        DisplayTransfersByOutput;
    uint64_t LastSelectedTopTransferCompletionId = 0;
    uint64_t LastSubmittedDrawId = 0;
};

bool EncodeSm3dlPicaVisualReplayState(
    const Sm3dlPicaVisualReplayState& state,
    std::vector<uint8_t>& output, std::string* error = nullptr);

bool DecodeSm3dlPicaVisualReplayState(
    std::span<const uint8_t> bytes,
    Sm3dlPicaVisualReplayState& state, std::string* error = nullptr);

} // namespace Sm3dlNativeGame
