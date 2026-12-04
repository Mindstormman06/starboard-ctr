#ifndef SM3DL_SERVICE_CODEC_H
#define SM3DL_SERVICE_CODEC_H

#include "sm3dl/service_abi.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

namespace sm3dl::module {

template <typename T>
Sm3dlModuleStatusV1 DecodeServiceRequest(Sm3dlReadOnlyBytesV1 request,
                                            T *decoded) {
  static_assert(std::is_trivially_copyable_v<T>);
  if (decoded == nullptr || request.data == nullptr ||
      request.size < sizeof(T)) {
    return SM3DL_MODULE_MALFORMED_REQUEST_V1;
  }
  Sm3dlServiceRequestHeaderV1 header{};
  std::memcpy(&header, request.data, sizeof(header));
  if (header.schema_version != SM3DL_SERVICE_SCHEMA_V1 ||
      header.struct_size < sizeof(T) || header.struct_size > request.size) {
    return SM3DL_MODULE_MALFORMED_REQUEST_V1;
  }
  std::memcpy(decoded, request.data, sizeof(T));
  return SM3DL_MODULE_OK_V1;
}

inline Sm3dlModuleStatusV1
ResolveServicePayload(Sm3dlReadOnlyBytesV1 request,
                      std::uint32_t minimumOffset,
                      Sm3dlPayloadRangeV1 range,
                      std::span<const std::uint8_t> *payload) {
  if (payload == nullptr || request.data == nullptr ||
      range.offset < minimumOffset || range.offset > request.size ||
      range.size > request.size - range.offset) {
    return SM3DL_MODULE_MALFORMED_REQUEST_V1;
  }
  *payload = {request.data + range.offset, range.size};
  return SM3DL_MODULE_OK_V1;
}

template <typename T>
Sm3dlModuleStatusV1 EncodeServiceResponse(
    const T &response, Sm3dlMutableBytesV1 destination,
    std::size_t *responseSize) {
  static_assert(std::is_trivially_copyable_v<T>);
  if (responseSize == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  *responseSize = sizeof(T);
  if (destination.data == nullptr || destination.size < sizeof(T)) {
    return SM3DL_MODULE_RESPONSE_TOO_SMALL_V1;
  }
  std::memcpy(destination.data, &response, sizeof(T));
  return SM3DL_MODULE_OK_V1;
}

template <typename T> constexpr Sm3dlServiceRequestHeaderV1 RequestHeader() {
  static_assert(sizeof(T) <= UINT32_MAX);
  return {static_cast<std::uint32_t>(sizeof(T)),
          SM3DL_SERVICE_SCHEMA_V1};
}

template <typename T>
constexpr Sm3dlServiceResponseHeaderV1 ResponseHeader() {
  static_assert(sizeof(T) <= UINT32_MAX);
  return {static_cast<std::uint32_t>(sizeof(T)),
          SM3DL_SERVICE_SCHEMA_V1};
}

} // namespace sm3dl::module

#endif
