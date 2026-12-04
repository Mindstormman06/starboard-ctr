#include "sm3dl/module_abi.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

const Sm3dlHostApiV1 *gHost = nullptr;
std::uint32_t gState = 0;
std::array<std::uint8_t, 256> gGuestMemory{};

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
Initialize(const Sm3dlHostApiV1 *host, const char *privateContentIndex,
           std::size_t privateContentIndexSize) {
  if (host == nullptr || privateContentIndex == nullptr ||
      privateContentIndexSize == 0U) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  gHost = host;
  gState = 0;
  std::fill(gGuestMemory.begin(), gGuestMemory.end(), std::uint8_t{0});
  std::size_t responseSize = 0;
  return host->invoke_service(host->host_context, 0x54455354U, 1U,
                              {nullptr, 0U}, {nullptr, 0U}, &responseSize);
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
RunFrame(const Sm3dlFrameInputV1 *input) {
  if (gHost == nullptr || input == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  ++gState;
  return SM3DL_MODULE_OK_V1;
}

void SM3DL_ABI_CALL Shutdown() { gHost = nullptr; }

std::size_t SM3DL_ABI_CALL StateSize() { return sizeof(gState); }

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
SaveState(Sm3dlMutableBytesV1 destination, std::size_t *writtenSize) {
  if (destination.data == nullptr || destination.size < sizeof(gState) ||
      writtenSize == nullptr) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  std::memcpy(destination.data, &gState, sizeof(gState));
  *writtenSize = sizeof(gState);
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
LoadState(Sm3dlReadOnlyBytesV1 source) {
  if (source.data == nullptr || source.size != sizeof(gState)) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  std::memcpy(&gState, source.data, sizeof(gState));
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
MapGuestMemory(const Sm3dlGuestMemoryMapRequestV1 *request,
               Sm3dlGuestMemoryViewV1 *view) {
  constexpr std::uint32_t guestBase = 0x1000U;
  constexpr std::uint32_t guestSize =
      static_cast<std::uint32_t>(gGuestMemory.size());
  if (request == nullptr || view == nullptr ||
      request->struct_size < sizeof(Sm3dlGuestMemoryMapRequestV1) ||
      request->guest_address < guestBase) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  const std::uint32_t offset = request->guest_address - guestBase;
  if (offset > guestSize || request->byte_count > guestSize - offset) {
    return SM3DL_MODULE_TITLE_ERROR_V1;
  }
  *view = {
      sizeof(Sm3dlGuestMemoryViewV1),
      SM3DL_GUEST_MEMORY_READ_V1 | SM3DL_GUEST_MEMORY_WRITE_V1,
      gGuestMemory.data() + offset,
      request->byte_count,
      gState + 1U,
      static_cast<std::uint64_t>(offset) + 1U,
  };
  return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 SM3DL_ABI_CALL
UnmapGuestMemory(std::uint64_t token, std::uint32_t flags) {
  if (token == 0U ||
      (flags & ~SM3DL_GUEST_MEMORY_UNMAP_WRITTEN_V1) != 0U) {
    return SM3DL_MODULE_INVALID_ARGUMENT_V1;
  }
  if ((flags & SM3DL_GUEST_MEMORY_UNMAP_WRITTEN_V1) != 0U) {
    ++gState;
  }
  return SM3DL_MODULE_OK_V1;
}

const Sm3dlModuleApiV1 kApi = {
    sizeof(Sm3dlModuleApiV1),
    SM3DL_RUNTIME_ABI_V1,
    {0x42U},
    Initialize,
    RunFrame,
    Shutdown,
    StateSize,
    SaveState,
    LoadState,
    MapGuestMemory,
    UnmapGuestMemory,
};

} // namespace

extern "C" SM3DL_MODULE_EXPORT const Sm3dlModuleApiV1 *SM3DL_ABI_CALL
Sm3dlQueryModuleV1(std::uint32_t queryAbi, std::uint32_t runtimeAbi) {
  if (queryAbi != SM3DL_MODULE_QUERY_ABI_V1 ||
      runtimeAbi != SM3DL_RUNTIME_ABI_V1) {
    return nullptr;
  }
  return &kApi;
}
