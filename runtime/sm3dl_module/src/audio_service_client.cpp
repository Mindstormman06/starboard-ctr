#include "sm3dl/audio_service_client.h"

#include "sm3dl/service_codec.h"

#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace sm3dl::module {
namespace {

template <typename T>
Sm3dlModuleStatusV1
DecodeFixedResponse(std::span<const std::uint8_t> encoded,
                    std::size_t responseSize, T *decoded) {
  static_assert(std::is_trivially_copyable_v<T>);
  if (decoded == nullptr || responseSize < sizeof(T) ||
      responseSize > encoded.size()) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  std::memcpy(decoded, encoded.data(), sizeof(T));
  if (decoded->header.schema_version != SM3DL_SERVICE_SCHEMA_V1 ||
      decoded->header.struct_size < sizeof(T) ||
      decoded->header.struct_size > responseSize) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  return SM3DL_MODULE_OK_V1;
}

template <typename T> std::span<const std::uint8_t> AsBytes(const T &value) {
  return {reinterpret_cast<const std::uint8_t *>(&value), sizeof(T)};
}

} // namespace

AudioServiceClientV1::AudioServiceClientV1(const Sm3dlHostApiV1 *host) {
  constexpr std::size_t requiredSize =
      offsetof(Sm3dlHostApiV1, invoke_service) +
      sizeof(Sm3dlInvokeServiceFnV1);
  if (host == nullptr || host->struct_size < requiredSize ||
      host->abi_version != SM3DL_RUNTIME_ABI_V1 ||
      host->invoke_service == nullptr) {
    return;
  }
  mHost = *host;
  mAvailable = true;
}

bool AudioServiceClientV1::IsAvailable() const noexcept { return mAvailable; }

Sm3dlModuleStatusV1 AudioServiceClientV1::Invoke(
    std::uint32_t operation, std::span<const std::uint8_t> request,
    std::span<std::uint8_t> response, std::size_t *responseSize) const {
  if (!mAvailable || responseSize == nullptr) {
    return mAvailable ? SM3DL_MODULE_INVALID_ARGUMENT_V1
                      : SM3DL_MODULE_INCOMPATIBLE_ABI_V1;
  }
  return mHost.invoke_service(mHost.host_context, SM3DL_SERVICE_AUDIO_V1,
                              operation, {request.data(), request.size()},
                              {response.data(), response.size()}, responseSize);
}

Sm3dlModuleStatusV1 AudioServiceClientV1::SubmitPcm(
    std::uint32_t streamId, Sm3dlAudioSampleFormatV1 sampleFormat,
    std::uint32_t channelCount, std::uint32_t sampleRateHz,
    std::uint32_t frameCount, std::span<const std::uint8_t> samples,
    AudioSubmissionResultV1 *result) {
  if (result == nullptr || channelCount == 0U || sampleRateHz == 0U ||
      frameCount == 0U || samples.empty() ||
      samples.size() > std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  Sm3dlAudioSubmitPcmRequestV1 request{};
  request.header = RequestHeader<Sm3dlAudioSubmitPcmRequestV1>();
  request.stream_id = streamId;
  request.sample_format = sampleFormat;
  request.channel_count = channelCount;
  request.sample_rate_hz = sampleRateHz;
  request.frame_count = frameCount;
  request.samples = {static_cast<std::uint32_t>(sizeof(request)),
                     static_cast<std::uint32_t>(samples.size())};
  std::vector<std::uint8_t> encoded(sizeof(request) + samples.size());
  std::memcpy(encoded.data(), &request, sizeof(request));
  std::memcpy(encoded.data() + sizeof(request), samples.data(), samples.size());

  Sm3dlAudioSubmitPcmResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_AUDIO_SUBMIT_PCM_V1, encoded,
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  status = DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
  if (status != SM3DL_MODULE_OK_V1 ||
      response.accepted_frame_count > frameCount) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  result->acceptedFrameCount = response.accepted_frame_count;
  result->queuedFrameCount = response.queued_frame_count;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 AudioServiceClientV1::SubmitInterleavedS16(
    std::uint32_t streamId, std::uint32_t channelCount,
    std::uint32_t sampleRateHz, std::span<const std::int16_t> samples,
    AudioSubmissionResultV1 *result) {
  if (channelCount == 0U || samples.empty() ||
      samples.size() % channelCount != 0U ||
      samples.size() / channelCount >
          std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  return SubmitPcm(streamId, SM3DL_AUDIO_S16_V1, channelCount, sampleRateHz,
                   static_cast<std::uint32_t>(samples.size() / channelCount),
                   {reinterpret_cast<const std::uint8_t *>(samples.data()),
                    samples.size_bytes()},
                   result);
}

Sm3dlModuleStatusV1 AudioServiceClientV1::SubmitInterleavedF32(
    std::uint32_t streamId, std::uint32_t channelCount,
    std::uint32_t sampleRateHz, std::span<const float> samples,
    AudioSubmissionResultV1 *result) {
  if (channelCount == 0U || samples.empty() ||
      samples.size() % channelCount != 0U ||
      samples.size() / channelCount >
          std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  return SubmitPcm(streamId, SM3DL_AUDIO_F32_V1, channelCount, sampleRateHz,
                   static_cast<std::uint32_t>(samples.size() / channelCount),
                   {reinterpret_cast<const std::uint8_t *>(samples.data()),
                    samples.size_bytes()},
                   result);
}

Sm3dlModuleStatusV1
AudioServiceClientV1::SetStreamState(std::uint32_t streamId,
                                     Sm3dlAudioStreamStateV1 state) {
  if (state > SM3DL_AUDIO_STREAM_PAUSED_V1) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const Sm3dlAudioSetStreamStateRequestV1 request = {
      RequestHeader<Sm3dlAudioSetStreamStateRequestV1>(), streamId, state};
  Sm3dlAudioSetStreamStateResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  const Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_AUDIO_SET_STREAM_STATE_V1, AsBytes(request),
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  return DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
}

} // namespace sm3dl::module
