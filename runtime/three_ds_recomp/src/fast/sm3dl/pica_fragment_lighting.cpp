#include "fast/sm3dl/pica_fragment_lighting.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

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

float DecodeSignedFixed13(uint32_t raw) {
    int32_t value = static_cast<int32_t>(raw & 0x1FFFU);
    if ((value & 0x1000) != 0) {
        value -= 0x2000;
    }
    return static_cast<float>(value) / 2047.0F;
}

PicaLightingColor DecodeLightingColor(uint32_t raw) {
    return { {
        static_cast<float>((raw >> 20U) & 0xFFU) / 255.0F,
        static_cast<float>((raw >> 10U) & 0xFFU) / 255.0F,
        static_cast<float>(raw & 0xFFU) / 255.0F,
    } };
}

float DecodeLutScale(uint8_t value) {
    switch (value & 7U) {
    case 0: return 1.0F;
    case 1: return 2.0F;
    case 2: return 4.0F;
    case 3: return 8.0F;
    case 6: return 0.25F;
    case 7: return 0.5F;
    default: return 1.0F;
    }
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

template <typename RegisterSource>
void DecodeUncachedInto(const RegisterSource& registers,
                        PicaFragmentLightingState& state) {
    state.Enabled = (Register(registers, 0x08FU) & 1U) != 0U &&
                    (Register(registers, 0x1C6U) & 1U) == 0U;
    state.ActiveLightCount = state.Enabled
                                 ? static_cast<uint8_t>(
                                       (Register(registers, 0x1C2U) & 7U) + 1U)
                                 : 0U;
    state.Config0 = Register(registers, 0x1C3U);
    state.Config1 = Register(registers, 0x1C4U);
    state.GlobalAmbient = DecodeLightingColor(Register(registers, 0x1C0U));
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

    const uint32_t permutation = Register(registers, 0x1D9U);
    for (size_t slot = 0; slot < state.LightPermutation.size(); ++slot) {
        state.LightPermutation[slot] =
            static_cast<uint8_t>((permutation >> (slot * 4U)) & 7U);
    }

    for (size_t lightIndex = 0; lightIndex < state.Lights.size(); ++lightIndex) {
        const size_t base = kLightBase + lightIndex * kLightStride;
        auto& light = state.Lights[lightIndex];
        light.Specular0 = DecodeLightingColor(Register(registers, base));
        light.Specular1 = DecodeLightingColor(Register(registers, base + 1U));
        light.Diffuse = DecodeLightingColor(Register(registers, base + 2U));
        light.Ambient = DecodeLightingColor(Register(registers, base + 3U));
        const uint32_t xy = Register(registers, base + 4U);
        light.Position = { DecodeFloat16(xy), DecodeFloat16(xy >> 16U),
                           DecodeFloat16(Register(registers, base + 5U)) };
        const uint32_t spotXy = Register(registers, base + 6U);
        light.SpotDirection = {
            DecodeSignedFixed13(spotXy),
            DecodeSignedFixed13(spotXy >> 16U),
            DecodeSignedFixed13(Register(registers, base + 7U)),
        };
        const uint32_t config = Register(registers, base + 9U);
        light.Directional = (config & 1U) != 0U;
        light.TwoSidedDiffuse = (config & 2U) != 0U;
        light.GeometricFactor0 = (config & 4U) != 0U;
        light.GeometricFactor1 = (config & 8U) != 0U;
        light.DistanceAttenuationBias =
            DecodeFloat20(Register(registers, base + 10U));
        light.DistanceAttenuationScale =
            DecodeFloat20(Register(registers, base + 11U));
        light.ShadowEnabled = ((state.Config1 >> lightIndex) & 1U) == 0U;
        light.SpotAttenuationEnabled =
            ((state.Config1 >> (8U + lightIndex)) & 1U) == 0U;
        light.DistanceAttenuationEnabled =
            ((state.Config1 >> (24U + lightIndex)) & 1U) == 0U;
    }

    constexpr std::array<uint8_t, 7> shifts{ 0, 4, 8, 12, 16, 20, 24 };
    const uint32_t absolute = Register(registers, 0x1D0U);
    const uint32_t input = Register(registers, 0x1D1U);
    const uint32_t scale = Register(registers, 0x1D2U);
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
    bool PageIdsValid = false;
    uint64_t DataRevision = 0;
    uint64_t LightingHash = 0;
    std::array<uint64_t, 5> PageIds{};
    std::array<uint32_t, kLightingRegisterCount> Lighting{};
    PicaFragmentLightingState State;
};

struct FragmentLightingDecodeCache {
    static constexpr size_t kSlots = 16U;
    std::array<FragmentLightingDecodeSlot, kSlots> Slots{};
    std::array<uint8_t, kSlots> Order{
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U,
        8U, 9U, 10U, 11U, 12U, 13U, 14U, 15U};
    uint64_t LastReturnedRevision = 0;

    void Promote(size_t pos) noexcept {
        if (pos == 0U) return;
        const uint8_t idx = Order[pos];
        for (size_t i = pos; i > 0U; --i) {
            Order[i] = Order[i - 1U];
        }
        Order[0] = idx;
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
// registers named above, so a per-thread 16-slot MRU cache of [0x140..0x1D9]
// returns exactly what decoding again would while refreshing 0x08F in place.
const PicaFragmentLightingState& DecodePicaFragmentLighting(
    std::span<const uint32_t> registers) {
    auto& cache = ThreadLightingDecodeCache();
    if (registers.size() < kRegisterCount) {
        cache.LastReturnedRevision = 0U;
        static const PicaFragmentLightingState empty{};
        return empty;
    }
    const uint32_t enable = registers[kEnableRegister];
    const uint32_t* lightingPtr = registers.data() + kFirstLightingRegister;
    const uint64_t lightingHash = HashLightingFlat(lightingPtr);
    for (size_t pos = 0; pos < FragmentLightingDecodeCache::kSlots; ++pos) {
        auto& slot = cache.Slots[cache.Order[pos]];
        if (!slot.Valid) continue;
        if (slot.LightingHash == lightingHash &&
            std::memcmp(lightingPtr, slot.Lighting.data(),
                        kLightingRegisterCount * sizeof(uint32_t)) == 0) {
            FragmentLightingDecodeCache::RefreshEnable(slot, enable);
            cache.Promote(pos);
            cache.LastReturnedRevision = slot.DataRevision;
            return slot.State;
        }
    }
    const size_t victimPos = FragmentLightingDecodeCache::kSlots - 1U;
    auto& slot = cache.Slots[cache.Order[victimPos]];
    DecodeUncachedInto(registers, slot.State);
    slot.PageIdsValid = false;
    slot.LightingHash = lightingHash;
    std::memcpy(slot.Lighting.data(), lightingPtr,
                kLightingRegisterCount * sizeof(uint32_t));
    slot.DataRevision = NextGlobalLightingRevision();
    slot.Valid = true;
    cache.Promote(victimPos);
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
    const auto matchesPageIds = [p0, p1, p2, p3, p4](
                                    const FragmentLightingDecodeSlot& s) noexcept {
        return ((s.PageIds[0] ^ p0) | (s.PageIds[1] ^ p1) |
                (s.PageIds[2] ^ p2) | (s.PageIds[3] ^ p3) |
                (s.PageIds[4] ^ p4)) == 0U;
    };
    if (allCacheable) {
        auto& mru = cache.Slots[cache.Order[0]];
        if (mru.Valid && mru.PageIdsValid && matchesPageIds(mru)) {
            FragmentLightingDecodeCache::RefreshEnable(mru, enable);
            cache.LastReturnedRevision = mru.DataRevision;
            dataRevisionOut = mru.DataRevision;
            return mru.State;
        }
        for (size_t pos = 1U; pos < FragmentLightingDecodeCache::kSlots; ++pos) {
            auto& slot = cache.Slots[cache.Order[pos]];
            if (slot.Valid && slot.PageIdsValid && matchesPageIds(slot)) {
                FragmentLightingDecodeCache::RefreshEnable(slot, enable);
                cache.Promote(pos);
                cache.LastReturnedRevision = slot.DataRevision;
                dataRevisionOut = slot.DataRevision;
                return slot.State;
            }
        }
    }
    const std::array<uint64_t, 5> pageIds{p0, p1, p2, p3, p4};
    constexpr size_t kLastPageWords = kLightingRegisterCount - 128U;
    const uint32_t* const page10 = registers.Page(10U).data();
    const uint32_t* const page11 = registers.Page(11U).data();
    const uint32_t* const page12 = registers.Page(12U).data();
    const uint32_t* const page13 = registers.Page(13U).data();
    const uint32_t* const page14 = registers.Page(14U).data();
    const uint64_t lightingHash =
        HashLightingPaged(page10, page11, page12, page13, page14);
    for (size_t pos = 0; pos < FragmentLightingDecodeCache::kSlots; ++pos) {
        auto& slot = cache.Slots[cache.Order[pos]];
        if (!slot.Valid || slot.LightingHash != lightingHash) continue;
        if (std::memcmp(page14, slot.Lighting.data() + 128U,
                        kLastPageWords * sizeof(uint32_t)) == 0 &&
            std::memcmp(page10, slot.Lighting.data(),
                        32U * sizeof(uint32_t)) == 0 &&
            std::memcmp(page11, slot.Lighting.data() + 32U,
                        32U * sizeof(uint32_t)) == 0 &&
            std::memcmp(page12, slot.Lighting.data() + 64U,
                        32U * sizeof(uint32_t)) == 0 &&
            std::memcmp(page13, slot.Lighting.data() + 96U,
                        32U * sizeof(uint32_t)) == 0) {
            if (allCacheable) {
                slot.PageIds = pageIds;
                slot.PageIdsValid = true;
            }
            FragmentLightingDecodeCache::RefreshEnable(slot, enable);
            cache.Promote(pos);
            cache.LastReturnedRevision = slot.DataRevision;
            dataRevisionOut = slot.DataRevision;
            return slot.State;
        }
    }
    const size_t victimPos = FragmentLightingDecodeCache::kSlots - 1U;
    auto& slot = cache.Slots[cache.Order[victimPos]];
    DecodeUncachedInto(registers, slot.State);
    slot.PageIds = pageIds;
    slot.PageIdsValid = allCacheable;
    slot.LightingHash = lightingHash;
    for (size_t p = 0; p < 4U; ++p) {
        std::memcpy(slot.Lighting.data() + p * 32U,
                    registers.Page(10U + p).data(), 32U * sizeof(uint32_t));
    }
    std::memcpy(slot.Lighting.data() + 128U, registers.Page(14U).data(),
                kLastPageWords * sizeof(uint32_t));
    slot.DataRevision = NextGlobalLightingRevision();
    slot.Valid = true;
    cache.Promote(victimPos);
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
