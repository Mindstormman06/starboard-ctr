#ifndef SM3DL_SHA256_H
#define SM3DL_SHA256_H

#include <array>
#include <cstdint>
#include <span>

namespace sm3dl::module::detail {

[[nodiscard]] std::array<std::uint8_t, 32>
Sha256(std::span<const std::uint8_t> input);

} // namespace sm3dl::module::detail

#endif
