#ifndef SM3DL_SHA256_H
#define SM3DL_SHA256_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace sm3dl::module::detail {

class Sha256Hasher {
  public:
    Sha256Hasher() noexcept;
    void Update(std::span<const std::uint8_t> input) noexcept;
    [[nodiscard]] std::array<std::uint8_t, 32> Finalize() const noexcept;

  private:
    std::array<std::uint32_t, 8> mState{};
    std::array<std::uint8_t, 64> mBlock{};
    std::size_t mBlockUsed = 0U;
    std::uint64_t mTotalBytes = 0U;
};

[[nodiscard]] std::array<std::uint8_t, 32>
Sha256(std::span<const std::uint8_t> input);

} // namespace sm3dl::module::detail

#endif
