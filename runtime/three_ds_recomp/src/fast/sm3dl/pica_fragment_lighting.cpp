#include "fast/sm3dl/pica_fragment_lighting.h"
#include "fast/backends/pica_ab_cycle.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace Fast::Sm3dl {
namespace {

constexpr size_t kRegisterCount = 0x300U;
constexpr size_t kLightBase = 0x140U;
constexpr size_t kLightStride = 0x10U;

template <typename RegisterSource>
uint32_t Register(const RegisterSource& registers, size_t index) {
    return index < registers.size() ? registers[index] : 0U;
}

template <uint32_t ExponentBits, uint32_t MantissaBits>
inline float DecodePicaFloatFast(uint32_t raw) noexcept {
    if (raw == 0U) {
        return 0.0F;
    }
    constexpr uint32_t kExponentMask = (1U << ExponentBits) - 1U;
    constexpr uint32_t kMantissaMask = (1U << MantissaBits) - 1U;
    constexpr uint32_t kBias = (1U << (ExponentBits - 1U)) - 1U;
    constexpr uint32_t kSignShift = 31U - (ExponentBits + MantissaBits);
    const uint32_t sign = (raw & (1U << (ExponentBits + MantissaBits))) << kSignShift;
    const uint32_t exponent = (raw >> MantissaBits) & kExponentMask;
    const uint32_t mantissa = raw & kMantissaMask;
    if (exponent != 0U && exponent != kExponentMask) {
        const uint32_t bits = sign |
                              ((exponent + (127U - kBias)) << 23U) |
                              (mantissa << (23U - MantissaBits));
        return std::bit_cast<float>(bits);
    }
    if (exponent == 0U) {
        if (mantissa == 0U) {
            return std::bit_cast<float>(sign);
        }
        constexpr float kSubnormalScale =
            std::bit_cast<float>((127U + 1U - kBias - MantissaBits) << 23U);
        const float value = static_cast<float>(mantissa) * kSubnormalScale;
        return std::bit_cast<float>(std::bit_cast<uint32_t>(value) | sign);
    }
    const float value = mantissa == 0U ? INFINITY : NAN;
    return sign != 0U ? -value : value;
}

inline float DecodeFloat16(uint32_t raw) noexcept {
    return DecodePicaFloatFast<5U, 10U>(raw & 0xFFFFU);
}

inline float DecodeFloat20(uint32_t raw) noexcept {
    return DecodePicaFloatFast<7U, 12U>(raw & 0xFFFFFU);
}

inline float DecodeSignedFixed13(uint32_t raw) noexcept {
    const uint32_t masked = raw & 0x1FFFU;
    if (masked == 0U) {
        return 0.0F;
    }
    int32_t value = static_cast<int32_t>(masked);
    if ((value & 0x1000) != 0) {
        value -= 0x2000;
    }
    // Bit-exact with static_cast<float>(value) / 2047.0F for all [-4096, 4095].
    return static_cast<float>(static_cast<double>(value) * (1.0 / 2047.0));
}

// Bit-exact with static_cast<float>(byte) / 255.0F for every byte in [0, 255]:
// b / 255 = b / 256 (exact in float32) + b / 65280 (error < 2^-8 ulp).
inline float DecodeNormalizedByteExact(uint32_t byte) noexcept {
    const float f = static_cast<float>(byte);
    return f * (1.0F / 256.0F) + f * (1.0F / 65280.0F);
}

inline PicaLightingColor DecodeLightingColor(uint32_t raw) noexcept {
    if (raw == 0U) {
        return {{0.0F, 0.0F, 0.0F}};
    }
    return {{
        DecodeNormalizedByteExact((raw >> 20U) & 0xFFU),
        DecodeNormalizedByteExact((raw >> 10U) & 0xFFU),
        DecodeNormalizedByteExact(raw & 0xFFU),
    }};
}

inline void DecodeFourLightingColors(const uint32_t* lp,
                                     PicaFragmentLight& light) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const uint32x4_t raw = vld1q_u32(lp);
    const uint32x4_t mask = vdupq_n_u32(0xFFU);
    const float32x4_t c1 = vdupq_n_f32(1.0F / 256.0F);
    const float32x4_t c2 = vdupq_n_f32(1.0F / 65280.0F);
    const float32x4_t rf = vcvtq_f32_u32(vandq_u32(vshrq_n_u32(raw, 20), mask));
    const float32x4_t gf = vcvtq_f32_u32(vandq_u32(vshrq_n_u32(raw, 10), mask));
    const float32x4_t bf = vcvtq_f32_u32(vandq_u32(raw, mask));
    const float32x4_t r = vfmaq_f32(vmulq_f32(rf, c1), rf, c2);
    const float32x4_t g = vfmaq_f32(vmulq_f32(gf, c1), gf, c2);
    const float32x4_t b = vfmaq_f32(vmulq_f32(bf, c1), bf, c2);
    alignas(16) float rv[4], gv[4], bv[4];
    vst1q_f32(rv, r);
    vst1q_f32(gv, g);
    vst1q_f32(bv, b);
    light.Specular0.Rgb = {rv[0], gv[0], bv[0]};
    light.Specular1.Rgb = {rv[1], gv[1], bv[1]};
    light.Diffuse.Rgb = {rv[2], gv[2], bv[2]};
    light.Ambient.Rgb = {rv[3], gv[3], bv[3]};
#elif defined(__SSE2__)
    const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i*>(lp));
    const __m128i mask = _mm_set1_epi32(0xFF);
    const __m128 c1 = _mm_set1_ps(1.0F / 256.0F);
    const __m128 c2 = _mm_set1_ps(1.0F / 65280.0F);
    const __m128 rf = _mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(raw, 20), mask));
    const __m128 gf = _mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(raw, 10), mask));
    const __m128 bf = _mm_cvtepi32_ps(_mm_and_si128(raw, mask));
    const __m128 r = _mm_add_ps(_mm_mul_ps(rf, c1), _mm_mul_ps(rf, c2));
    const __m128 g = _mm_add_ps(_mm_mul_ps(gf, c1), _mm_mul_ps(gf, c2));
    const __m128 b = _mm_add_ps(_mm_mul_ps(bf, c1), _mm_mul_ps(bf, c2));
    alignas(16) float rv[4], gv[4], bv[4];
    _mm_store_ps(rv, r);
    _mm_store_ps(gv, g);
    _mm_store_ps(bv, b);
    light.Specular0.Rgb = {rv[0], gv[0], bv[0]};
    light.Specular1.Rgb = {rv[1], gv[1], bv[1]};
    light.Diffuse.Rgb = {rv[2], gv[2], bv[2]};
    light.Ambient.Rgb = {rv[3], gv[3], bv[3]};
