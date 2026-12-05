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

inline PicaLightingColor DecodeLightingColor(uint32_t raw) noexcept {
    // Bit-exact with static_cast<float>(byte) / 255.0F for all [0, 255],
    // avoiding both float division and a 1 KiB lookup table in L1D.
    constexpr double kInv255 = 1.0 / 255.0;
    return { {
        static_cast<float>(static_cast<double>((raw >> 20U) & 0xFFU) * kInv255),
        static_cast<float>(static_cast<double>((raw >> 10U) & 0xFFU) * kInv255),
        static_cast<float>(static_cast<double>(raw & 0xFFU) * kInv255),
    } };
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

inline void HashLightingChunk(const uint32_t* words, size_t wordCount,
                              uint64_t& h0, uint64_t& h1) noexcept {
    constexpr uint64_t kMul = 0x9E3779B97F4A7C15ULL;
    const size_t pairs = wordCount >> 1U;
    size_t i = 0U;
    for (; i + 1U < pairs; i += 2U) {
        uint64_t w0 = 0U;
        uint64_t w1 = 0U;
        std::memcpy(&w0, words + (i * 2U), sizeof(w0));
        std::memcpy(&w1, words + ((i + 1U) * 2U), sizeof(w1));
        h0 = (h0 ^ w0) * kMul;
        h1 = (h1 ^ w1) * kMul;
    }
    if (i < pairs) {
        uint64_t w0 = 0U;
        std::memcpy(&w0, words + (i * 2U), sizeof(w0));
        h0 = (h0 ^ w0) * kMul;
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

inline uint64_t HashLightingPaged(const uint32_t* page10,
                                  const uint32_t* page11,
                                  const uint32_t* page12,
                                  const uint32_t* page13,
                                  const uint32_t* page14) noexcept {
    constexpr size_t kLastPageWords = kLightingRegisterCount - 128U;
    uint64_t h0 = 0x243F6A8885A308D3ULL;
    uint64_t h1 = 0x13198A2E03707344ULL;
    HashLightingChunk(page10, 32U, h0, h1);
    HashLightingChunk(page11, 32U, h0, h1);
    HashLightingChunk(page12, 32U, h0, h1);
    HashLightingChunk(page13, 32U, h0, h1);
    HashLightingChunk(page14, kLastPageWords, h0, h1);
    return FinalizeLightingHash(h0, h1);
}

void DecodeUncachedFromPages(uint32_t enable,
                             const uint32_t* page10,
                             const uint32_t* page11,
                             const uint32_t* page12,
                             const uint32_t* page13,
                             const uint32_t* page14,
                             PicaFragmentLightingState& state) noexcept {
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
    for (size_t slot = 0; slot < state.LightPermutation.size(); ++slot) {
        state.LightPermutation[slot] =
            static_cast<uint8_t>((permutation >> (slot * 4U)) & 7U);
    }

    const uint32_t* const lightPages[4] = {page10, page11, page12, page13};
    const uint32_t config1 = state.Config1;
    for (size_t lightIndex = 0; lightIndex < state.Lights.size(); ++lightIndex) {
        const uint32_t* const lp =
            lightPages[lightIndex >> 1U] + ((lightIndex & 1U) << 4U);
        auto& light = state.Lights[lightIndex];
        const uint32_t w0 = lp[0];
        const uint32_t w1 = lp[1];
        const uint32_t w2 = lp[2];
        const uint32_t w3 = lp[3];
        const uint32_t w4 = lp[4];
        const uint32_t w5 = lp[5];
        const uint32_t w6 = lp[6];
        const uint32_t w7 = lp[7];
        const uint32_t w9 = lp[9];
        const uint32_t w10 = lp[10];
        const uint32_t w11 = lp[11];
        if ((w0 | w1 | w2 | w3 | w4 | w5 | w6 | w7 | w9 | w10 | w11) == 0U) {
            light = {};
        } else {
            light.Specular0 = DecodeLightingColor(w0);
            light.Specular1 = DecodeLightingColor(w1);
            light.Diffuse = DecodeLightingColor(w2);
            light.Ambient = DecodeLightingColor(w3);
            light.Position = { DecodeFloat16(w4), DecodeFloat16(w4 >> 16U),
                               DecodeFloat16(w5) };
            light.SpotDirection = {
                DecodeSignedFixed13(w6),
                DecodeSignedFixed13(w6 >> 16U),
                DecodeSignedFixed13(w7),
            };
            light.Directional = (w9 & 1U) != 0U;
            light.TwoSidedDiffuse = (w9 & 2U) != 0U;
            light.GeometricFactor0 = (w9 & 4U) != 0U;
            light.GeometricFactor1 = (w9 & 8U) != 0U;
            light.DistanceAttenuationBias = DecodeFloat20(w10);
            light.DistanceAttenuationScale = DecodeFloat20(w11);
        }
        light.ShadowEnabled = ((config1 >> lightIndex) & 1U) == 0U;
        light.SpotAttenuationEnabled =
            ((config1 >> (8U + lightIndex)) & 1U) == 0U;
        light.DistanceAttenuationEnabled =
            ((config1 >> (24U + lightIndex)) & 1U) == 0U;
    }

    constexpr std::array<uint8_t, 7> shifts{ 0, 4, 8, 12, 16, 20, 24 };
    const uint32_t absolute = page14[0x10U];
    const uint32_t input = page14[0x11U];
    const uint32_t scale = page14[0x12U];
    for (size_t index = 0; index < state.LutSamplers.size(); ++index) {
        const uint8_t shift = shifts[index];
        auto& sampler = state.LutSamplers[index];
        sampler.AbsoluteInput = ((absolute >> (shift + 1U)) & 1U) == 0U;
        sampler.Input = static_cast<PicaLightingLutInput>(
            (input >> shift) & 7U);
        sampler.Scale = DecodeLutScale(
            static_cast<uint8_t>((scale >> shift) & 7U));
    }
}

struct FragmentLightingDecodeSlot {
    bool Valid = false;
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

    inline void PromoteLegacyOrder(uint8_t slotIdx) noexcept {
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

FragmentLightingDecodeCache& ThreadLightingDecodeCache() {
    thread_local std::unique_ptr<FragmentLightingDecodeCache> cache;
    if (cache == nullptr) [[unlikely]] {
        cache = std::make_unique<FragmentLightingDecodeCache>();
    }
    return *cache;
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
    DecodeUncachedFromPages(enable, lightingPtr, lightingPtr + 32U,
                            lightingPtr + 64U, lightingPtr + 96U,
                            lightingPtr + 128U, slot.State);
    slot.LightingHash = lightingHash;
    std::memcpy(slot.Lighting.data(), lightingPtr,
                kLightingRegisterCount * sizeof(uint32_t));
    slot.DataRevision = NextGlobalLightingRevision();
    slot.Valid = true;
    cache.InsertIntoIndex(slotIdx, lightingHash);
    cache.LastSlotIndex = slotIdx;
    cache.LastReturnedRevision = slot.DataRevision;
    return slot.State;
}

const PicaFragmentLightingState& DecodePicaFragmentLighting(
    Renderer3ds::PicaPagedRegisterView registers, uint64_t& dataRevisionOut) {
    auto& cache = ThreadLightingDecodeCache();
    if (!registers.Valid()) {
        cache.LastReturnedRevision = 0U;
        dataRevisionOut = 0U;
        static const PicaFragmentLightingState empty{};
        return empty;
    }
    const bool useNewCaches = PicaAbCycle::UseNewCaches();
    const uint8_t activeSlots =
        useNewCaches ? static_cast<uint8_t>(FragmentLightingDecodeCache::kContentSlots)
                     : static_cast<uint8_t>(FragmentLightingDecodeCache::kLegacySlots);
    const uint32_t enable = registers[kEnableRegister];
    const uint64_t p0 = registers.PageIdentity(10U);
    const uint64_t p1 = registers.PageIdentity(11U);
    const uint64_t p2 = registers.PageIdentity(12U);
    const uint64_t p3 = registers.PageIdentity(13U);
    const uint64_t p4 = registers.PageIdentity(14U);
    constexpr uint64_t kUncacheable =
        Renderer3ds::PicaPagedRegisterView::UncacheablePageIdentity;
    const bool allCacheable =
        ((p0 != kUncacheable) & (p1 != kUncacheable) & (p2 != kUncacheable) &
         (p3 != kUncacheable) & (p4 != kUncacheable)) != 0;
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
                return slot.State;
            }
        }
    }
    constexpr size_t kLastPageWords = kLightingRegisterCount - 128U;
    static_assert(kLastPageWords == 26U);
    const uint32_t* const page10 = registers.Page(10U).data();
    const uint32_t* const page11 = registers.Page(11U).data();
    const uint32_t* const page12 = registers.Page(12U).data();
    const uint32_t* const page13 = registers.Page(13U).data();
    const uint32_t* const page14 = registers.Page(14U).data();
    if (!allCacheable && cache.LastSlotIndex < activeSlots) {
        auto& lastSlot = cache.Slots[cache.LastSlotIndex];
        if (lastSlot.Valid &&
            WordsEqual26(page14, lastSlot.Lighting.data() + 128U) &&
            WordsEqual32(page10, lastSlot.Lighting.data()) &&
            WordsEqual32(page11, lastSlot.Lighting.data() + 32U) &&
            WordsEqual32(page12, lastSlot.Lighting.data() + 64U) &&
            WordsEqual32(page13, lastSlot.Lighting.data() + 96U)) {
            if (!useNewCaches) {
                cache.PromoteLegacyOrder(cache.LastSlotIndex);
            }
            FragmentLightingDecodeCache::RefreshEnable(lastSlot, enable);
            cache.LastReturnedRevision = lastSlot.DataRevision;
            dataRevisionOut = lastSlot.DataRevision;
            return lastSlot.State;
        }
    }
    const uint64_t lightingHash =
        HashLightingPaged(page10, page11, page12, page13, page14);
    size_t bucket =
        static_cast<size_t>(lightingHash) & FragmentLightingDecodeCache::kHashMask;
    while (const uint8_t entry = cache.HashIndex[bucket]) {
        const uint8_t slotIdx = static_cast<uint8_t>(entry - 1U);
        if (slotIdx < activeSlots) {
            auto& slot = cache.Slots[slotIdx];
            if (slot.LightingHash == lightingHash &&
                WordsEqual26(page14, slot.Lighting.data() + 128U) &&
                WordsEqual32(page10, slot.Lighting.data()) &&
                WordsEqual32(page11, slot.Lighting.data() + 32U) &&
                WordsEqual32(page12, slot.Lighting.data() + 64U) &&
                WordsEqual32(page13, slot.Lighting.data() + 96U)) {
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
                return slot.State;
            }
        }
        bucket = (bucket + 1U) & FragmentLightingDecodeCache::kHashMask;
    }
    const uint8_t slotIdx = cache.AllocateSlot(useNewCaches);
    auto& slot = cache.Slots[slotIdx];
    DecodeUncachedFromPages(enable, page10, page11, page12, page13, page14,
                            slot.State);
    slot.LightingHash = lightingHash;
    std::memcpy(slot.Lighting.data(), page10, 32U * sizeof(uint32_t));
    std::memcpy(slot.Lighting.data() + 32U, page11, 32U * sizeof(uint32_t));
    std::memcpy(slot.Lighting.data() + 64U, page12, 32U * sizeof(uint32_t));
    std::memcpy(slot.Lighting.data() + 96U, page13, 32U * sizeof(uint32_t));
    std::memcpy(slot.Lighting.data() + 128U, page14,
                kLastPageWords * sizeof(uint32_t));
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
    return slot.State;
}

const PicaFragmentLightingState& DecodePicaFragmentLighting(
    Renderer3ds::PicaPagedRegisterView registers) {
    uint64_t ignoredRevision = 0U;
    return DecodePicaFragmentLighting(registers, ignoredRevision);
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
