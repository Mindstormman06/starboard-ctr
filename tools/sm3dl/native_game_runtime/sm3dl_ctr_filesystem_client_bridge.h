#pragma once

#include "sm3dl_native_a32_ctr_host.h"
#include "sm3dl/filesystem_service_client.h"

namespace Sm3dlNativeGame {

class Sm3dlCtrFilesystemClientBridge final : public NativeA32CtrFilesystem {
  public:
    explicit Sm3dlCtrFilesystemClientBridge(
        sm3dl::module::FilesystemServiceClientV1& client);

    bool EnsureSaveRoot() override;
    bool RemoveFile(std::string_view path, bool* removed) override;
    bool Open(NativeA32CtrFilesystemRoot root, std::string_view path,
              uint32_t flags, std::shared_ptr<NativeA32CtrFile>* file) override;

  private:
    sm3dl::module::FilesystemServiceClientV1& mClient;
};

} // namespace Sm3dlNativeGame