#else
    light.Specular0 = DecodeLightingColor(lp[0]);
    light.Specular1 = DecodeLightingColor(lp[1]);
    light.Diffuse = DecodeLightingColor(lp[2]);
    light.Ambient = DecodeLightingColor(lp[3]);
#endif
}

inline float DecodeLutScale(uint8_t value) noexcept {
    static constexpr std::array<float, 8> kLutScales{
        1.0F, 2.0F, 4.0F, 8.0F, 1.0F, 1.0F, 0.25F, 0.5F};
    return kLutScales[value & 7U];
}

uint64_t HashWord(uint64_t hash, uint32_t word) {
    constexpr uint64_t kFnvPrime = 1099511628211ULL;
    for (size_t byte = 0; byte < sizeof(word); ++byte) {
        hash ^= static_cast<uint8_t>(word >> (byte * 8U));
        hash *= kFnvPrime;
    }
    return hash;
}

// The decoder reads 0x08F and the contiguous range [0x140, 0x1D9] only.
constexpr size_t kEnableRegister = 0x08FU;
constexpr size_t kFirstLightingRegister = kLightBase;
constexpr size_t kLastLightingRegister = 0x1D9U;
constexpr size_t kLightingRegisterCount =
    kLastLightingRegister - kFirstLightingRegister + 1U;
static_assert(kLightBase + 8U * kLightStride <= 0x1C0U);
static_assert(kFirstLightingRegister == 10U * 32U);
static_assert(kLastLightingRegister < 15U * 32U);
static_assert((kLightingRegisterCount & 1U) == 0U);

inline bool WordsEqual32(const uint32_t* a, const uint32_t* b) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const uint8_t* pa = reinterpret_cast<const uint8_t*>(a);
    const uint8_t* pb = reinterpret_cast<const uint8_t*>(b);
    uint8x16_t diff = vdupq_n_u8(0U);
    for (size_t off = 0U; off < 128U; off += 16U) {
        diff = vorrq_u8(diff, veorq_u8(vld1q_u8(pa + off), vld1q_u8(pb + off)));
    }
    return vmaxvq_u32(vreinterpretq_u32_u8(diff)) == 0U;
#elif defined(__SSE2__)
    const auto* pa = reinterpret_cast<const __m128i*>(a);
    const auto* pb = reinterpret_cast<const __m128i*>(b);
    __m128i diff = _mm_setzero_si128();
    for (size_t i = 0U; i < 8U; ++i) {
        diff = _mm_or_si128(
            diff, _mm_xor_si128(_mm_loadu_si128(pa + i), _mm_loadu_si128(pb + i)));
    }
    return _mm_movemask_epi8(_mm_cmpeq_epi8(diff, _mm_setzero_si128())) == 0xFFFF;
#else
    return std::memcmp(a, b, 32U * sizeof(uint32_t)) == 0;
#endif
}

inline bool WordsEqual26(const uint32_t* a, const uint32_t* b) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const uint8_t* pa = reinterpret_cast<const uint8_t*>(a);
    const uint8_t* pb = reinterpret_cast<const uint8_t*>(b);
    uint8x16_t diff = vdupq_n_u8(0U);
    for (size_t off = 0U; off < 96U; off += 16U) {
        diff = vorrq_u8(diff, veorq_u8(vld1q_u8(pa + off), vld1q_u8(pb + off)));
    }
    if (vmaxvq_u32(vreinterpretq_u32_u8(diff)) != 0U) return false;
    uint64_t ta = 0U;
    uint64_t tb = 0U;
    std::memcpy(&ta, pa + 96U, 8U);
    std::memcpy(&tb, pb + 96U, 8U);
    return ta == tb;
#elif defined(__SSE2__)
    const auto* pa = reinterpret_cast<const __m128i*>(a);
    const auto* pb = reinterpret_cast<const __m128i*>(b);
    __m128i diff = _mm_setzero_si128();
    for (size_t i = 0U; i < 6U; ++i) {
        diff = _mm_or_si128(
            diff, _mm_xor_si128(_mm_loadu_si128(pa + i), _mm_loadu_si128(pb + i)));
    }
    if (_mm_movemask_epi8(_mm_cmpeq_epi8(diff, _mm_setzero_si128())) != 0xFFFF) {
        return false;
    }
    uint64_t ta = 0U;
    uint64_t tb = 0U;
    std::memcpy(&ta, a + 24U, 8U);
    std::memcpy(&tb, b + 24U, 8U);
    return ta == tb;
#else
    return std::memcmp(a, b, 26U * sizeof(uint32_t)) == 0;
#endif
}

inline bool WordsAllZero32(const uint32_t* a) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const uint8_t* pa = reinterpret_cast<const uint8_t*>(a);
    uint8x16_t acc = vld1q_u8(pa);
    for (size_t off = 16U; off < 128U; off += 16U) {
        acc = vorrq_u8(acc, vld1q_u8(pa + off));
    }
    return vmaxvq_u32(vreinterpretq_u32_u8(acc)) == 0U;
#elif defined(__SSE2__)
    const auto* pa = reinterpret_cast<const __m128i*>(a);
    __m128i acc = _mm_loadu_si128(pa);
    for (size_t i = 1U; i < 8U; ++i) {
        acc = _mm_or_si128(acc, _mm_loadu_si128(pa + i));
    }
    return _mm_movemask_epi8(_mm_cmpeq_epi8(acc, _mm_setzero_si128())) == 0xFFFF;
#else
    uint32_t acc = 0U;
    for (size_t i = 0U; i < 32U; ++i) acc |= a[i];
    return acc == 0U;
#endif
}

inline bool WordsAllZero26(const uint32_t* a) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const uint8_t* pa = reinterpret_cast<const uint8_t*>(a);
    uint8x16_t acc = vld1q_u8(pa);
    for (size_t off = 16U; off < 96U; off += 16U) {
        acc = vorrq_u8(acc, vld1q_u8(pa + off));
    }
    if (vmaxvq_u32(vreinterpretq_u32_u8(acc)) != 0U) return false;
    uint64_t tail = 0U;
    std::memcpy(&tail, pa + 96U, 8U);
    return tail == 0U;
#elif defined(__SSE2__)
    const auto* pa = reinterpret_cast<const __m128i*>(a);
    __m128i acc = _mm_loadu_si128(pa);
    for (size_t i = 1U; i < 6U; ++i) {
        acc = _mm_or_si128(acc, _mm_loadu_si128(pa + i));
    }
    if (_mm_movemask_epi8(_mm_cmpeq_epi8(acc, _mm_setzero_si128())) != 0xFFFF) {
        return false;
    }
    uint64_t tail = 0U;
    std::memcpy(&tail, a + 24U, 8U);
    return tail == 0U;
