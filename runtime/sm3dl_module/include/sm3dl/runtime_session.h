#ifndef SM3DL_RUNTIME_SESSION_H
#define SM3DL_RUNTIME_SESSION_H

#include "sm3dl/native_module_loader.h"
#include "sm3dl/service_registry.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace sm3dl::module {

enum class RuntimeSessionErrorCode {
  None,
  AlreadyStarted,
  NotLoaded,
  ContentIndexIo,
  ModuleLoad,
  MissingHostService,
  ModuleInitialize,
};

struct RuntimeSessionError {
  RuntimeSessionErrorCode code = RuntimeSessionErrorCode::None;
  std::string message;
  std::uint32_t serviceId = 0U;
  ModuleLoadError moduleLoad;
};

class RuntimeSession final {
public:
  explicit RuntimeSession(HostRuntimeCallbacksV1 callbacks);
  ~RuntimeSession();

  RuntimeSession(const RuntimeSession &) = delete;
  RuntimeSession &operator=(const RuntimeSession &) = delete;

  ServiceRegistrationResult RegisterService(std::uint32_t serviceId,
                                            HostServiceHandlerV1 handler,
                                            void *serviceContext);

  bool Load(const std::filesystem::path &tamPath,
            const std::filesystem::path &privateCacheDirectory,
            const std::filesystem::path &privateContentIndex,
            RuntimeSessionError *error);
  bool Initialize(RuntimeSessionError *error);
  bool Start(const std::filesystem::path &tamPath,
             const std::filesystem::path &privateCacheDirectory,
             const std::filesystem::path &privateContentIndex,
             RuntimeSessionError *error);
  void Stop();

  [[nodiscard]] bool IsLoaded() const;
  [[nodiscard]] bool IsRunning() const;
  [[nodiscard]] const TamModuleMetadataV1 *Metadata() const;

  Sm3dlModuleStatusV1 RunFrame(const Sm3dlFrameInputV1 &input);
  Sm3dlModuleStatusV1 SaveState(std::vector<std::uint8_t> *state) const;
  Sm3dlModuleStatusV1 LoadState(std::span<const std::uint8_t> state);
  Sm3dlModuleStatusV1 MapGuestMemory(
      const Sm3dlGuestMemoryMapRequestV1 &request,
      Sm3dlGuestMemoryViewV1 *view) const;
  Sm3dlModuleStatusV1 UnmapGuestMemory(std::uint64_t token,
                                         std::uint32_t flags) const;

private:
  HostServiceRegistry mServices;
  Sm3dlHostApiV1 mHostApi{};
  std::unique_ptr<LoadedNativeModule> mModule;
  std::vector<std::uint8_t> mPrivateContentIndex;
};

} // namespace sm3dl::module

#endif
