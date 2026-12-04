#pragma once

#include "sm3dl/module_abi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace Sm3dlNativeGame {

inline constexpr std::array<uint8_t, 32> kSm3dlGameModuleIdentity{
    0x16U, 0xA6U, 0xB0U, 0xAAU, 0x4CU, 0x47U, 0x84U, 0x68U, 0x02U, 0x20U, 0xA6U,
    0xF7U, 0x80U, 0xF7U, 0xF8U, 0xA7U, 0x3CU, 0xFBU, 0x20U, 0x55U, 0x57U, 0xAAU,
    0x9FU, 0x9FU, 0x0EU, 0x70U, 0x51U, 0x79U, 0xE0U, 0x61U, 0x32U, 0x20U,
};

class Sm3dlGameModuleRuntime final {
public:
  static std::unique_ptr<Sm3dlGameModuleRuntime>
  Create(const Sm3dlHostApiV1 &host, std::string_view privateContentIndex,
         std::string *error = nullptr);

  ~Sm3dlGameModuleRuntime();

  Sm3dlGameModuleRuntime(const Sm3dlGameModuleRuntime &) = delete;
  Sm3dlGameModuleRuntime &operator=(const Sm3dlGameModuleRuntime &) = delete;

  Sm3dlModuleStatusV1 Start(std::string *error = nullptr);
  Sm3dlModuleStatusV1 RunFrame(const Sm3dlFrameInputV1 &input,
                                  std::string *error = nullptr);
  size_t StateSize(std::string *error = nullptr);
  Sm3dlModuleStatusV1 SaveState(Sm3dlMutableBytesV1 destination,
                                   size_t *writtenSize,
                                   std::string *error = nullptr);
  Sm3dlModuleStatusV1 LoadState(Sm3dlReadOnlyBytesV1 source,
                                   std::string *error = nullptr);
  Sm3dlModuleStatusV1
  MapGuestMemory(const Sm3dlGuestMemoryMapRequestV1 &request,
                 Sm3dlGuestMemoryViewV1 *view);
  Sm3dlModuleStatusV1 UnmapGuestMemory(uint64_t token, uint32_t flags);

private:
  struct Impl;

  explicit Sm3dlGameModuleRuntime(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> mImpl;
};

} // namespace Sm3dlNativeGame
