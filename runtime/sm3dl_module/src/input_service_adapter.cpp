#include "sm3dl/input_service_adapter.h"

#include "sm3dl/service_codec.h"

namespace sm3dl::module {

InputHostServiceAdapterV1::InputHostServiceAdapterV1(
    InputServiceBackendV1 &backend)
    : mBackend(backend) {}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL InputHostServiceAdapterV1::Invoke(
    void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (context == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  return static_cast<InputHostServiceAdapterV1 *>(context)->Dispatch(
      operation, request, response, responseSize);
}

Sm3dlModuleStatusV1 InputHostServiceAdapterV1::Dispatch(
    std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (responseSize == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  if (operation != SM3DL_INPUT_READ_STATE_V1) {
    return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
  }

  Sm3dlInputReadStateRequestV1 decoded{};
  Sm3dlModuleStatusV1 status = DecodeServiceRequest(request, &decoded);
  if (status != SM3DL_MODULE_OK_V1 || decoded.reserved != 0U) {
    return status == SM3DL_MODULE_OK_V1
               ? SM3DL_MODULE_MALFORMED_REQUEST_V1
               : status;
  }
  InputStateV1 state;
  status = mBackend.ReadState(decoded.player_index, &state);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  if (!ValidateInputStateV1(state)) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  const Sm3dlInputReadStateResponseV1 result = {
      ResponseHeader<Sm3dlInputReadStateResponseV1>(),
      state.sampleSequence,
      state.buttons,
      state.leftStickX,
      state.leftStickY,
      state.rightStickX,
      state.rightStickY,
      state.touchX,
      state.touchY,
      state.gyroscopeX,
      state.gyroscopeY,
      state.gyroscopeZ,
      state.accelerometerX,
      state.accelerometerY,
      state.accelerometerZ,
      state.flags,
      0U,
  };
  return EncodeServiceResponse(result, response, responseSize);
}

} // namespace sm3dl::module
