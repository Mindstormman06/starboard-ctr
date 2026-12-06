#include "sm3dl_gameplay_time.h"

#include <stdexcept>

namespace sm3dl::gameplay {

TimeStep ResolveTimeStep(std::uint32_t simulationRateHz) {
  if (simulationRateHz == 0U) {
    throw std::invalid_argument("SM3DL gameplay rate must be positive");
  }
  const double seconds = 1.0 / static_cast<double>(simulationRateHz);
  return {
      seconds,
      static_cast<float>(seconds * kNativeTimeUnitsPerSecond),
  };
}

} // namespace sm3dl::gameplay