#else
    uint32_t acc = 0U;
    for (size_t i = 0U; i < 26U; ++i) acc |= a[i];
    return acc == 0U;
#endif
}

constexpr uint64_t kLightingHashMul = 0x9E3779B97F4A7C15ULL;
// Exact powers of kLightingHashMul (mod 2^64) for hashing all-zero 32-word
// and 26-word pages in 2 multiplies with identical output to HashLightingChunk.
constexpr uint64_t kLightingHashMulPow8 = 0x06D4B2611BEB6861ULL;
constexpr uint64_t kLightingHashMulPow7 = 0x5ECB31E4CCD2721DULL;
constexpr uint64_t kLightingHashMulPow6 = 0x4BE7956E30A337E9ULL;

inline void HashLightingChunk(const uint32_t* words, size_t wordCount,
                              uint64_t& h0, uint64_t& h1) noexcept {
    const size_t pairs = wordCount >> 1U;
    size_t i = 0U;
    for (; i + 1U < pairs; i += 2U) {
        uint64_t w0 = 0U;
        uint64_t w1 = 0U;
        std::memcpy(&w0, words + (i * 2U), sizeof(w0));
        std::memcpy(&w1, words + ((i + 1U) * 2U), sizeof(w1));
        h0 = (h0 ^ w0) * kLightingHashMul;
        h1 = (h1 ^ w1) * kLightingHashMul;
    }
    if (i < pairs) {
        uint64_t w0 = 0U;
        std::memcpy(&w0, words + (i * 2U), sizeof(w0));
        h0 = (h0 ^ w0) * kLightingHashMul;
    }
}

inline uint64_t FinalizeLightingHash(uint64_t h0, uint64_t h1) noexcept {
    uint64_t h = h0 ^ (h1 * 0xBF58476D1CE4E5B9ULL);
    h ^= h >> 30U;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27U;
    return h;
}

inline uint64_t HashLightingFlat(const uint32_t* lightingPtr) noexcept {
    uint64_t h0 = 0x243F6A8885A308D3ULL;
    uint64_t h1 = 0x13198A2E03707344ULL;
    HashLightingChunk(lightingPtr, kLightingRegisterCount, h0, h1);
    return FinalizeLightingHash(h0, h1);
}

inline uint64_t HashLightingPaged(uint8_t zeroPageMask,
                                  const uint32_t* page10,
                                  const uint32_t* page11,
                                  const uint32_t* page12,
                                  const uint32_t* page13,
                                  const uint32_t* page14) noexcept {
    constexpr size_t kLastPageWords = kLightingRegisterCount - 128U;
    static_assert(kLastPageWords == 26U);
    uint64_t h0 = 0x243F6A8885A308D3ULL;
    uint64_t h1 = 0x13198A2E03707344ULL;
    if ((zeroPageMask & 1U) != 0U) {
        h0 *= kLightingHashMulPow8;
        h1 *= kLightingHashMulPow8;
    } else {
        HashLightingChunk(page10, 32U, h0, h1);
    }
    if ((zeroPageMask & 2U) != 0U) {
        h0 *= kLightingHashMulPow8;
        h1 *= kLightingHashMulPow8;
    } else {
        HashLightingChunk(page11, 32U, h0, h1);
    }
    if ((zeroPageMask & 4U) != 0U) {
        h0 *= kLightingHashMulPow8;
        h1 *= kLightingHashMulPow8;
    } else {
        HashLightingChunk(page12, 32U, h0, h1);
    }
    if ((zeroPageMask & 8U) != 0U) {
        h0 *= kLightingHashMulPow8;
        h1 *= kLightingHashMulPow8;
    } else {
        HashLightingChunk(page13, 32U, h0, h1);
    }
    if ((zeroPageMask & 16U) != 0U) {
        h0 *= kLightingHashMulPow7;
        h1 *= kLightingHashMulPow6;
    } else {
        HashLightingChunk(page14, kLastPageWords, h0, h1);
    }
    return FinalizeLightingHash(h0, h1);
}

