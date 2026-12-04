#include "sm3dl/filesystem_service_adapter.h"

#include "sm3dl/service_codec.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>

namespace sm3dl::module {
namespace {

constexpr std::uint32_t kMaximumPathBytes = 4096U;
constexpr std::uint32_t kMaximumIoBytes = 16U * 1024U * 1024U;
constexpr Sm3dlFilesystemOpenFlagsV1 kKnownOpenFlags =
    SM3DL_FILESYSTEM_OPEN_READ_V1 | SM3DL_FILESYSTEM_OPEN_WRITE_V1 |
    SM3DL_FILESYSTEM_OPEN_CREATE_V1 | SM3DL_FILESYSTEM_OPEN_TRUNCATE_V1;

bool ValidRoot(Sm3dlFilesystemRootV1 root) {
  return root == SM3DL_FILESYSTEM_CONTENT_V1 ||
         root == SM3DL_FILESYSTEM_SAVE_V1;
}

Sm3dlModuleStatusV1 DecodePath(Sm3dlReadOnlyBytesV1 request,
                                  std::uint32_t minimumOffset,
                                  Sm3dlPayloadRangeV1 range,
                                  std::string_view *path) {
  if (path == nullptr || range.size == 0U || range.size > kMaximumPathBytes) {
    return SM3DL_MODULE_MALFORMED_REQUEST_V1;
  }
  std::span<const std::uint8_t> encoded;
  const Sm3dlModuleStatusV1 status =
      ResolveServicePayload(request, minimumOffset, range, &encoded);
  if (status != SM3DL_MODULE_OK_V1 ||
      std::find(encoded.begin(), encoded.end(), 0U) != encoded.end()) {
    return status == SM3DL_MODULE_OK_V1
               ? SM3DL_MODULE_MALFORMED_REQUEST_V1
               : status;
  }
  *path = {reinterpret_cast<const char *>(encoded.data()), encoded.size()};
  return SM3DL_MODULE_OK_V1;
}

template <typename T>
Sm3dlModuleStatusV1 EmptyResponse(Sm3dlMutableBytesV1 destination,
                                     std::size_t *responseSize) {
  const T response = {ResponseHeader<T>()};
  return EncodeServiceResponse(response, destination, responseSize);
}

} // namespace

FilesystemHostServiceAdapterV1::FilesystemHostServiceAdapterV1(
    FilesystemServiceBackendV1 &backend)
    : mBackend(backend) {}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL FilesystemHostServiceAdapterV1::Invoke(
    void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (context == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  return static_cast<FilesystemHostServiceAdapterV1 *>(context)->Dispatch(
      operation, request, response, responseSize);
}

Sm3dlModuleStatusV1 FilesystemHostServiceAdapterV1::Dispatch(
    std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t *responseSize) {
  if (responseSize == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  if (operation == SM3DL_FILESYSTEM_OPEN_V1) {
    Sm3dlFilesystemOpenRequestV1 decoded{};
    Sm3dlModuleStatusV1 status = DecodeServiceRequest(request, &decoded);
    std::string_view path;
    if (status == SM3DL_MODULE_OK_V1) {
      status = DecodePath(request, decoded.header.struct_size,
                          decoded.utf8_path, &path);
    }
    if (status != SM3DL_MODULE_OK_V1 || !ValidRoot(decoded.root) ||
        decoded.flags == 0U || (decoded.flags & ~kKnownOpenFlags) != 0U ||
        ((decoded.flags & (SM3DL_FILESYSTEM_OPEN_CREATE_V1 |
                           SM3DL_FILESYSTEM_OPEN_TRUNCATE_V1)) != 0U &&
         (decoded.flags & SM3DL_FILESYSTEM_OPEN_WRITE_V1) == 0U)) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    FilesystemOpenResultV1 opened;
    status = mBackend.Open(decoded.root, path, decoded.flags, &opened);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    const Sm3dlFilesystemOpenResponseV1 result = {
        ResponseHeader<Sm3dlFilesystemOpenResponseV1>(), opened.handle,
        opened.size};
    return EncodeServiceResponse(result, response, responseSize);
  }

  if (operation == SM3DL_FILESYSTEM_REMOVE_FILE_V1) {
    Sm3dlFilesystemRemoveFileRequestV1 decoded{};
    auto status = DecodeServiceRequest(request, &decoded);
    std::string_view path;
    if (status == SM3DL_MODULE_OK_V1)
      status = DecodePath(request, decoded.header.struct_size, decoded.utf8_path, &path);
    if (status != SM3DL_MODULE_OK_V1) return status;
    if (decoded.root != SM3DL_FILESYSTEM_SAVE_V1 || decoded.reserved != 0U)
      return SM3DL_MODULE_MALFORMED_REQUEST_V1;
    *responseSize = sizeof(Sm3dlFilesystemRemoveFileResponseV1);
    if (response.data == nullptr || response.size < *responseSize)
      return SM3DL_MODULE_RESPONSE_TOO_SMALL_V1;
    bool removed = false;
    status = mBackend.RemoveFile(decoded.root, path, &removed);
    if (status != SM3DL_MODULE_OK_V1) return status;
    const Sm3dlFilesystemRemoveFileResponseV1 result = {
        ResponseHeader<Sm3dlFilesystemRemoveFileResponseV1>(), removed ? 1U : 0U, 0U};
    return EncodeServiceResponse(result, response, responseSize);
  }

  if (operation == SM3DL_FILESYSTEM_READ_V1) {
    Sm3dlFilesystemReadRequestV1 decoded{};
    const Sm3dlModuleStatusV1 decodeStatus =
        DecodeServiceRequest(request, &decoded);
    if (decodeStatus != SM3DL_MODULE_OK_V1 || decoded.handle == 0U ||
        decoded.reserved != 0U || decoded.requested_size > kMaximumIoBytes) {
      return decodeStatus == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : decodeStatus;
    }
    const std::size_t required =
        sizeof(Sm3dlFilesystemReadResponseV1) + decoded.requested_size;
    *responseSize = required;
    if (response.data == nullptr || response.size < required) {
      return SM3DL_MODULE_RESPONSE_TOO_SMALL_V1;
    }
    FilesystemReadResultV1 read;
    const Sm3dlModuleStatusV1 status =
        mBackend.Read(decoded.handle, decoded.offset,
                      {response.data + sizeof(Sm3dlFilesystemReadResponseV1),
                       decoded.requested_size},
                      &read);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    if (read.returnedSize > decoded.requested_size) {
      return SM3DL_MODULE_HOST_ERROR_V1;
    }
    const Sm3dlFilesystemReadResponseV1 result = {
        ResponseHeader<Sm3dlFilesystemReadResponseV1>(),
        read.returnedSize,
        read.endOfFile ? 1U : 0U,
        {static_cast<std::uint32_t>(sizeof(Sm3dlFilesystemReadResponseV1)),
         read.returnedSize}};
    std::memcpy(response.data, &result, sizeof(result));
    *responseSize = sizeof(result) + read.returnedSize;
    return SM3DL_MODULE_OK_V1;
  }

  if (operation == SM3DL_FILESYSTEM_WRITE_V1) {
    Sm3dlFilesystemWriteRequestV1 decoded{};
    Sm3dlModuleStatusV1 status = DecodeServiceRequest(request, &decoded);
    if (status != SM3DL_MODULE_OK_V1 || decoded.handle == 0U ||
        decoded.data.size > kMaximumIoBytes) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    std::span<const std::uint8_t> data;
    status = ResolveServicePayload(request, decoded.header.struct_size,
                                   decoded.data, &data);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    std::uint32_t written = 0U;
    status = mBackend.Write(decoded.handle, decoded.offset, data, &written);
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    if (written > data.size()) {
      return SM3DL_MODULE_HOST_ERROR_V1;
    }
    const Sm3dlFilesystemWriteResponseV1 result = {
        ResponseHeader<Sm3dlFilesystemWriteResponseV1>(), written, 0U};
    return EncodeServiceResponse(result, response, responseSize);
  }

  if (operation == SM3DL_FILESYSTEM_CLOSE_V1) {
    Sm3dlFilesystemCloseRequestV1 decoded{};
    const Sm3dlModuleStatusV1 status =
        DecodeServiceRequest(request, &decoded);
    if (status != SM3DL_MODULE_OK_V1 || decoded.handle == 0U) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    const Sm3dlModuleStatusV1 backendStatus = mBackend.Close(decoded.handle);
    return backendStatus == SM3DL_MODULE_OK_V1
               ? EmptyResponse<Sm3dlFilesystemCloseResponseV1>(response,
                                                                  responseSize)
               : backendStatus;
  }

  if (operation == SM3DL_FILESYSTEM_STAT_V1) {
    Sm3dlFilesystemStatRequestV1 decoded{};
    Sm3dlModuleStatusV1 status = DecodeServiceRequest(request, &decoded);
    std::string_view path;
    if (status == SM3DL_MODULE_OK_V1) {
      status = DecodePath(request, decoded.header.struct_size,
                          decoded.utf8_path, &path);
    }
    if (status != SM3DL_MODULE_OK_V1 || !ValidRoot(decoded.root) ||
        decoded.reserved != 0U) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    FilesystemStatV1 stat;
    status = mBackend.Stat(decoded.root, path, &stat);
    constexpr Sm3dlFilesystemStatFlagsV1 knownFlags =
        SM3DL_FILESYSTEM_STAT_REGULAR_FILE_V1 |
        SM3DL_FILESYSTEM_STAT_DIRECTORY_V1;
    if (status != SM3DL_MODULE_OK_V1) {
      return status;
    }
    if (stat.flags == 0U || (stat.flags & ~knownFlags) != 0U) {
      return SM3DL_MODULE_HOST_ERROR_V1;
    }
    const Sm3dlFilesystemStatResponseV1 result = {
        ResponseHeader<Sm3dlFilesystemStatResponseV1>(), stat.size,
        stat.modifiedTimeNs, stat.flags, 0U};
    return EncodeServiceResponse(result, response, responseSize);
  }

  if (operation == SM3DL_FILESYSTEM_RESIZE_V1) {
    Sm3dlFilesystemResizeRequestV1 decoded{};
    const Sm3dlModuleStatusV1 status =
        DecodeServiceRequest(request, &decoded);
    if (status != SM3DL_MODULE_OK_V1 || decoded.handle == 0U) {
      return status == SM3DL_MODULE_OK_V1
                 ? SM3DL_MODULE_MALFORMED_REQUEST_V1
                 : status;
    }
    const Sm3dlModuleStatusV1 backendStatus =
        mBackend.Resize(decoded.handle, decoded.size);
    return backendStatus == SM3DL_MODULE_OK_V1
               ? EmptyResponse<Sm3dlFilesystemResizeResponseV1>(response,
                                                                   responseSize)
               : backendStatus;
  }

  return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
}

} // namespace sm3dl::module
