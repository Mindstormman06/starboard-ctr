#ifndef SM3DL_INPUT_SERVICE_H
#define SM3DL_INPUT_SERVICE_H

#include "sm3dl/service_abi.h"

#include <cstdint>

namespace sm3dl::module {

struct InputStateV1 {
  std::uint64_t sampleSequence = 0U;
  Sm3dlInputButtonsV1 buttons = 0U;
  float leftStickX = 0.0F;
  float leftStickY = 0.0F;
  float rightStickX = 0.0F;
  float rightStickY = 0.0F;
  float touchX = 0.0F;
  float touchY = 0.0F;
  float gyroscopeX = 0.0F;
  float gyroscopeY = 0.0F;
  float gyroscopeZ = 0.0F;
  float accelerometerX = 0.0F;
  float accelerometerY = 0.0F;
  float accelerometerZ = 0.0F;
  Sm3dlInputStateFlagsV1 flags = 0U;
};

[[nodiscard]] bool ValidateInputStateV1(const InputStateV1 &state) noexcept;

} // namespace sm3dl::module

#endif