void DecodeUncachedFromPages(uint32_t enable,
                             uint8_t knownZeroPageMask,
                             const uint32_t* page10,
                             const uint32_t* page11,
                             const uint32_t* page12,
                             const uint32_t* page13,
                             const uint32_t* page14,
                             PicaFragmentLightingState& state,
                             uint8_t& nonZeroLightMask,
                             bool& packedFloatsClean) noexcept {
    state.Enabled = (enable & 1U) != 0U && (page14[0x06U] & 1U) == 0U;
    state.ActiveLightCount =
        state.Enabled ? static_cast<uint8_t>((page14[0x02U] & 7U) + 1U) : 0U;
    state.Config0 = page14[0x03U];
    state.Config1 = page14[0x04U];
    state.GlobalAmbient = DecodeLightingColor(page14[0x00U]);
    state.ShadowFactorEnabled = (state.Config0 & 1U) != 0U;
    state.FresnelSelector = static_cast<uint8_t>((state.Config0 >> 2U) & 3U);
    state.EnvironmentConfiguration =
        static_cast<uint8_t>((state.Config0 >> 4U) & 0xFU);
    state.ShadowPrimary = ((state.Config0 >> 16U) & 1U) != 0U;
    state.ShadowSecondary = ((state.Config0 >> 17U) & 1U) != 0U;
    state.InvertShadow = ((state.Config0 >> 18U) & 1U) != 0U;
    state.ShadowAlpha = ((state.Config0 >> 19U) & 1U) != 0U;
    state.BumpTextureUnit = static_cast<uint8_t>((state.Config0 >> 22U) & 3U);
    state.ShadowTextureUnit = static_cast<uint8_t>((state.Config0 >> 24U) & 3U);
    state.ClampHighlights = ((state.Config0 >> 27U) & 1U) != 0U;
    state.BumpMode = static_cast<PicaLightingBumpMode>(
        (state.Config0 >> 28U) & 3U);
    state.RecalculateBumpVectors = ((state.Config0 >> 30U) & 1U) == 0U;

    const uint32_t permutation = page14[0x19U];
    state.LightPermutation = {
        static_cast<uint8_t>(permutation & 7U),
        static_cast<uint8_t>((permutation >> 4U) & 7U),
        static_cast<uint8_t>((permutation >> 8U) & 7U),
        static_cast<uint8_t>((permutation >> 12U) & 7U),
        static_cast<uint8_t>((permutation >> 16U) & 7U),
        static_cast<uint8_t>((permutation >> 20U) & 7U),
        static_cast<uint8_t>((permutation >> 24U) & 7U),
        static_cast<uint8_t>((permutation >> 28U) & 7U),
    };

    const uint32_t* const lightPages[4] = {page10, page11, page12, page13};
    const uint32_t invConfig1 = ~state.Config1;
    uint32_t invShadow = invConfig1;
    uint32_t invSpot = invConfig1 >> 8U;
    uint32_t invDist = invConfig1 >> 24U;
    uint8_t newNonZeroMask = 0U;
    bool floatsClean = true;
    for (size_t lightIndex = 0; lightIndex < state.Lights.size(); ++lightIndex) {
        auto& light = state.Lights[lightIndex];
        const uint8_t lightBit = static_cast<uint8_t>(1U << lightIndex);
        const uint32_t* lp = nullptr;
        uint32_t colorOr = 0U;
        uint32_t nonColorOr = 0U;
        bool allZero = (knownZeroPageMask & (1U << (lightIndex >> 1U))) != 0U;
        if (!allZero) {
            lp = lightPages[lightIndex >> 1U] + ((lightIndex & 1U) << 4U);
            colorOr = lp[0] | lp[1] | lp[2] | lp[3];
            nonColorOr =
                lp[4] | lp[5] | lp[6] | lp[7] | lp[9] | lp[10] | lp[11];
            allZero = (colorOr | nonColorOr) == 0U;
        }
        if (allZero) {
            if ((nonZeroLightMask & lightBit) != 0U) {
                light = {};
            }
        } else {
            newNonZeroMask |= lightBit;
            if (colorOr == 0U) {
                light.Specular0 = {};
                light.Specular1 = {};
                light.Diffuse = {};
                light.Ambient = {};
            } else {
                DecodeFourLightingColors(lp, light);
            }
            const uint32_t w4 = lp[4];
            const uint32_t w5 = lp[5];
            if ((w4 | w5) == 0U) {
                light.Position = {0.0F, 0.0F, 0.0F};
            } else {
                const uint32_t p0 = w4 & 0xFFFFU;
                const uint32_t p1 = w4 >> 16U;
                const uint32_t p2 = w5 & 0xFFFFU;
                if (((p0 & 0x7FFFU) > 0x7C00U) | (p0 == 0x8000U) |
                    ((p1 & 0x7FFFU) > 0x7C00U) | (p1 == 0x8000U) |
                    ((p2 & 0x7FFFU) > 0x7C00U) | (p2 == 0x8000U)) [[unlikely]] {
                    floatsClean = false;
                }
                light.Position = {DecodeFloat16(p0), DecodeFloat16(p1),
                                  DecodeFloat16(p2)};
            }
            const uint32_t w6 = lp[6];
            const uint32_t w7 = lp[7];
            if ((w6 | w7) == 0U) {
                light.SpotDirection = {0.0F, 0.0F, 0.0F};
            } else {
                light.SpotDirection = {
                    DecodeSignedFixed13(w6),
                    DecodeSignedFixed13(w6 >> 16U),
                    DecodeSignedFixed13(w7),
                };
            }
            const uint32_t w9 = lp[9];
            light.Directional = (w9 & 1U) != 0U;
            light.TwoSidedDiffuse = (w9 & 2U) != 0U;
            light.GeometricFactor0 = (w9 & 4U) != 0U;
            light.GeometricFactor1 = (w9 & 8U) != 0U;
            const uint32_t w10 = lp[10];
            const uint32_t w11 = lp[11];
            if ((w10 | w11) == 0U) {
                light.DistanceAttenuationBias = 0.0F;
                light.DistanceAttenuationScale = 0.0F;
            } else {
                const uint32_t a0 = w10 & 0xFFFFFU;
                const uint32_t a1 = w11 & 0xFFFFFU;
                if (((a0 & 0x7FFFFU) > 0x7F000U) | (a0 == 0x80000U) |
                    ((a1 & 0x7FFFFU) > 0x7F000U) | (a1 == 0x80000U)) [[unlikely]] {
                    floatsClean = false;
                }
                light.DistanceAttenuationBias = DecodeFloat20(a0);
                light.DistanceAttenuationScale = DecodeFloat20(a1);
            }
        }
        light.ShadowEnabled = (invShadow & 1U) != 0U;
        light.SpotAttenuationEnabled = (invSpot & 1U) != 0U;
        light.DistanceAttenuationEnabled = (invDist & 1U) != 0U;
        invShadow >>= 1U;
        invSpot >>= 1U;
        invDist >>= 1U;
    }
    nonZeroLightMask = newNonZeroMask;
    packedFloatsClean = floatsClean;

    uint32_t invAbsolute = ~page14[0x10U];
    uint32_t input = page14[0x11U];
    uint32_t scale = page14[0x12U];
    for (size_t index = 0; index < state.LutSamplers.size(); ++index) {
        auto& sampler = state.LutSamplers[index];
        sampler.AbsoluteInput = ((invAbsolute >> 1U) & 1U) != 0U;
        sampler.Input = static_cast<PicaLightingLutInput>(input & 7U);
        sampler.Scale = DecodeLutScale(static_cast<uint8_t>(scale & 7U));
        invAbsolute >>= 4U;
        input >>= 4U;
        scale >>= 4U;
    }
}

struct FragmentLightingDecodeSlot {
    bool Valid = false;
    // Bit k (0..4) is set iff page 10+k of Lighting is all zero.
    uint8_t ZeroPageMask = 0x1FU;
    // Bit i (0..7) is set iff State.Lights[i] has non-zero decoded payload.
    uint8_t NonZeroLightMask = 0U;
    // True iff none of the packed lighting uniform floats are NaN or -0.0f.
    bool PackedFloatsClean = true;
    uint64_t DataRevision = 0;
    uint64_t LightingHash = 0;
    std::array<uint32_t, kLightingRegisterCount> Lighting{};
    PicaFragmentLightingState State;
};

struct FragmentLightingPageL1Entry {
    std::array<uint64_t, 5> PageIds{};
    uint64_t DataRevision = 0U;
    uint8_t SlotIndex = 0U;
    bool Valid = false;
};

struct FragmentLightingDecodeCache {
    static constexpr size_t kContentSlots = 32U;
    static constexpr size_t kLegacySlots = 4U;
    static constexpr size_t kHashBuckets = 128U;
    static constexpr size_t kHashMask = kHashBuckets - 1U;
    static constexpr size_t kPageL1Slots = 64U;
    static_assert(kContentSlots <= 255U);
    FragmentLightingPageL1Entry LastPage{};
    std::array<uint8_t, kLegacySlots> LegacyOrder{0U, 1U, 2U, 3U};
    uint8_t LastSlotIndex = 0xFFU;
    std::array<FragmentLightingPageL1Entry, kPageL1Slots> PageL1{};
    // Open-addressed index into Slots: 0 = empty, 1..kContentSlots = slotIdx+1.
    // Load factor <= 25%, backward-shift deletion avoids tombstones and keeps
    // all kContentSlots resident with zero set-associative conflict evictions.
    std::array<uint8_t, kHashBuckets> HashIndex{};
    uint8_t NextVictim = 0U;
    std::array<FragmentLightingDecodeSlot, kContentSlots> Slots{};
    uint64_t LastReturnedRevision = 0;

