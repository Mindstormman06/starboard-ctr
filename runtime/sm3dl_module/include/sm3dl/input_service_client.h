#ifndef SM3DL_INPUT_SERVICE_CLIENT_H
#define SM3DL_INPUT_SERVICE_CLIENT_H

#include "sm3dl/input_service.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace sm3dl::module {

class InputServiceClientV1 final {
public:
  explicit InputServiceClientV1(const Sm3dlHostApiV1 *host);

  [[nodiscard]] bool IsAvailable() const noexcept;
  Sm3dlModuleStatusV1 ReadState(std::uint32_t playerIndex,
                                   InputStateV1 *state) const;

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
