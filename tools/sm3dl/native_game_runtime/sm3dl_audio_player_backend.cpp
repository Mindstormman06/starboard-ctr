#include "sm3dl_audio_player_backend.h"

#include "ship/audio/AudioPlayer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace Sm3dlNativeGame {

Sm3dlAudioPlayerBackend::Sm3dlAudioPlayerBackend(
    std::shared_ptr<Ship::AudioPlayer> player)
    : mPlayer(std::move(player)) {}

Sm3dlModuleStatusV1 Sm3dlAudioPlayerBackend::SubmitPcm(
    const sm3dl::module::AudioPcmSubmissionV1 &submission,
    std::uint32_t *acceptedFrameCount, std::uint32_t *queuedFrameCount) {
  if (acceptedFrameCount == nullptr || queuedFrameCount == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  *acceptedFrameCount = 0U;
  *queuedFrameCount = 0U;
  if (submission.streamId != 0U ||
      submission.sampleFormat != SM3DL_AUDIO_S16_V1 ||
      submission.channelCount != 2U || submission.frameCount == 0U ||
      submission.samples.size() !=
          static_cast<std::size_t>(submission.frameCount) * 2U *
              sizeof(std::int16_t)) {
    return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
  }
  if (mPlayer == nullptr || !mPlayer->IsInitialized() ||
      submission.sampleRateHz !=
          static_cast<std::uint32_t>(mPlayer->GetSampleRate())) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  if (mState != SM3DL_AUDIO_STREAM_PLAYING_V1) {
    return SM3DL_MODULE_SERVICE_BUSY_V1;
  }

  mPlayer->Play(submission.samples.data(), submission.samples.size());
  const int32_t buffered = std::max(mPlayer->Buffered(), 0);
  const std::uint32_t queued = static_cast<std::uint32_t>(
      std::min<int64_t>(buffered, std::numeric_limits<std::uint32_t>::max()));
  *acceptedFrameCount = submission.frameCount;
  *queuedFrameCount = queued;
  ++mStats.Submissions;
  mStats.AcceptedFrames += submission.frameCount;
  mStats.AcceptedBytes += submission.samples.size();
  mStats.LastQueuedFrames = queued;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1
Sm3dlAudioPlayerBackend::SetStreamState(std::uint32_t streamId,
                                           Sm3dlAudioStreamStateV1 state) {
  if (streamId != 0U || state > SM3DL_AUDIO_STREAM_PAUSED_V1) {
    return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
  }
  if (mPlayer == nullptr || !mPlayer->IsInitialized()) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  if (state == SM3DL_AUDIO_STREAM_STOPPED_V1) {
    mPlayer->Flush();
  }
  mState = state;
  ++mStats.StateChanges;
  return SM3DL_MODULE_OK_V1;
}

const Sm3dlAudioPlayerStats &
Sm3dlAudioPlayerBackend::Stats() const noexcept {
  return mStats;
}

} // namespace Sm3dlNativeGame