    [[gnu::always_inline]] inline void PromoteLegacyOrder(uint8_t slotIdx) noexcept {
        if (LegacyOrder[0] == slotIdx || slotIdx >= kLegacySlots) {
            return;
        }
        size_t pos = 1U;
        while (pos < kLegacySlots - 1U && LegacyOrder[pos] != slotIdx) {
            ++pos;
        }
        for (size_t i = pos; i > 0U; --i) {
            LegacyOrder[i] = LegacyOrder[i - 1U];
        }
        LegacyOrder[0] = slotIdx;
    }

    void EraseFromIndex(uint8_t slotIdx, uint64_t lightingHash) noexcept {
        const uint8_t target = static_cast<uint8_t>(slotIdx + 1U);
        size_t pos = static_cast<size_t>(lightingHash) & kHashMask;
        while (HashIndex[pos] != target) {
            if (HashIndex[pos] == 0U) return;
            pos = (pos + 1U) & kHashMask;
        }
        size_t hole = pos;
        size_t cur = (hole + 1U) & kHashMask;
        while (HashIndex[cur] != 0U) {
            const uint8_t curEntry = HashIndex[cur];
            const size_t home =
                static_cast<size_t>(Slots[curEntry - 1U].LightingHash) & kHashMask;
            if (((hole - home) & kHashMask) < ((cur - home) & kHashMask)) {
                HashIndex[hole] = curEntry;
                hole = cur;
            }
            cur = (cur + 1U) & kHashMask;
        }
        HashIndex[hole] = 0U;
    }

    void InsertIntoIndex(uint8_t slotIdx, uint64_t lightingHash) noexcept {
        size_t pos = static_cast<size_t>(lightingHash) & kHashMask;
        while (HashIndex[pos] != 0U) {
            pos = (pos + 1U) & kHashMask;
        }
        HashIndex[pos] = static_cast<uint8_t>(slotIdx + 1U);
    }

    uint8_t AllocateSlot(bool useNewCaches) noexcept {
        uint8_t slotIdx = 0U;
        if (useNewCaches) {
            slotIdx = static_cast<uint8_t>(NextVictim & (kContentSlots - 1U));
            NextVictim = static_cast<uint8_t>((slotIdx + 1U) & (kContentSlots - 1U));
        } else {
            slotIdx = LegacyOrder[kLegacySlots - 1U];
            PromoteLegacyOrder(slotIdx);
        }
        auto& slot = Slots[slotIdx];
        if (slot.Valid) {
            EraseFromIndex(slotIdx, slot.LightingHash);
            slot.Valid = false;
        }
        return slotIdx;
    }

    static void RefreshEnable(FragmentLightingDecodeSlot& slot,
                              uint32_t enableReg) noexcept {
        const bool enabled =
            (enableReg & 1U) != 0U &&
            (slot.Lighting[0x1C6U - kFirstLightingRegister] & 1U) == 0U;
        slot.State.Enabled = enabled;
        slot.State.ActiveLightCount =
            enabled ? static_cast<uint8_t>(
                          (slot.Lighting[0x1C2U - kFirstLightingRegister] & 7U) + 1U)
                    : 0U;
    }
};

inline bool PagedPagesMatchSlot(const FragmentLightingDecodeSlot& slot,
                                uint8_t knownZeroMask,
                                const uint32_t* page10,
                                const uint32_t* page11,
                                const uint32_t* page12,
                                const uint32_t* page13,
                                const uint32_t* page14) noexcept {
    // Any incoming slot-0 page is guaranteed all-zero; reject in one op if the
    // cached slot's corresponding page has non-zero words.
    if ((knownZeroMask & ~slot.ZeroPageMask) != 0U) {
        return false;
    }
    if ((knownZeroMask & 16U) == 0U &&
        !WordsEqual26(page14, slot.Lighting.data() + 128U)) {
        return false;
    }
    if ((knownZeroMask & 1U) == 0U &&
        !WordsEqual32(page10, slot.Lighting.data())) {
        return false;
    }
    if ((knownZeroMask & 2U) == 0U &&
        !WordsEqual32(page11, slot.Lighting.data() + 32U)) {
        return false;
    }
    if ((knownZeroMask & 4U) == 0U &&
        !WordsEqual32(page12, slot.Lighting.data() + 64U)) {
        return false;
    }
    if ((knownZeroMask & 8U) == 0U &&
        !WordsEqual32(page13, slot.Lighting.data() + 96U)) {
        return false;
    }
    return true;
}

inline size_t HashLightingPageIds(uint64_t p0, uint64_t p1, uint64_t p2,
                                  uint64_t p3, uint64_t p4) noexcept {
    constexpr uint64_t kMul = 0x9E3779B97F4A7C15ULL;
    uint64_t h = (p0 ^ 0x243F6A8885A308D3ULL) * kMul;
    h = (h ^ p1) * kMul;
    h = (h ^ p2) * kMul;
    h = (h ^ p3) * kMul;
    h = (h ^ p4) * kMul;
    h ^= h >> 30U;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27U;
    return static_cast<size_t>(
        h & (FragmentLightingDecodeCache::kPageL1Slots - 1U));
}

uint64_t NextGlobalLightingRevision() noexcept {
    static std::atomic<uint64_t> counter{0U};
    return counter.fetch_add(1U, std::memory_order_relaxed) + 1U;
}

[[gnu::noinline]] FragmentLightingDecodeCache* CreateThreadLightingDecodeCache(
    std::unique_ptr<FragmentLightingDecodeCache>& storage) {
    storage = std::make_unique<FragmentLightingDecodeCache>();
    return storage.get();
}

[[gnu::always_inline]] inline FragmentLightingDecodeCache& ThreadLightingDecodeCache() {
    thread_local std::unique_ptr<FragmentLightingDecodeCache> cache;
    FragmentLightingDecodeCache* ptr = cache.get();
    if (ptr == nullptr) [[unlikely]] {
        ptr = CreateThreadLightingDecodeCache(cache);
    }
    return *ptr;
}

} // namespace

uint64_t LastDecodedPicaFragmentLightingDataRevision() noexcept {
    return ThreadLightingDecodeCache().LastReturnedRevision;
}

