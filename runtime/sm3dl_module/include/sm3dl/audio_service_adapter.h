#ifndef SM3DL_AUDIO_SERVICE_ADAPTER_H
#define SM3DL_AUDIO_SERVICE_ADAPTER_H

#include "sm3dl/service_abi.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace sm3dl::module {

struct AudioPcmSubmissionV1 {
  std::uint32_t streamId = 0U;
  Sm3dlAudioSampleFormatV1 sampleFormat = 0U;
  std::uint32_t channelCount = 0U;
  std::uint32_t sampleRateHz = 0U;
  std::uint32_t frameCount = 0U;
  std::span<const std::uint8_t> samples;
};

class AudioServiceBackendV1 {
public:
  virtual ~AudioServiceBackendV1() = default;

  virtual Sm3dlModuleStatusV1
  SubmitPcm(const AudioPcmSubmissionV1 &submission,
            std::uint32_t *acceptedFrameCount,
            std::uint32_t *queuedFrameCount) = 0;
  virtual Sm3dlModuleStatusV1
  SetStreamState(std::uint32_t streamId, Sm3dlAudioStreamStateV1 state) = 0;
};

class AudioHostServiceAdapterV1 final {
public:
  explicit AudioHostServiceAdapterV1(AudioServiceBackendV1 &backend);

  static Sm3dlModuleStatusV1 SM3DL_ABI_CALL Invoke(
      void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
      Sm3dlMutableBytesV1 response, std::size_t *responseSize);

private:
  Sm3dlModuleStatusV1 Dispatch(std::uint32_t operation,
                                  Sm3dlReadOnlyBytesV1 request,
                                  Sm3dlMutableBytesV1 response,
                                  std::size_t *responseSize);

  AudioServiceBackendV1 &mBackend;
};

} // namespace sm3dl::module

#endif
