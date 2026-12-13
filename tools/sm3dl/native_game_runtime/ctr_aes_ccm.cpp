// AES-128 (FIPS-197, encryption only: CCM needs no decryption) and CCM
// (NIST SP 800-38C) for APT Wrap/Unwrap.
#include "ctr_aes_ccm.h"

namespace Sm3dlNativeGame {

namespace {

constexpr std::array<uint8_t, 256> kSbox = {
    0x63, 0x7C, 0x77, 0x7B, 0xF2, 0x6B, 0x6F, 0xC5, 0x30, 0x01, 0x67, 0x2B, 0xFE, 0xD7, 0xAB, 0x76,
    0xCA, 0x82, 0xC9, 0x7D, 0xFA, 0x59, 0x47, 0xF0, 0xAD, 0xD4, 0xA2, 0xAF, 0x9C, 0xA4, 0x72, 0xC0,
    0xB7, 0xFD, 0x93, 0x26, 0x36, 0x3F, 0xF7, 0xCC, 0x34, 0xA5, 0xE5, 0xF1, 0x71, 0xD8, 0x31, 0x15,
    0x04, 0xC7, 0x23, 0xC3, 0x18, 0x96, 0x05, 0x9A, 0x07, 0x12, 0x80, 0xE2, 0xEB, 0x27, 0xB2, 0x75,
    0x09, 0x83, 0x2C, 0x1A, 0x1B, 0x6E, 0x5A, 0xA0, 0x52, 0x3B, 0xD6, 0xB3, 0x29, 0xE3, 0x2F, 0x84,
    0x53, 0xD1, 0x00, 0xED, 0x20, 0xFC, 0xB1, 0x5B, 0x6A, 0xCB, 0xBE, 0x39, 0x4A, 0x4C, 0x58, 0xCF,
    0xD0, 0xEF, 0xAA, 0xFB, 0x43, 0x4D, 0x33, 0x85, 0x45, 0xF9, 0x02, 0x7F, 0x50, 0x3C, 0x9F, 0xA8,
    0x51, 0xA3, 0x40, 0x8F, 0x92, 0x9D, 0x38, 0xF5, 0xBC, 0xB6, 0xDA, 0x21, 0x10, 0xFF, 0xF3, 0xD2,
    0xCD, 0x0C, 0x13, 0xEC, 0x5F, 0x97, 0x44, 0x17, 0xC4, 0xA7, 0x7E, 0x3D, 0x64, 0x5D, 0x19, 0x73,
    0x60, 0x81, 0x4F, 0xDC, 0x22, 0x2A, 0x90, 0x88, 0x46, 0xEE, 0xB8, 0x14, 0xDE, 0x5E, 0x0B, 0xDB,
    0xE0, 0x32, 0x3A, 0x0A, 0x49, 0x06, 0x24, 0x5C, 0xC2, 0xD3, 0xAC, 0x62, 0x91, 0x95, 0xE4, 0x79,
    0xE7, 0xC8, 0x37, 0x6D, 0x8D, 0xD5, 0x4E, 0xA9, 0x6C, 0x56, 0xF4, 0xEA, 0x65, 0x7A, 0xAE, 0x08,
    0xBA, 0x78, 0x25, 0x2E, 0x1C, 0xA6, 0xB4, 0xC6, 0xE8, 0xDD, 0x74, 0x1F, 0x4B, 0xBD, 0x8B, 0x8A,
    0x70, 0x3E, 0xB5, 0x66, 0x48, 0x03, 0xF6, 0x0E, 0x61, 0x35, 0x57, 0xB9, 0x86, 0xC1, 0x1D, 0x9E,
    0xE1, 0xF8, 0x98, 0x11, 0x69, 0xD9, 0x8E, 0x94, 0x9B, 0x1E, 0x87, 0xE9, 0xCE, 0x55, 0x28, 0xDF,
    0x8C, 0xA1, 0x89, 0x0D, 0xBF, 0xE6, 0x42, 0x68, 0x41, 0x99, 0x2D, 0x0F, 0xB0, 0x54, 0xBB, 0x16,
};

uint8_t Xtime(uint8_t value) noexcept {
    return static_cast<uint8_t>((value << 1U) ^ ((value & 0x80U) != 0U ? 0x1BU : 0U));
}

// The 11 round keys, 16 bytes each.
std::array<uint8_t, 176> ExpandKey(const CtrAesKey& key) noexcept {
    std::array<uint8_t, 176> words{};
    for (size_t i = 0; i < 16U; ++i) words[i] = key[i];
    uint8_t rcon = 1U;
    for (size_t i = 16U; i < words.size(); i += 4U) {
        std::array<uint8_t, 4> t{words[i - 4U], words[i - 3U], words[i - 2U], words[i - 1U]};
        if (i % 16U == 0U) {
            t = {static_cast<uint8_t>(kSbox[t[1]] ^ rcon), kSbox[t[2]], kSbox[t[3]], kSbox[t[0]]};
            rcon = Xtime(rcon);
        }
        for (size_t j = 0; j < 4U; ++j) words[i + j] = static_cast<uint8_t>(words[i - 16U + j] ^ t[j]);
    }
    return words;
}

CtrAesBlock EncryptWithSchedule(const CtrAesBlock& input, const std::array<uint8_t, 176>& keys) noexcept {
    CtrAesBlock s{};
    for (size_t i = 0; i < 16U; ++i) s[i] = static_cast<uint8_t>(input[i] ^ keys[i]);
    for (size_t round = 1; round <= 10U; ++round) {
        // SubBytes and ShiftRows: byte (row r, column c) is s[4c + r]; row r
        // moves left by r columns.
        CtrAesBlock t{};
        for (size_t c = 0; c < 4U; ++c) {
            for (size_t r = 0; r < 4U; ++r) t[4U * c + r] = kSbox[s[4U * ((c + r) % 4U) + r]];
        }
        if (round != 10U) { // MixColumns
            for (size_t c = 0; c < 4U; ++c) {
                const uint8_t a0 = t[4U * c], a1 = t[4U * c + 1U], a2 = t[4U * c + 2U], a3 = t[4U * c + 3U];
                const uint8_t all = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                t[4U * c] = static_cast<uint8_t>(a0 ^ all ^ Xtime(static_cast<uint8_t>(a0 ^ a1)));
                t[4U * c + 1U] = static_cast<uint8_t>(a1 ^ all ^ Xtime(static_cast<uint8_t>(a1 ^ a2)));
                t[4U * c + 2U] = static_cast<uint8_t>(a2 ^ all ^ Xtime(static_cast<uint8_t>(a2 ^ a3)));
                t[4U * c + 3U] = static_cast<uint8_t>(a3 ^ all ^ Xtime(static_cast<uint8_t>(a3 ^ a0)));
            }
        }
        for (size_t i = 0; i < 16U; ++i) s[i] = static_cast<uint8_t>(t[i] ^ keys[16U * round + i]);
    }
    return s;
}

constexpr size_t kLengthBytes = 3; // 15 - nonce size

// Counter block i: flags L-1, the nonce, i in the last 3 bytes.
CtrAesBlock CounterBlock(const CtrCcmNonce& nonce, uint32_t index) noexcept {
    CtrAesBlock block{};
    block[0] = static_cast<uint8_t>(kLengthBytes - 1U);
    for (size_t i = 0; i < nonce.size(); ++i) block[1U + i] = nonce[i];
    block[13] = static_cast<uint8_t>(index >> 16U);
    block[14] = static_cast<uint8_t>(index >> 8U);
    block[15] = static_cast<uint8_t>(index);
    return block;
}

// CBC-MAC of B0 (flags: no associated data, M = 16, L = 3) and the
// zero-padded plaintext, encrypted with counter block 0.
CtrAesBlock Mac(std::span<const uint8_t> plain, const CtrCcmNonce& nonce,
                const std::array<uint8_t, 176>& keys) noexcept {
    CtrAesBlock x{};
    x[0] = static_cast<uint8_t>(((kCtrCcmMacSize - 2U) / 2U) << 3U | (kLengthBytes - 1U));
    for (size_t i = 0; i < nonce.size(); ++i) x[1U + i] = nonce[i];
    x[13] = static_cast<uint8_t>(plain.size() >> 16U);
    x[14] = static_cast<uint8_t>(plain.size() >> 8U);
    x[15] = static_cast<uint8_t>(plain.size());
    x = EncryptWithSchedule(x, keys);
    for (size_t offset = 0; offset < plain.size(); offset += 16U) {
        for (size_t i = 0; i < 16U && offset + i < plain.size(); ++i) x[i] ^= plain[offset + i];
        x = EncryptWithSchedule(x, keys);
    }
    const CtrAesBlock s0 = EncryptWithSchedule(CounterBlock(nonce, 0U), keys);
    for (size_t i = 0; i < 16U; ++i) x[i] ^= s0[i];
    return x;
}

// XOR with the keystream of counter blocks 1, 2, ...
std::vector<uint8_t> Ctr(std::span<const uint8_t> input, const CtrCcmNonce& nonce,
                         const std::array<uint8_t, 176>& keys) {
    std::vector<uint8_t> output(input.begin(), input.end());
    for (size_t offset = 0; offset < output.size(); offset += 16U) {
        const CtrAesBlock stream =
            EncryptWithSchedule(CounterBlock(nonce, static_cast<uint32_t>(offset / 16U + 1U)), keys);
        for (size_t i = 0; i < 16U && offset + i < output.size(); ++i) output[offset + i] ^= stream[i];
    }
    return output;
}

constexpr size_t kMaxLength = size_t{1} << (8U * kLengthBytes);

} // namespace

CtrAesBlock CtrAes128EncryptBlock(const CtrAesBlock& block, const CtrAesKey& key) noexcept {
    return EncryptWithSchedule(block, ExpandKey(key));
}

std::vector<uint8_t> CtrCcmEncryptSign(std::span<const uint8_t> plain, const CtrCcmNonce& nonce,
                                       const CtrAesKey& key) {
    if (plain.size() >= kMaxLength) return {};
    const auto keys = ExpandKey(key);
    std::vector<uint8_t> output = Ctr(plain, nonce, keys);
    const CtrAesBlock mac = Mac(plain, nonce, keys);
    output.insert(output.end(), mac.begin(), mac.end());
    return output;
}

std::optional<std::vector<uint8_t>> CtrCcmDecryptVerify(std::span<const uint8_t> cipher,
                                                        const CtrCcmNonce& nonce,
                                                        const CtrAesKey& key) {
    if (cipher.size() < kCtrCcmMacSize || cipher.size() - kCtrCcmMacSize >= kMaxLength) return std::nullopt;
    const auto keys = ExpandKey(key);
    const size_t length = cipher.size() - kCtrCcmMacSize;
    std::vector<uint8_t> plain = Ctr(cipher.first(length), nonce, keys);
    const CtrAesBlock mac = Mac(plain, nonce, keys);
    uint8_t difference = 0;
    for (size_t i = 0; i < kCtrCcmMacSize; ++i) difference |= static_cast<uint8_t>(mac[i] ^ cipher[length + i]);
    if (difference != 0U) return std::nullopt;
    return plain;
}

} // namespace Sm3dlNativeGame
