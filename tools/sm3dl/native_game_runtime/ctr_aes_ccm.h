// AES-128 in CCM mode as the 3DS uses it for APT Wrap/Unwrap: a 12-byte
// nonce, a 16-byte MAC and no associated data (Azahar hw/aes/ccm.cpp).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Sm3dlNativeGame {

using CtrAesKey = std::array<uint8_t, 16>;
using CtrAesBlock = std::array<uint8_t, 16>;
using CtrCcmNonce = std::array<uint8_t, 12>;
constexpr size_t kCtrCcmMacSize = 16;

// One AES-128 block encryption.
CtrAesBlock CtrAes128EncryptBlock(const CtrAesBlock& block, const CtrAesKey& key) noexcept;

// The ciphertext of `plain` followed by the MAC; empty when `plain` is 16 MiB
// or longer (the 3-byte length field of a 12-byte nonce).
std::vector<uint8_t> CtrCcmEncryptSign(std::span<const uint8_t> plain, const CtrCcmNonce& nonce,
                                       const CtrAesKey& key);

// The plaintext of `cipher` (ciphertext followed by the MAC); nullopt when it
// is shorter than the MAC or the MAC does not match.
std::optional<std::vector<uint8_t>> CtrCcmDecryptVerify(std::span<const uint8_t> cipher,
                                                        const CtrCcmNonce& nonce,
                                                        const CtrAesKey& key);

} // namespace Sm3dlNativeGame
