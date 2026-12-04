#include "sm3dl/audio_service_adapter.h"

#include "sm3dl/service_codec.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace sm3dl::module {
namespace {

constexpr std::uint32_t kMaximumAudioChannels = 8U;
constexpr std::uint32_t kMaximumAudioSampleRate = 768000U;
constexpr std::uint32_t kMaximumAudioFramesPerSubmission = 1024U * 1024U;
constexpr std::uint64_t kMaximumAudioPayloadBytes = 16ULL * 1024ULL * 1024ULL;

std::uint32_t BytesPerSample(Sm3dlAudioSampleFormatV1 format) {
  switch (format) {
  case SM3DL_AUDIO_S16_V1:
    return sizeof(std::int16_t);
  case SM3DL_AUDIO_F32_V1:
    return sizeof(float);
  default:
    return 0U;
  }
}

template <typename T>
Sm3dlModuleStatusV1 EmptyResponse(Sm3dlMutableBytesV1 destination,
                                     std::size_t *responseSize) {
  const T response = {ResponseHeader<T>()};
  return EncodeServiceResponse(response, destination, responseSize);
}

} // namespace

AudioHostServiceAdapterV1::AudioHostServiceAdapterV1(
    AudioServiceBackendV1 &backend)
    : mBackend(backend) {}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL AudioHostServiceAdapterV1::Invoke(
    void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (context == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  return static_cast<AudioHostServiceAdapterV1 *>(context)->Dispatch(
      operation, request, response, responseSize);
}

Sm3dlModuleStatusV1 AudioHostServiceAdapterV1::Dispatch(
    std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (responseSize == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  if (operation == SM3DL_AUDIO_SUBMIT_PCM_V1) {
    Sm3dlAudioSubmitPcmRequestV1 decoded{};
    Sm3dlModuleStatusV1 status = DecodeServiceRequest(request, &decoded);
    const std::uint32_t sampleBytes = BytesPerSample(decoded.sample_format);
    if (status != SM3DL_MODULE_OK_V1 || decoded.reserved != 0U ||
        sampleBytes == 0U || decoded.channel_count == 0U ||
        decoded.channel_count > kMaximumAudioChannels ||
        decoded.sample_rate_hz == 0U ||
        decoded.sample_rate_hz > kMaximumAudioSampleRate ||
        decoded.frame_count == 0U ||
        decoded.frame_count > kMaximumAudioFramesPerSubmission) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    const std::uint64_t expectedBytes =
        static_cast<std::uint64_t>(decoded.frame_count) *
        decoded.channel_count * sampleBytes;
    if (expectedBytes > kMaximumAudioPayloadBytes ||
        expectedBytes > std::numeric_limits<std::uint32_t>::max() ||
        decoded.samples.size != expectedBytes) {
      return SM3DL_MODULE_MALFORMED_REQUEST_V1;
    }
    std::span<const std::uint8_t> samples;
    status = ResolveServicePayload(request, decoded.header.struct_size,
                                   decoded.samples, &samples);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    const AudioPcmSubmissionV1 submission = {
        decoded.stream_id,      decoded.sample_format, decoded.channel_count,
        decoded.sample_rate_hz, decoded.frame_count,   samples,
    };
    std::uint32_t accepted = 0U;
    std::uint32_t queued = 0U;
    status = mBackend.SubmitPcm(submission, &accepted, &queued);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    if (accepted > decoded.frame_count) {
      return SM3DL_MODULE_HOST_ERROR_V1;
    }
    const Sm3dlAudioSubmitPcmResponseV1 result = {
        ResponseHeader<Sm3dlAudioSubmitPcmResponseV1>(), accepted, queued};
    return EncodeServiceResponse(result, response, responseSize);
  }

  if (operation == SM3DL_AUDIO_SET_STREAM_STATE_V1) {
    Sm3dlAudioSetStreamStateRequestV1 decoded{};
    const Sm3dlModuleStatusV1 status =
        DecodeServiceRequest(request, &decoded);
    if (status != SM3DL_MODULE_OK_V1 ||
        decoded.state > SM3DL_AUDIO_STREAM_PAUSED_V1) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    const Sm3dlModuleStatusV1 backendStatus =
        mBackend.SetStreamState(decoded.stream_id, decoded.state);
    return backendStatus == SM3DL_MODULE_OK_V1
               ? EmptyResponse<Sm3dlAudioSetStreamStateResponseV1>(
                     response, responseSize)
               : backendStatus;
  }

  return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
}

} // namespace sm3dl::module
