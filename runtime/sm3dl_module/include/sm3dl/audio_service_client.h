#ifndef SM3DL_AUDIO_SERVICE_CLIENT_H
#define SM3DL_AUDIO_SERVICE_CLIENT_H

#include "sm3dl/service_abi.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace sm3dl::module {

struct AudioSubmissionResultV1 {
  std::uint32_t acceptedFrameCount = 0U;
  std::uint32_t queuedFrameCount = 0U;
};

class AudioServiceClientV1 final {
public:
  explicit AudioServiceClientV1(const Sm3dlHostApiV1 *host);

  [[nodiscard]] bool IsAvailable() const noexcept;

  Sm3dlModuleStatusV1
  SubmitInterleavedS16(std::uint32_t streamId, std::uint32_t channelCount,
                       std::uint32_t sampleRateHz,
                       std::span<const std::int16_t> samples,
                       AudioSubmissionResultV1 *result);
  Sm3dlModuleStatusV1 SubmitInterleavedF32(std::uint32_t streamId,
                                              std::uint32_t channelCount,
                                              std::uint32_t sampleRateHz,
                                              std::span<const float> samples,
                                              AudioSubmissionResultV1 *result);
  Sm3dlModuleStatusV1 SetStreamState(std::uint32_t streamId,
                                        Sm3dlAudioStreamStateV1 state);

private:
  Sm3dlModuleStatusV1
  SubmitPcm(std::uint32_t streamId, Sm3dlAudioSampleFormatV1 sampleFormat,
            std::uint32_t channelCount, std::uint32_t sampleRateHz,
            std::uint32_t frameCount, std::span<const std::uint8_t> samples,
            AudioSubmissionResultV1 *result);
  Sm3dlModuleStatusV1 Invoke(std::uint32_t operation,
                                std::span<const std::uint8_t> request,
                                std::span<std::uint8_t> response,
                                std::size_t *responseSize) const;

  Sm3dlHostApiV1 mHost{};
  bool mAvailable = false;
};

} // namespace sm3dl::module

#endif
