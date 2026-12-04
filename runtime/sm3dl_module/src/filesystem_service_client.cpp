#include "sm3dl/filesystem_service_client.h"

#include "sm3dl/service_codec.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace sm3dl::module {
namespace {

constexpr std::size_t kReadChunkBytes = 4U * 1024U * 1024U;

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

template <typename T>
std::vector<std::uint8_t> EncodePathRequest(T request, std::string_view path) {
  request.utf8_path = {static_cast<std::uint32_t>(sizeof(T)),
                       static_cast<std::uint32_t>(path.size())};
  std::vector<std::uint8_t> encoded(sizeof(T) + path.size());
  std::memcpy(encoded.data(), &request, sizeof(request));
  std::memcpy(encoded.data() + sizeof(request), path.data(), path.size());
  return encoded;
}

} // namespace

FilesystemServiceClientV1::FilesystemServiceClientV1(
    const Sm3dlHostApiV1 *host) {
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

bool FilesystemServiceClientV1::IsAvailable() const noexcept {
  return mAvailable;
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::Invoke(
    std::uint32_t operation, std::span<const std::uint8_t> request,
    std::span<std::uint8_t> response, std::size_t *responseSize) const {
  if (!mAvailable || responseSize == nullptr) {
    return mAvailable ? SM3DL_MODULE_INVALID_ARGUMENT_V1
                      : SM3DL_MODULE_INCOMPATIBLE_ABI_V1;
  }
  return mHost.invoke_service(mHost.host_context,
                              SM3DL_SERVICE_FILESYSTEM_V1, operation,
                              {request.data(), request.size()},
                              {response.data(), response.size()}, responseSize);
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::Open(
    Sm3dlFilesystemRootV1 root, std::string_view utf8Path,
    Sm3dlFilesystemOpenFlagsV1 flags, FilesystemOpenResultV1 *result) {
  if (result == nullptr || utf8Path.empty() ||
      utf8Path.size() > std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  Sm3dlFilesystemOpenRequestV1 request{};
  request.header = RequestHeader<Sm3dlFilesystemOpenRequestV1>();
  request.root = root;
  request.flags = flags;
  const auto encoded = EncodePathRequest(request, utf8Path);
  Sm3dlFilesystemOpenResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_FILESYSTEM_OPEN_V1, encoded,
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  status = DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
  if (status != SM3DL_MODULE_OK_V1 || response.handle == 0U) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  result->handle = response.handle;
  result->size = response.size;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1
FilesystemServiceClientV1::Read(std::uint64_t handle, std::uint64_t offset,
                                std::span<std::uint8_t> destination,
                                FilesystemReadResultV1 *result) {
  if (handle == 0U || result == nullptr ||
      destination.size() > std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const Sm3dlFilesystemReadRequestV1 request = {
      RequestHeader<Sm3dlFilesystemReadRequestV1>(), handle, offset,
      static_cast<std::uint32_t>(destination.size()), 0U};
  std::vector<std::uint8_t> response(sizeof(Sm3dlFilesystemReadResponseV1) +
                                     destination.size());
  std::size_t responseSize = response.size();
  Sm3dlModuleStatusV1 status = Invoke(
      SM3DL_FILESYSTEM_READ_V1, AsBytes(request), response, &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  Sm3dlFilesystemReadResponseV1 decoded{};
  status = DecodeFixedResponse(response, responseSize, &decoded);
  if (status != SM3DL_MODULE_OK_V1 || decoded.end_of_file > 1U ||
      decoded.returned_size > destination.size()) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  std::span<const std::uint8_t> data;
  status =
      ResolveServicePayload({response.data(), responseSize},
                            decoded.header.struct_size, decoded.data, &data);
  if (status != SM3DL_MODULE_OK_V1 || data.size() != decoded.returned_size) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  std::copy(data.begin(), data.end(), destination.begin());
  result->returnedSize = decoded.returned_size;
  result->endOfFile = decoded.end_of_file != 0U;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1
FilesystemServiceClientV1::Write(std::uint64_t handle, std::uint64_t offset,
                                 std::span<const std::uint8_t> data,
                                 std::uint32_t *writtenSize) {
  if (handle == 0U || writtenSize == nullptr ||
      data.size() > std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  Sm3dlFilesystemWriteRequestV1 request{};
  request.header = RequestHeader<Sm3dlFilesystemWriteRequestV1>();
  request.handle = handle;
  request.offset = offset;
  request.data = {static_cast<std::uint32_t>(sizeof(request)),
                  static_cast<std::uint32_t>(data.size())};
  std::vector<std::uint8_t> encoded(sizeof(request) + data.size());
  std::memcpy(encoded.data(), &request, sizeof(request));
  if (!data.empty()) {
    std::memcpy(encoded.data() + sizeof(request), data.data(), data.size());
  }
  Sm3dlFilesystemWriteResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_FILESYSTEM_WRITE_V1, encoded,
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  status = DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
  if (status != SM3DL_MODULE_OK_V1 || response.written_size > data.size()) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  *writtenSize = response.written_size;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::Close(std::uint64_t handle) {
  if (handle == 0U) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const Sm3dlFilesystemCloseRequestV1 request = {
      RequestHeader<Sm3dlFilesystemCloseRequestV1>(), handle};
  Sm3dlFilesystemCloseResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_FILESYSTEM_CLOSE_V1, AsBytes(request),
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  return DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
}

Sm3dlModuleStatusV1
FilesystemServiceClientV1::Stat(Sm3dlFilesystemRootV1 root,
                                std::string_view utf8Path,
                                FilesystemStatV1 *result) {
  if (result == nullptr || utf8Path.empty() ||
      utf8Path.size() > std::numeric_limits<std::uint32_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  Sm3dlFilesystemStatRequestV1 request{};
  request.header = RequestHeader<Sm3dlFilesystemStatRequestV1>();
  request.root = root;
  const auto encoded = EncodePathRequest(request, utf8Path);
  Sm3dlFilesystemStatResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_FILESYSTEM_STAT_V1, encoded,
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  status = DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
  if (status != SM3DL_MODULE_OK_V1 || response.reserved != 0U) {
    return SM3DL_MODULE_HOST_ERROR_V1;
  }
  result->size = response.size;
  result->modifiedTimeNs = response.modified_time_ns;
  result->flags = response.flags;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::Resize(std::uint64_t handle,
                                                         std::uint64_t size) {
  if (handle == 0U) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const Sm3dlFilesystemResizeRequestV1 request = {
      RequestHeader<Sm3dlFilesystemResizeRequestV1>(), handle, size};
  Sm3dlFilesystemResizeResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  Sm3dlModuleStatusV1 status =
      Invoke(SM3DL_FILESYSTEM_RESIZE_V1, AsBytes(request),
             {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)},
             &responseSize);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  return DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::RemoveFile(
    Sm3dlFilesystemRootV1 root, std::string_view utf8Path, bool *removed) {
  if (removed == nullptr || utf8Path.empty() || utf8Path.size() > 4096U)
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  *removed = false;
  Sm3dlFilesystemRemoveFileRequestV1 request{};
  request.header = RequestHeader<Sm3dlFilesystemRemoveFileRequestV1>();
  request.root = root;
  const auto encoded = EncodePathRequest(request, utf8Path);
  Sm3dlFilesystemRemoveFileResponseV1 response{};
  std::size_t responseSize = sizeof(response);
  auto status = Invoke(SM3DL_FILESYSTEM_REMOVE_FILE_V1, encoded,
      {reinterpret_cast<std::uint8_t *>(&response), sizeof(response)}, &responseSize);
  if (status != SM3DL_MODULE_OK_V1) return status;
  status = DecodeFixedResponse(
      {reinterpret_cast<const std::uint8_t *>(&response), sizeof(response)},
      responseSize, &response);
  if (status != SM3DL_MODULE_OK_V1 || response.reserved != 0U || response.removed > 1U)
    return SM3DL_MODULE_HOST_ERROR_V1;
  *removed = response.removed != 0U;
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 FilesystemServiceClientV1::ReadAll(
    Sm3dlFilesystemRootV1 root, std::string_view utf8Path,
    std::uint64_t maximumSize, std::vector<std::uint8_t> *bytes) {
  if (bytes == nullptr ||
      maximumSize > std::numeric_limits<std::size_t>::max()) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  FilesystemOpenResultV1 opened;
  Sm3dlModuleStatusV1 status =
      Open(root, utf8Path, SM3DL_FILESYSTEM_OPEN_READ_V1, &opened);
  if (status != SM3DL_MODULE_OK_V1) {
    return status;
  }
  const auto close = [&]() { return Close(opened.handle); };
  if (opened.size > maximumSize ||
      opened.size > std::numeric_limits<std::size_t>::max()) {
    close();
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  bytes->assign(static_cast<std::size_t>(opened.size), 0U);
  std::size_t consumed = 0U;
  while (consumed < bytes->size()) {
    const std::size_t chunk =
        std::min(kReadChunkBytes, bytes->size() - consumed);
    FilesystemReadResultV1 read;
    status =
        Read(opened.handle, consumed, {bytes->data() + consumed, chunk}, &read);
    if (status != SM3DL_MODULE_OK_V1 || read.returnedSize != chunk) {
      close();
      bytes->clear();
      return status == SM3DL_MODULE_OK_V1 ? SM3DL_MODULE_HOST_ERROR_V1
                                             : status;
    }
    consumed += read.returnedSize;
  }
  status = close();
  if (status != SM3DL_MODULE_OK_V1) {
    bytes->clear();
  }
  return status;
}

} // namespace sm3dl::module
