#ifndef SM3DL_FILESYSTEM_SERVICE_ADAPTER_H
#define SM3DL_FILESYSTEM_SERVICE_ADAPTER_H

#include "sm3dl/filesystem_service.h"

#include <cstddef>
#include <cstdint>

namespace sm3dl::module {

class FilesystemHostServiceAdapterV1 final {
public:
  explicit FilesystemHostServiceAdapterV1(FilesystemServiceBackendV1 &backend);

  static Sm3dlModuleStatusV1 SM3DL_ABI_CALL Invoke(
      void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
      Sm3dlMutableBytesV1 response, std::size_t *responseSize);

private:
  Sm3dlModuleStatusV1 Dispatch(std::uint32_t operation,
                                  Sm3dlReadOnlyBytesV1 request,
                                  Sm3dlMutableBytesV1 response,
                                  std::size_t *responseSize);

  FilesystemServiceBackendV1 &mBackend;
};

} // namespace sm3dl::module

#endif
