#include "sm3dl_game_module_runtime.h"

#include <cstring>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace {

std::unique_ptr<Sm3dlNativeGame::Sm3dlGameModuleRuntime> gRuntime;
Sm3dlHostApiV1 gHost{};

void Log(Sm3dlLogLevelV1 level, std::string_view message) noexcept {
  try {
    if (gHost.log != nullptr) {
      gHost.log(gHost.host_context, level, message.data(), message.size());
    }
  } catch (...) {
  }
}

template <typename Callback>
Sm3dlModuleStatusV1 GuardStatus(Callback &&callback) noexcept {
  try {
    return callback();
  } catch (const std::exception &exception) {
    Log(SM3DL_LOG_ERROR_V1, exception.what());
  } catch (...) {
    Log(SM3DL_LOG_ERROR_V1, "unhandled non-standard module exception");
  }
  return SM3DL_MODULE_TITLE_ERROR_V1;
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
Initialize(const Sm3dlHostApiV1 *host, const char *privateContentIndex,
           size_t privateContentIndexSize) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    if (gRuntime != nullptr || host == nullptr ||
        host->struct_size < sizeof(Sm3dlHostApiV1) ||
        host->abi_version != SM3DL_RUNTIME_ABI_V1 ||
        privateContentIndex == nullptr || privateContentIndexSize == 0U) {
      return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    gHost = *host;
    std::string error;
    auto runtime = Sm3dlNativeGame::Sm3dlGameModuleRuntime::Create(
        gHost, std::string_view(privateContentIndex, privateContentIndexSize),
        &error);
    if (runtime == nullptr) {
      Log(SM3DL_LOG_ERROR_V1, error);
      gHost = {};
      return SM3DL_MODULE_TITLE_ERROR_V1;
    }
    gRuntime = std::move(runtime);
    const Sm3dlModuleStatusV1 status = gRuntime->Start(&error);
    if (status != SM3DL_MODULE_OK_V1) {
      Log(SM3DL_LOG_ERROR_V1, error);
      gRuntime.reset();
      gHost = {};
    }
    return status;
  });
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
RunFrame(const Sm3dlFrameInputV1 *input) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    if (gRuntime == nullptr || input == nullptr) {
      return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    std::string error;
    const Sm3dlModuleStatusV1 status = gRuntime->RunFrame(*input, &error);
    if (status != SM3DL_MODULE_OK_V1) {
      Log(SM3DL_LOG_ERROR_V1, error);
    }
    return status;
  });
}

void SM3DL_ABI_CALL Shutdown() noexcept {
  try {
    gRuntime.reset();
    gHost = {};
  } catch (...) {
    gRuntime.release();
    gHost = {};
  }
}

size_t SM3DL_ABI_CALL StateSize() noexcept {
  try {
    if (gRuntime == nullptr) {
      return 0U;
    }
    std::string error;
    const size_t size = gRuntime->StateSize(&error);
    if (size == 0U && !error.empty()) {
      Log(SM3DL_LOG_ERROR_V1, error);
    }
    return size;
  } catch (const std::exception &exception) {
    Log(SM3DL_LOG_ERROR_V1, exception.what());
  } catch (...) {
    Log(SM3DL_LOG_ERROR_V1, "unhandled state-size exception");
  }
  return 0U;
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
SaveState(Sm3dlMutableBytesV1 destination, size_t *writtenSize) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    if (gRuntime == nullptr) {
      return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    std::string error;
    const Sm3dlModuleStatusV1 status =
        gRuntime->SaveState(destination, writtenSize, &error);
    if (status != SM3DL_MODULE_OK_V1 && !error.empty()) {
      Log(SM3DL_LOG_ERROR_V1, error);
    }
    return status;
  });
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
LoadState(Sm3dlReadOnlyBytesV1 source) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    if (gRuntime == nullptr) {
      return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    std::string error;
    const Sm3dlModuleStatusV1 status = gRuntime->LoadState(source, &error);
    if (status != SM3DL_MODULE_OK_V1) {
      Log(SM3DL_LOG_ERROR_V1, error);
    }
    return status;
  });
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
MapGuestMemory(const Sm3dlGuestMemoryMapRequestV1 *request,
               Sm3dlGuestMemoryViewV1 *view) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    return gRuntime == nullptr || request == nullptr
               ? SM3DL_MODULE_INVALID_ARGUMENT_V1
               : gRuntime->MapGuestMemory(*request, view);
  });
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
UnmapGuestMemory(uint64_t token, uint32_t flags) noexcept {
  return GuardStatus([&]() -> Sm3dlModuleStatusV1 {
    return gRuntime == nullptr ? SM3DL_MODULE_INVALID_ARGUMENT_V1
                               : gRuntime->UnmapGuestMemory(token, flags);
  });
}

const Sm3dlModuleApiV1 kModuleApi = [] {
  Sm3dlModuleApiV1 api{};
  api.struct_size = sizeof(api);
  api.abi_version = SM3DL_RUNTIME_ABI_V1;
  std::memcpy(api.module_identity_sha256,
              Sm3dlNativeGame::kSm3dlGameModuleIdentity.data(),
              Sm3dlNativeGame::kSm3dlGameModuleIdentity.size());
  api.initialize = Initialize;
  api.run_frame = RunFrame;
  api.shutdown = Shutdown;
  api.state_size = StateSize;
  api.save_state = SaveState;
  api.load_state = LoadState;
  api.map_guest_memory = MapGuestMemory;
  api.unmap_guest_memory = UnmapGuestMemory;
  return api;
}();

} // namespace

extern "C" SM3DL_MODULE_EXPORT const Sm3dlModuleApiV1 *SM3DL_ABI_CALL
Sm3dlQueryModuleV1(uint32_t queryAbi, uint32_t runtimeAbi) noexcept {
  if (queryAbi != SM3DL_MODULE_QUERY_ABI_V1 ||
      runtimeAbi != SM3DL_RUNTIME_ABI_V1) {
    return nullptr;
  }
  return &kModuleApi;
}
