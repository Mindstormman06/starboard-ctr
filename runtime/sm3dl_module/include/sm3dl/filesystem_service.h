#ifndef SM3DL_FILESYSTEM_SERVICE_H
#define SM3DL_FILESYSTEM_SERVICE_H

#include "sm3dl/service_abi.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace sm3dl::module {

struct FilesystemOpenResultV1 {
  std::uint64_t handle = 0U;
  std::uint64_t size = 0U;
};

struct FilesystemReadResultV1 {
  std::uint32_t returnedSize = 0U;
  bool endOfFile = false;
};

struct FilesystemStatV1 {
  std::uint64_t size = 0U;
  std::uint64_t modifiedTimeNs = 0U;
  Sm3dlFilesystemStatFlagsV1 flags = 0U;
};

class FilesystemServiceBackendV1 {
public:
  virtual ~FilesystemServiceBackendV1() = default;

  virtual Sm3dlModuleStatusV1 Open(Sm3dlFilesystemRootV1 root,
                                      std::string_view utf8Path,
                                      Sm3dlFilesystemOpenFlagsV1 flags,
                                      FilesystemOpenResultV1 *result) = 0;
  virtual Sm3dlModuleStatusV1 Read(std::uint64_t handle,
                                      std::uint64_t offset,
                                      std::span<std::uint8_t> destination,
                                      FilesystemReadResultV1 *result) = 0;
  virtual Sm3dlModuleStatusV1 Write(std::uint64_t handle,
                                       std::uint64_t offset,
                                       std::span<const std::uint8_t> data,
                                       std::uint32_t *writtenSize) = 0;
  virtual Sm3dlModuleStatusV1 Close(std::uint64_t handle) = 0;
  virtual Sm3dlModuleStatusV1 Stat(Sm3dlFilesystemRootV1 root,
                                      std::string_view utf8Path,
                                      FilesystemStatV1 *result) = 0;
  virtual Sm3dlModuleStatusV1 Resize(std::uint64_t handle,
                                        std::uint64_t size) = 0;
  virtual Sm3dlModuleStatusV1 RemoveFile(Sm3dlFilesystemRootV1,
                                            std::string_view, bool *) {
    return SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
  }
};

} // namespace sm3dl::module

#endif
