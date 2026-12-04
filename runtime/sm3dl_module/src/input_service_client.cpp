#include "sm3dl/input_service_client.h"

#include "sm3dl/service_codec.h"

#include <cstddef>
#include <cstring>
#include <span>

namespace sm3dl::module {
namespace {

template <typename T> std::span<const std::uint8_t> AsBytes(const T &value) {
  return {reinterpret_cast<const std::uint8_t *>(&value), sizeof(T)};
}

} // namespace

InputServiceClientV1::InputServiceClientV1(const Sm3dlHostApiV1 *host) {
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

bool InputServiceClientV1::IsAvailable() const noexcept { return mAvailable; }

Sm3dlModuleStatusV1 InputServiceClientV1::Invoke(
    std::uint32_t operation, std::span<const std::uint8_t> request,
    std::span<std::uint8_t> response, std::size_t *responseSize) const {
  if (!mAvailable || responseSize == nullptr) {
    return mAvailable ? SM3DL_MODULE_INVALID_ARGUMENT_V1
                      : SM3DL_MODULE_INCOMPATIBLE_ABI_V1;
  }
  return mHost.invoke_service(mHost.host_context, SM3DL_SERVICE_INPUT_V1,
                              operation, {request.data(), request.size()},
                              {response.data(), response.size()}, responseSize);
}

Sm3dlModuleStatusV1
InputServiceClientV1::ReadState(std::uint32_t playerIndex,
                                InputStateV1 *state) const {
  if (state == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const Sm3dlInputReadStateRequestV1 request = {
      RequestHeader<Sm3dlInputReadStateRequestV1>(), playerIndex, 0U};
  Sm3dlInputReadStateResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  const Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_INPUT_READ_STATE_V1, AsBytes(request),
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  if (responseSize < sizeof(response) ||
      response.header.schema_version != SM3DL_SERVICE_SCHEMA_V1 ||
      response.header.struct_size < sizeof(response) ||
      response.header.struct_size > responseSize || response.reserved != 0U) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  const InputStateV1 decoded = {
      response.sample_sequence, response.buttons,
      response.left_stick_x,    response.left_stick_y,
      response.right_stick_x,   response.right_stick_y,
      response.touch_x,         response.touch_y,
      response.gyroscope_x,     response.gyroscope_y,
      response.gyroscope_z,     response.accelerometer_x,
      response.accelerometer_y, response.accelerometer_z,
      response.flags,
  };
  if (!ValidateInputStateV1(decoded)) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  *state = decoded;
  return SM3DL_MODULE_OK_V1;
}

} // namespace sm3dl::module