// One draw decodes the same registers several times (feature analysis,
// shader key, identity, uniforms). The decode is a pure function of the
// registers named above, so a per-thread O(1) PageL1 + conflict-free 32-slot
// content cache of [0x140..0x1D9] returns exactly what decoding again would
// while refreshing 0x08F in place without scanning or thrashing across
// multi-material scenes.
const PicaFragmentLightingState& DecodePicaFragmentLighting(
    std::span<const uint32_t> registers) {
    auto& cache = ThreadLightingDecodeCache();
    if (registers.size() < kRegisterCount) {
        cache.LastReturnedRevision = 0U;
        static const PicaFragmentLightingState empty{};
        return empty;
    }
    const bool useNewCaches = PicaAbCycle::UseNewCaches();
    const uint8_t activeSlots =
        useNewCaches ? static_cast<uint8_t>(FragmentLightingDecodeCache::kContentSlots)
                     : static_cast<uint8_t>(FragmentLightingDecodeCache::kLegacySlots);
    const uint32_t enable = registers[kEnableRegister];
    const uint32_t* lightingPtr = registers.data() + kFirstLightingRegister;
    if (cache.LastSlotIndex < activeSlots) {
        auto& lastSlot = cache.Slots[cache.LastSlotIndex];
        if (lastSlot.Valid &&
            WordsEqual26(lightingPtr + 128U, lastSlot.Lighting.data() + 128U) &&
            WordsEqual32(lightingPtr, lastSlot.Lighting.data()) &&
            WordsEqual32(lightingPtr + 32U, lastSlot.Lighting.data() + 32U) &&
            WordsEqual32(lightingPtr + 64U, lastSlot.Lighting.data() + 64U) &&
            WordsEqual32(lightingPtr + 96U, lastSlot.Lighting.data() + 96U)) {
            if (!useNewCaches) {
                cache.PromoteLegacyOrder(cache.LastSlotIndex);
            }
            FragmentLightingDecodeCache::RefreshEnable(lastSlot, enable);
            cache.LastReturnedRevision = lastSlot.DataRevision;
            return lastSlot.State;
        }
    }
    const uint64_t lightingHash = HashLightingFlat(lightingPtr);
    size_t bucket =
        static_cast<size_t>(lightingHash) & FragmentLightingDecodeCache::kHashMask;
    while (const uint8_t entry = cache.HashIndex[bucket]) {
        const uint8_t slotIdx = static_cast<uint8_t>(entry - 1U);
        if (slotIdx < activeSlots) {
            auto& slot = cache.Slots[slotIdx];
            if (slot.LightingHash == lightingHash &&
                WordsEqual26(lightingPtr + 128U, slot.Lighting.data() + 128U) &&
                WordsEqual32(lightingPtr, slot.Lighting.data()) &&
                WordsEqual32(lightingPtr + 32U, slot.Lighting.data() + 32U) &&
                WordsEqual32(lightingPtr + 64U, slot.Lighting.data() + 64U) &&
                WordsEqual32(lightingPtr + 96U, slot.Lighting.data() + 96U)) {
                if (!useNewCaches) {
                    cache.PromoteLegacyOrder(slotIdx);
                }
                cache.LastSlotIndex = slotIdx;
                FragmentLightingDecodeCache::RefreshEnable(slot, enable);
                cache.LastReturnedRevision = slot.DataRevision;
                return slot.State;
            }
        }
        bucket = (bucket + 1U) & FragmentLightingDecodeCache::kHashMask;
    }
    const uint8_t slotIdx = cache.AllocateSlot(useNewCaches);
    auto& slot = cache.Slots[slotIdx];
    DecodeUncachedFromPages(enable, 0U, lightingPtr, lightingPtr + 32U,
                            lightingPtr + 64U, lightingPtr + 96U,
                            lightingPtr + 128U, slot.State,
                            slot.NonZeroLightMask, slot.PackedFloatsClean);
    slot.LightingHash = lightingHash;
    std::memcpy(slot.Lighting.data(), lightingPtr,
                kLightingRegisterCount * sizeof(uint32_t));
    slot.ZeroPageMask =
        (WordsAllZero32(lightingPtr) ? uint8_t{1U} : uint8_t{0U}) |
        (WordsAllZero32(lightingPtr + 32U) ? uint8_t{2U} : uint8_t{0U}) |
        (WordsAllZero32(lightingPtr + 64U) ? uint8_t{4U} : uint8_t{0U}) |
        (WordsAllZero32(lightingPtr + 96U) ? uint8_t{8U} : uint8_t{0U}) |
        (WordsAllZero26(lightingPtr + 128U) ? uint8_t{16U} : uint8_t{0U});
    slot.DataRevision = NextGlobalLightingRevision();
    slot.Valid = true;
    cache.InsertIntoIndex(slotIdx, lightingHash);
    cache.LastSlotIndex = slotIdx;
    cache.LastReturnedRevision = slot.DataRevision;
    return slot.State;
}

