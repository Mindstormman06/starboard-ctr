#ifndef SM3DL_FILESYSTEM_SERVICE_CLIENT_H
#define SM3DL_FILESYSTEM_SERVICE_CLIENT_H

#include "sm3dl/filesystem_service.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace sm3dl::module {

class FilesystemServiceClientV1 final {
public:
  explicit FilesystemServiceClientV1(const Sm3dlHostApiV1 *host);

  [[nodiscard]] bool IsAvailable() const noexcept;

  Sm3dlModuleStatusV1 Open(Sm3dlFilesystemRootV1 root,
                              std::string_view utf8Path,
                              Sm3dlFilesystemOpenFlagsV1 flags,
                              FilesystemOpenResultV1 *result);
  Sm3dlModuleStatusV1 Read(std::uint64_t handle, std::uint64_t offset,
                              std::span<std::uint8_t> destination,
                              FilesystemReadResultV1 *result);
  Sm3dlModuleStatusV1 Write(std::uint64_t handle, std::uint64_t offset,
                               std::span<const std::uint8_t> data,
                               std::uint32_t *writtenSize);
  Sm3dlModuleStatusV1 Close(std::uint64_t handle);
  Sm3dlModuleStatusV1 Stat(Sm3dlFilesystemRootV1 root,
                              std::string_view utf8Path,
                              FilesystemStatV1 *result);
  Sm3dlModuleStatusV1 Resize(std::uint64_t handle, std::uint64_t size);
  Sm3dlModuleStatusV1 RemoveFile(Sm3dlFilesystemRootV1 root,
                                    std::string_view utf8Path, bool *removed);
  Sm3dlModuleStatusV1 ReadAll(Sm3dlFilesystemRootV1 root,
                                 std::string_view utf8Path,
                                 std::uint64_t maximumSize,
                                 std::vector<std::uint8_t> *bytes);

private:
  Sm3dlModuleStatusV1 Invoke(std::uint32_t operation,
                                std::span<const std::uint8_t> request,
                                std::span<std::uint8_t> response,
                                std::size_t *responseSize) const;

  Sm3dlHostApiV1 mHost{};
  bool mAvailable = false;
};

} // namespace sm3dl::module

#endif
