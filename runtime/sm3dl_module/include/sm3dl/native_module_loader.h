#ifndef SM3DL_NATIVE_MODULE_LOADER_H
#define SM3DL_NATIVE_MODULE_LOADER_H

#include "sm3dl/module_abi.h"
#include "sm3dl/tam_metadata.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sm3dl::module {

enum class ModuleLoadErrorCode {
  None,
  Io,
  InvalidContainer,
  InvalidMetadata,
  Extraction,
  DynamicLibrary,
  MissingQueryExport,
  IncompatibleModuleAbi,
  InvalidModuleApi,
};

struct ModuleLoadError {
  ModuleLoadErrorCode code = ModuleLoadErrorCode::None;
  std::string message;
};

class LoadedNativeModule {
public:
  ~LoadedNativeModule();
  LoadedNativeModule(LoadedNativeModule &&) = delete;
  LoadedNativeModule &operator=(LoadedNativeModule &&) = delete;
  LoadedNativeModule(const LoadedNativeModule &) = delete;
  LoadedNativeModule &operator=(const LoadedNativeModule &) = delete;

  [[nodiscard]] static std::unique_ptr<LoadedNativeModule>
  Load(const std::filesystem::path &tamPath,
       const std::filesystem::path &privateCacheDirectory,
       ModuleLoadError *error);

  [[nodiscard]] const Sm3dlModuleApiV1 &Api() const;
  [[nodiscard]] const TamModuleMetadataV1 &Metadata() const;
  [[nodiscard]] const std::filesystem::path &ExtractedImagePath() const;
  [[nodiscard]] const std::filesystem::path &ExtractedTitleAotPath() const;
  [[nodiscard]] bool IsInitialized() const;

  Sm3dlModuleStatusV1 Initialize(const Sm3dlHostApiV1 &host,
                                    std::string_view privateContentIndex);
  Sm3dlModuleStatusV1 RunFrame(const Sm3dlFrameInputV1 &input);
  Sm3dlModuleStatusV1 SaveState(std::vector<std::uint8_t> *state) const;
  Sm3dlModuleStatusV1 LoadState(std::span<const std::uint8_t> state);
  Sm3dlModuleStatusV1
  MapGuestMemory(const Sm3dlGuestMemoryMapRequestV1 &request,
                 Sm3dlGuestMemoryViewV1 *view) const;
  Sm3dlModuleStatusV1 UnmapGuestMemory(std::uint64_t token,
                                          std::uint32_t flags) const;
  void Shutdown();

private:
  struct Impl;
  explicit LoadedNativeModule(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> mImpl;
};

} // namespace sm3dl::module

#endif