const PicaFragmentLightingState& DecodePicaFragmentLighting(
    Renderer3ds::PicaPagedRegisterView registers, uint64_t& dataRevisionOut,
    bool* packedFloatsCleanOut) {
    auto& cache = ThreadLightingDecodeCache();
    if (!registers.Valid()) {
        cache.LastReturnedRevision = 0U;
        dataRevisionOut = 0U;
        if (packedFloatsCleanOut != nullptr) {
            *packedFloatsCleanOut = true;
        }
        static const PicaFragmentLightingState empty{};
        return empty;
    }
    const bool useNewCaches = PicaAbCycle::UseNewCaches();
    const uint8_t activeSlots =
        useNewCaches ? static_cast<uint8_t>(FragmentLightingDecodeCache::kContentSlots)
                     : static_cast<uint8_t>(FragmentLightingDecodeCache::kLegacySlots);
    const uint32_t enable = registers[kEnableRegister];
    const uint16_t s0 = registers.Slots[10U];
    const uint16_t s1 = registers.Slots[11U];
    const uint16_t s2 = registers.Slots[12U];
    const uint16_t s3 = registers.Slots[13U];
    const uint16_t s4 = registers.Slots[14U];
    const bool allZeroPages = (s0 | s1 | s2 | s3 | s4) == 0U;
    const uint64_t slabId = registers.ImmutableSlabId;
    uint64_t p0 = 0U, p1 = 0U, p2 = 0U, p3 = 0U, p4 = 0U;
    bool allCacheable = allZeroPages;
    if (!allZeroPages && slabId != 0U) {
        const uint64_t slabPrefix = slabId << 16U;
        p0 = s0 != 0U ? (slabPrefix | uint64_t{s0}) : 0U;
        p1 = s1 != 0U ? (slabPrefix | uint64_t{s1}) : 0U;
        p2 = s2 != 0U ? (slabPrefix | uint64_t{s2}) : 0U;
        p3 = s3 != 0U ? (slabPrefix | uint64_t{s3}) : 0U;
        p4 = s4 != 0U ? (slabPrefix | uint64_t{s4}) : 0U;
        constexpr uint64_t kUncacheable =
            Renderer3ds::PicaPagedRegisterView::UncacheablePageIdentity;
        allCacheable =
            slabPrefix != 0xFFFFFFFFFFFF0000ULL ||
            ((p0 != kUncacheable) & (p1 != kUncacheable) &
             (p2 != kUncacheable) & (p3 != kUncacheable) &
             (p4 != kUncacheable)) != 0;
    }
    size_t l1Idx = 0U;
    if (allCacheable) {
        if (cache.LastPage.Valid && cache.LastPage.SlotIndex < activeSlots &&
            ((cache.LastPage.PageIds[0] ^ p0) | (cache.LastPage.PageIds[1] ^ p1) |
             (cache.LastPage.PageIds[2] ^ p2) | (cache.LastPage.PageIds[3] ^ p3) |
             (cache.LastPage.PageIds[4] ^ p4)) == 0U) {
            auto& slot = cache.Slots[cache.LastPage.SlotIndex];
            if (slot.Valid && slot.DataRevision == cache.LastPage.DataRevision) {
                if (!useNewCaches) {
                    cache.PromoteLegacyOrder(cache.LastPage.SlotIndex);
                }
                cache.LastSlotIndex = cache.LastPage.SlotIndex;
                FragmentLightingDecodeCache::RefreshEnable(slot, enable);
                cache.LastReturnedRevision = slot.DataRevision;
                dataRevisionOut = slot.DataRevision;
                if (packedFloatsCleanOut != nullptr) {
                    *packedFloatsCleanOut = slot.PackedFloatsClean;
                }
                return slot.State;
            }
        }
        const size_t pageL1Mask =
            useNewCaches ? (FragmentLightingDecodeCache::kPageL1Slots - 1U) : 7U;
        l1Idx = HashLightingPageIds(p0, p1, p2, p3, p4) & pageL1Mask;
        const auto& tag = cache.PageL1[l1Idx];
        if (tag.Valid && tag.SlotIndex < activeSlots &&
            ((tag.PageIds[0] ^ p0) | (tag.PageIds[1] ^ p1) |
             (tag.PageIds[2] ^ p2) | (tag.PageIds[3] ^ p3) |
             (tag.PageIds[4] ^ p4)) == 0U) {
            auto& slot = cache.Slots[tag.SlotIndex];
            if (slot.Valid && slot.DataRevision == tag.DataRevision) {
                cache.LastPage = tag;
                cache.LastSlotIndex = tag.SlotIndex;
                if (!useNewCaches) {
                    cache.PromoteLegacyOrder(tag.SlotIndex);
                }
                FragmentLightingDecodeCache::RefreshEnable(slot, enable);
                cache.LastReturnedRevision = slot.DataRevision;
                dataRevisionOut = slot.DataRevision;
                if (packedFloatsCleanOut != nullptr) {
                    *packedFloatsCleanOut = slot.PackedFloatsClean;
                }
                return slot.State;
            }
        }
    }
    constexpr size_t kLastPageWords = kLightingRegisterCount - 128U;
    static_assert(kLastPageWords == 26U);
    const uint8_t knownZeroMask =
        (s0 == 0U ? uint8_t{1U} : uint8_t{0U}) |
        (s1 == 0U ? uint8_t{2U} : uint8_t{0U}) |
        (s2 == 0U ? uint8_t{4U} : uint8_t{0U}) |
        (s3 == 0U ? uint8_t{8U} : uint8_t{0U}) |
        (s4 == 0U ? uint8_t{16U} : uint8_t{0U});
    const uint32_t* const page10 = registers.Base + (size_t{s0} << 5U);
    const uint32_t* const page11 = registers.Base + (size_t{s1} << 5U);
    const uint32_t* const page12 = registers.Base + (size_t{s2} << 5U);
    const uint32_t* const page13 = registers.Base + (size_t{s3} << 5U);
    const uint32_t* const page14 = registers.Base + (size_t{s4} << 5U);
    if (!allCacheable && cache.LastSlotIndex < activeSlots) {
        auto& lastSlot = cache.Slots[cache.LastSlotIndex];
        if (lastSlot.Valid &&
            PagedPagesMatchSlot(lastSlot, knownZeroMask,
                                page10, page11, page12, page13, page14)) {
            if (!useNewCaches) {
                cache.PromoteLegacyOrder(cache.LastSlotIndex);
            }
            FragmentLightingDecodeCache::RefreshEnable(lastSlot, enable);
            cache.LastReturnedRevision = lastSlot.DataRevision;
            dataRevisionOut = lastSlot.DataRevision;
            if (packedFloatsCleanOut != nullptr) {
                *packedFloatsCleanOut = lastSlot.PackedFloatsClean;
            }
            return lastSlot.State;
        }
    }
    const uint64_t lightingHash =
        HashLightingPaged(knownZeroMask, page10, page11, page12, page13, page14);
    size_t bucket =
        static_cast<size_t>(lightingHash) & FragmentLightingDecodeCache::kHashMask;
    while (const uint8_t entry = cache.HashIndex[bucket]) {
        const uint8_t slotIdx = static_cast<uint8_t>(entry - 1U);
        if (slotIdx < activeSlots) {
            auto& slot = cache.Slots[slotIdx];
            if (slot.LightingHash == lightingHash &&
                PagedPagesMatchSlot(slot, knownZeroMask,
                                    page10, page11, page12, page13, page14)) {
                if (allCacheable) {
                    const FragmentLightingPageL1Entry tag{
                        {p0, p1, p2, p3, p4}, slot.DataRevision, slotIdx, true};
                    cache.PageL1[l1Idx] = tag;
                    cache.LastPage = tag;
                }
                if (!useNewCaches) {
                    cache.PromoteLegacyOrder(slotIdx);
                }
                cache.LastSlotIndex = slotIdx;
                FragmentLightingDecodeCache::RefreshEnable(slot, enable);
                cache.LastReturnedRevision = slot.DataRevision;
                dataRevisionOut = slot.DataRevision;
                if (packedFloatsCleanOut != nullptr) {
                    *packedFloatsCleanOut = slot.PackedFloatsClean;
                }
                return slot.State;
            }
        }
        bucket = (bucket + 1U) & FragmentLightingDecodeCache::kHashMask;
    }
    const uint8_t slotIdx = cache.AllocateSlot(useNewCaches);
    auto& slot = cache.Slots[slotIdx];
    DecodeUncachedFromPages(enable, knownZeroMask,
                            page10, page11, page12, page13, page14,
                            slot.State, slot.NonZeroLightMask,
                            slot.PackedFloatsClean);
    slot.LightingHash = lightingHash;
    const uint8_t prevZeroMask = slot.ZeroPageMask;
    uint8_t newZeroMask = knownZeroMask;
    const auto copyPage = [&](uint8_t bit, size_t offsetWords, size_t wordCount,
                              const uint32_t* src, bool is26) noexcept {
        if ((knownZeroMask & bit) != 0U) {
            if ((prevZeroMask & bit) == 0U) {
                std::memset(slot.Lighting.data() + offsetWords, 0,
                            wordCount * sizeof(uint32_t));
            }
        } else {
            std::memcpy(slot.Lighting.data() + offsetWords, src,
                        wordCount * sizeof(uint32_t));
            if (is26 ? WordsAllZero26(src) : WordsAllZero32(src)) {
                newZeroMask |= bit;
            }
        }
    };
    copyPage(1U, 0U, 32U, page10, false);
    copyPage(2U, 32U, 32U, page11, false);
    copyPage(4U, 64U, 32U, page12, false);
    copyPage(8U, 96U, 32U, page13, false);
    copyPage(16U, 128U, kLastPageWords, page14, true);
    slot.ZeroPageMask = newZeroMask;
    slot.DataRevision = NextGlobalLightingRevision();
    slot.Valid = true;
    cache.InsertIntoIndex(slotIdx, lightingHash);
    cache.LastSlotIndex = slotIdx;
    if (allCacheable) {
        const FragmentLightingPageL1Entry tag{
            {p0, p1, p2, p3, p4}, slot.DataRevision, slotIdx, true};
        cache.PageL1[l1Idx] = tag;
        cache.LastPage = tag;
    }
    cache.LastReturnedRevision = slot.DataRevision;
    dataRevisionOut = slot.DataRevision;
    if (packedFloatsCleanOut != nullptr) {
        *packedFloatsCleanOut = slot.PackedFloatsClean;
    }
    return slot.State;
}

