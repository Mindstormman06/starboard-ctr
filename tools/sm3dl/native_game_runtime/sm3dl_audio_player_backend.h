#pragma once

#include "sm3dl/audio_service_adapter.h"

#include <cstdint>
#include <memory>

namespace Ship {
class AudioPlayer;
}

namespace Sm3dlNativeGame {

struct Sm3dlAudioPlayerStats {
  std::uint64_t Submissions = 0U;
  std::uint64_t AcceptedFrames = 0U;
  std::uint64_t AcceptedBytes = 0U;
  std::uint64_t StateChanges = 0U;
  std::uint32_t LastQueuedFrames = 0U;
};

class Sm3dlAudioPlayerBackend final
    : public sm3dl::module::AudioServiceBackendV1 {
public:
  explicit Sm3dlAudioPlayerBackend(
      std::shared_ptr<Ship::AudioPlayer> player);

  Sm3dlModuleStatusV1
  SubmitPcm(const sm3dl::module::AudioPcmSubmissionV1 &submission,
            std::uint32_t *acceptedFrameCount,
            std::uint32_t *queuedFrameCount) override;
  Sm3dlModuleStatusV1
  SetStreamState(std::uint32_t streamId,
                 Sm3dlAudioStreamStateV1 state) override;

  [[nodiscard]] const Sm3dlAudioPlayerStats &Stats() const noexcept;

private:
  std::shared_ptr<Ship::AudioPlayer> mPlayer;
  Sm3dlAudioStreamStateV1 mState = SM3DL_AUDIO_STREAM_STOPPED_V1;
  Sm3dlAudioPlayerStats mStats;
};

} // namespace Sm3dlNativeGame