const PicaFragmentLightingState& DecodePicaFragmentLighting(
    Renderer3ds::PicaPagedRegisterView registers) {
    uint64_t ignoredRevision = 0U;
    return DecodePicaFragmentLighting(registers, ignoredRevision, nullptr);
}

PicaLightingLutWriteCursor DecodePicaLightingLutWriteCursor(uint32_t value) {
    return { static_cast<uint8_t>(value & 0xFFU),
             static_cast<uint8_t>((value >> 8U) & 0x1FU) };
}

PicaLightingLutEntry DecodePicaLightingLutEntry(uint32_t value) {
    const int32_t magnitude =
        static_cast<int32_t>((value >> 12U) & 0x7FFU);
    const int32_t delta = (value & (1U << 23U)) != 0U
                              ? -magnitude
                              : magnitude;
    return { static_cast<float>(value & 0xFFFU) / 4095.0F,
             static_cast<float>(delta) / 2047.0F };
}

bool IsPicaLightingLutTableValid(uint8_t table) {
    return table == 0U || table == 1U || table == 3U ||
           (table >= 4U && table <= 6U) ||
           (table >= 8U && table <= 23U);
}

bool IsPicaLightingLutSamplerSupported(
    uint8_t environmentConfiguration, uint8_t table) {
    if (environmentConfiguration > 6U && environmentConfiguration != 8U) {
        return false;
    }
    if (table >= 16U && table <= 23U) {
        return true;
    }
    if (table >= 8U && table <= 15U) {
        return environmentConfiguration != 2U &&
               environmentConfiguration != 3U;
    }
    switch (static_cast<PicaLightingLutTable>(table)) {
    case PicaLightingLutTable::Distribution0:
        return environmentConfiguration != 1U;
    case PicaLightingLutTable::Distribution1:
        return environmentConfiguration != 0U &&
               environmentConfiguration != 1U &&
               environmentConfiguration != 5U;
    case PicaLightingLutTable::Fresnel:
        return environmentConfiguration != 0U &&
               environmentConfiguration != 2U &&
               environmentConfiguration != 4U;
    case PicaLightingLutTable::ReflectRed:
        return environmentConfiguration != 3U;
    case PicaLightingLutTable::ReflectGreen:
    case PicaLightingLutTable::ReflectBlue:
        return environmentConfiguration == 4U ||
               environmentConfiguration == 5U ||
               environmentConfiguration == 8U;
    default:
        return false;
    }
}

namespace {
uint64_t ComputePicaFragmentLightingStructuralKeyFromState(
    const PicaFragmentLightingState& state, uint64_t key) {
    const auto program = BuildPicaLightingProgram(state);
    for (const uint32_t word : program.Control) {
        key = HashWord(key, word);
    }
    for (const auto& light : program.Lights) {
        key = HashWord(key, light[0]);
        key = HashWord(key, light[1]);
    }
    for (const auto& lut : program.Luts) {
        for (const float component : lut) {
            uint32_t bits = 0U;
            std::copy_n(reinterpret_cast<const uint8_t*>(&component), sizeof(bits),
                        reinterpret_cast<uint8_t*>(&bits));
            key = HashWord(key, bits);
        }
    }
    return key;
}
} // namespace

uint64_t ComputePicaFragmentLightingStructuralKey(
    std::span<const uint32_t> registers) {
    constexpr uint64_t kFnvOffset = 1469598103934665603ULL;
    if (registers.size() < kRegisterCount) {
        return kFnvOffset;
    }
    const bool enabled = IsPicaFragmentLightingEnabled(registers);
    const uint64_t key = HashWord(kFnvOffset, enabled ? 1U : 0U);
    if (!enabled) {
        return key;
    }
    return ComputePicaFragmentLightingStructuralKeyFromState(
        DecodePicaFragmentLighting(registers), key);
}

uint64_t ComputePicaFragmentLightingStructuralKey(
    Renderer3ds::PicaPagedRegisterView registers) {
    constexpr uint64_t kFnvOffset = 1469598103934665603ULL;
    if (!registers.Valid()) {
        return kFnvOffset;
    }
    const bool enabled = IsPicaFragmentLightingEnabled(registers);
    const uint64_t key = HashWord(kFnvOffset, enabled ? 1U : 0U);
    if (!enabled) {
        return key;
    }
    return ComputePicaFragmentLightingStructuralKeyFromState(
        DecodePicaFragmentLighting(registers), key);
}

} // namespace Fast::Sm3dl
