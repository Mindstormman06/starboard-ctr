// Copyright Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <nlohmann/json.hpp>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif
#include "audio_core/hle/mixers.h"
#include "common/assert.h"
#include "common/logging/log.h"

namespace AudioCore::HLE {

namespace {

void SetStateError(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

void TransposeAuxReturn(QuadFrame32& dst, const IntermediateMixSamples::Samples& src) noexcept {
    static_assert(samples_per_frame % 4 == 0);
    static_assert(sizeof(s32_le) == sizeof(s32));
#if defined(__aarch64__) && defined(__ARM_NEON)
    if constexpr (std::endian::native == std::endian::little) {
        const auto* c0 = reinterpret_cast<const s32*>(src.pcm32[0]);
        const auto* c1 = reinterpret_cast<const s32*>(src.pcm32[1]);
        const auto* c2 = reinterpret_cast<const s32*>(src.pcm32[2]);
        const auto* c3 = reinterpret_cast<const s32*>(src.pcm32[3]);
        for (std::size_t s = 0; s < samples_per_frame; s += 4) {
            int32x4x4_t v;
            v.val[0] = vld1q_s32(c0 + s);
            v.val[1] = vld1q_s32(c1 + s);
            v.val[2] = vld1q_s32(c2 + s);
            v.val[3] = vld1q_s32(c3 + s);
            vst4q_s32(dst[s].data(), v);
        }
        return;
    }
#elif defined(__SSE2__)
    if constexpr (std::endian::native == std::endian::little) {
        const auto* c0 = reinterpret_cast<const char*>(src.pcm32[0]);
        const auto* c1 = reinterpret_cast<const char*>(src.pcm32[1]);
        const auto* c2 = reinterpret_cast<const char*>(src.pcm32[2]);
        const auto* c3 = reinterpret_cast<const char*>(src.pcm32[3]);
        for (std::size_t s = 0; s < samples_per_frame; s += 4) {
            __m128i r0, r1, r2, r3;
            std::memcpy(&r0, c0 + s * 4, 16);
            std::memcpy(&r1, c1 + s * 4, 16);
            std::memcpy(&r2, c2 + s * 4, 16);
            std::memcpy(&r3, c3 + s * 4, 16);
            const __m128i t0 = _mm_unpacklo_epi32(r0, r1);
            const __m128i t1 = _mm_unpackhi_epi32(r0, r1);
            const __m128i t2 = _mm_unpacklo_epi32(r2, r3);
            const __m128i t3 = _mm_unpackhi_epi32(r2, r3);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst[s + 0].data()), _mm_unpacklo_epi64(t0, t2));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst[s + 1].data()), _mm_unpackhi_epi64(t0, t2));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst[s + 2].data()), _mm_unpacklo_epi64(t1, t3));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst[s + 3].data()), _mm_unpackhi_epi64(t1, t3));
        }
        return;
    }
#endif
    for (std::size_t sample = 0; sample < samples_per_frame; sample++) {
        for (std::size_t channel = 0; channel < 4; channel++) {
            dst[sample][channel] = src.pcm32[channel][sample];
        }
    }
}

void TransposeAuxSend(IntermediateMixSamples::Samples& dst, const QuadFrame32& src) noexcept {
    static_assert(samples_per_frame % 4 == 0);
    static_assert(sizeof(s32_le) == sizeof(s32));
#if defined(__aarch64__) && defined(__ARM_NEON)
    if constexpr (std::endian::native == std::endian::little) {
        auto* c0 = reinterpret_cast<s32*>(dst.pcm32[0]);
        auto* c1 = reinterpret_cast<s32*>(dst.pcm32[1]);
        auto* c2 = reinterpret_cast<s32*>(dst.pcm32[2]);
        auto* c3 = reinterpret_cast<s32*>(dst.pcm32[3]);
        for (std::size_t s = 0; s < samples_per_frame; s += 4) {
            const int32x4x4_t v = vld4q_s32(src[s].data());
            vst1q_s32(c0 + s, v.val[0]);
            vst1q_s32(c1 + s, v.val[1]);
            vst1q_s32(c2 + s, v.val[2]);
            vst1q_s32(c3 + s, v.val[3]);
        }
        return;
    }
#elif defined(__SSE2__)
    if constexpr (std::endian::native == std::endian::little) {
        auto* c0 = reinterpret_cast<char*>(dst.pcm32[0]);
        auto* c1 = reinterpret_cast<char*>(dst.pcm32[1]);
        auto* c2 = reinterpret_cast<char*>(dst.pcm32[2]);
        auto* c3 = reinterpret_cast<char*>(dst.pcm32[3]);
        for (std::size_t s = 0; s < samples_per_frame; s += 4) {
            const __m128i r0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src[s + 0].data()));
            const __m128i r1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src[s + 1].data()));
            const __m128i r2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src[s + 2].data()));
            const __m128i r3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src[s + 3].data()));
            const __m128i t0 = _mm_unpacklo_epi32(r0, r1);
            const __m128i t1 = _mm_unpackhi_epi32(r0, r1);
            const __m128i t2 = _mm_unpacklo_epi32(r2, r3);
            const __m128i t3 = _mm_unpackhi_epi32(r2, r3);
            const __m128i o0 = _mm_unpacklo_epi64(t0, t2);
            const __m128i o1 = _mm_unpackhi_epi64(t0, t2);
            const __m128i o2 = _mm_unpacklo_epi64(t1, t3);
            const __m128i o3 = _mm_unpackhi_epi64(t1, t3);
            std::memcpy(c0 + s * 4, &o0, 16);
            std::memcpy(c1 + s * 4, &o1, 16);
            std::memcpy(c2 + s * 4, &o2, 16);
            std::memcpy(c3 + s * 4, &o3, 16);
        }
        return;
    }
#endif
    for (std::size_t sample = 0; sample < samples_per_frame; sample++) {
        for (std::size_t channel = 0; channel < 4; channel++) {
            dst.pcm32[channel][sample] = src[sample][channel];
        }
    }
}

} // namespace

void Mixers::Reset() {
    current_frame.fill({});
    state = {};
}

void Mixers::Sleep() {
    backup_state = state;
    backup_frame = current_frame;
}

void Mixers::Wakeup() {
    state = backup_state;
    current_frame = backup_frame;
    backup_state = {};
    backup_frame.fill({});
}

nlohmann::json Mixers::CaptureState() const {
    const auto captureMixerState = [](const MixerState& mixer) {
        return nlohmann::json{
            {"intermediate_mixer_volume", mixer.intermediate_mixer_volume},
            {"aux_bus_enable", mixer.aux_bus_enable},
            {"intermediate_mix_buffer", mixer.intermediate_mix_buffer},
            {"output_format", static_cast<uint32_t>(mixer.output_format)},
        };
    };
    return {
        {"schema", "azahar_hle_mixers_v1"},
        {"current_frame", current_frame},
        {"backup_frame", backup_frame},
        {"state", captureMixerState(state)},
        {"backup_state", captureMixerState(backup_state)},
    };
}

bool Mixers::RestoreState(const nlohmann::json& snapshot,
                          std::string* error) {
    try {
        if (!snapshot.is_object() ||
            snapshot.value("schema", std::string{}) !=
                "azahar_hle_mixers_v1") {
            SetStateError(error, "invalid HLE mixer state schema");
            return false;
        }
        const auto decodeMixerState = [&](const nlohmann::json& encoded,
                                          MixerState& output) {
            MixerState restored{};
            restored.intermediate_mixer_volume =
                encoded.at("intermediate_mixer_volume")
                    .get<std::array<float, 3>>();
            restored.aux_bus_enable =
                encoded.at("aux_bus_enable").get<std::array<bool, 2>>();
            restored.intermediate_mix_buffer =
                encoded.at("intermediate_mix_buffer")
                    .get<std::array<QuadFrame32, 3>>();
            const auto outputFormat = encoded.at("output_format").get<uint32_t>();
            if (outputFormat > static_cast<uint32_t>(OutputFormat::Surround)) {
                SetStateError(error, "invalid output format in HLE mixer state");
                return false;
            }
            restored.output_format = static_cast<OutputFormat>(outputFormat);
            output = std::move(restored);
            return true;
        };

        MixerState restoredState{};
        MixerState restoredBackupState{};
        if (!decodeMixerState(snapshot.at("state"), restoredState) ||
            !decodeMixerState(snapshot.at("backup_state"),
                              restoredBackupState)) {
            return false;
        }
        const auto restoredCurrentFrame =
            snapshot.at("current_frame").get<StereoFrame16>();
        const auto restoredBackupFrame =
            snapshot.at("backup_frame").get<StereoFrame16>();

        state = std::move(restoredState);
        backup_state = std::move(restoredBackupState);
        current_frame = restoredCurrentFrame;
        backup_frame = restoredBackupFrame;
        return true;
    } catch (const std::exception& exception) {
        SetStateError(error,
                      std::string("invalid HLE mixer state: ") +
                          exception.what());
        return false;
    }
}

DspStatus Mixers::Tick(DspConfiguration& config, const IntermediateMixSamples& read_samples,
                       IntermediateMixSamples& write_samples,
                       const std::array<QuadFrame32, 3>& input) {
    ParseConfig(config);

    AuxReturn(read_samples);
    AuxSend(write_samples, input);

    MixCurrentFrame();

    return GetCurrentStatus();
}

void Mixers::BeginFrame(DspConfiguration& config, std::array<QuadFrame32*, 3>& mix_targets,
                        std::array<QuadFrame32, 2>& aux_scratch) {
    ParseConfig(config);
    mix_targets[0] = &state.intermediate_mix_buffer[0];
    mix_targets[1] =
        state.aux_bus_enable[0] ? &aux_scratch[0] : &state.intermediate_mix_buffer[1];
    mix_targets[2] =
        state.aux_bus_enable[1] ? &aux_scratch[1] : &state.intermediate_mix_buffer[2];
    for (QuadFrame32* target : mix_targets) {
        std::memset(target->data(), 0, sizeof(QuadFrame32));
    }
}

DspStatus Mixers::FinishFrame(const IntermediateMixSamples& read_samples,
                              IntermediateMixSamples& write_samples,
                              const std::array<QuadFrame32, 2>& aux_scratch) {
    AuxReturn(read_samples);
    if (state.aux_bus_enable[0]) {
        TransposeAuxSend(write_samples.mix1, aux_scratch[0]);
    }
    if (state.aux_bus_enable[1]) {
        TransposeAuxSend(write_samples.mix2, aux_scratch[1]);
    }
    MixCurrentFrame();
    return GetCurrentStatus();
}

void Mixers::ParseConfig(DspConfiguration& config) {
    if (!config.dirty_raw) {
        return;
    }

    if (config.aux_bus_enable_0_dirty) {
        config.aux_bus_enable_0_dirty.Assign(0);
        state.aux_bus_enable[0] = config.aux_bus_enable[0] != 0;
        LOG_TRACE(Audio_DSP, "mixers aux_bus_enable[0] = {}", config.aux_bus_enable[0]);
    }

    if (config.aux_bus_enable_1_dirty) {
        config.aux_bus_enable_1_dirty.Assign(0);
        state.aux_bus_enable[1] = config.aux_bus_enable[1] != 0;
        LOG_TRACE(Audio_DSP, "mixers aux_bus_enable[1] = {}", config.aux_bus_enable[1]);
    }

    if (config.master_volume_dirty) {
        config.master_volume_dirty.Assign(0);
        state.intermediate_mixer_volume[0] = config.master_volume;
        LOG_TRACE(Audio_DSP, "mixers master_volume = {}", config.master_volume);
    }

    if (config.aux_return_volume_0_dirty) {
        config.aux_return_volume_0_dirty.Assign(0);
        state.intermediate_mixer_volume[1] = config.aux_return_volume[0];
        LOG_TRACE(Audio_DSP, "mixers aux_return_volume[0] = {}", config.aux_return_volume[0]);
    }

    if (config.aux_return_volume_1_dirty) {
        config.aux_return_volume_1_dirty.Assign(0);
        state.intermediate_mixer_volume[2] = config.aux_return_volume[1];
        LOG_TRACE(Audio_DSP, "mixers aux_return_volume[1] = {}", config.aux_return_volume[1]);
    }

    if (config.output_format_dirty) {
        config.output_format_dirty.Assign(0);
        state.output_format = config.output_format;
        LOG_TRACE(Audio_DSP, "mixers output_format = {}",
                  static_cast<std::size_t>(config.output_format));
    }

    if (config.headphones_connected_dirty) {
        config.headphones_connected_dirty.Assign(0);
        // Do nothing. (Note: Whether headphones are connected does affect coefficients used for
        // surround sound.)
        LOG_TRACE(Audio_DSP, "mixers headphones_connected={}", config.headphones_connected);
    }

    if (config.dirty_raw) {
        LOG_DEBUG(Audio_DSP, "mixers remaining_dirty={:x}", config.dirty_raw);
    }

    config.dirty_raw = 0;
}

static s16 ClampToS16(s32 value) {
    return static_cast<s16>(std::clamp(value, -32768, 32767));
}

// Sm3dl: the downmixed float as an s32 the way AArch64's fcvtzs converts it (toward zero,
// saturating, NaN gives 0) on every host. On AArch64 the cast below is that instruction, so the
// Switch build is unchanged. Elsewhere a plain cast of a sum outside int's range is undefined
// behaviour: x86's cvttss2si gives INT_MIN, which turned a positive overflow into -32768.
static s32 DownmixToS32(float value) {
#if defined(__aarch64__)
    return static_cast<s32>(value);
#else
    if (!(value == value))
        return 0;
    if (value >= 2147483648.0f)
        return 2147483647;
    if (value <= -2147483648.0f)
        return -2147483647 - 1;
    return static_cast<s32>(value);
#endif
}

static std::array<s16, 2> AddAndClampToS16(const std::array<s16, 2>& a,
                                           const std::array<s16, 2>& b) {
    return {ClampToS16(static_cast<s32>(a[0]) + static_cast<s32>(b[0])),
            ClampToS16(static_cast<s32>(a[1]) + static_cast<s32>(b[1]))};
}

void Mixers::DownmixAndMixIntoCurrentFrame(float gain, const QuadFrame32& samples) {
    // TODO(merry): Limiter. (Currently we're performing final mixing assuming a disabled limiter.)

    switch (state.output_format) {
    case OutputFormat::Mono:
        std::transform(
            current_frame.begin(), current_frame.end(), samples.begin(), current_frame.begin(),
            [gain](const std::array<s16, 2>& accumulator,
                   const std::array<s32, 4>& sample) -> std::array<s16, 2> {
                // Downmix to mono
                s16 mono = ClampToS16(DownmixToS32(
                    (gain * sample[0] + gain * sample[1] + gain * sample[2] + gain * sample[3]) /
                    2));
                // Mix into current frame
                return AddAndClampToS16(accumulator, {mono, mono});
            });
        return;

    case OutputFormat::Surround:
        // TODO(merry): Implement surround sound.
        // fallthrough

    case OutputFormat::Stereo:
        std::transform(
            current_frame.begin(), current_frame.end(), samples.begin(), current_frame.begin(),
            [gain](const std::array<s16, 2>& accumulator,
                   const std::array<s32, 4>& sample) -> std::array<s16, 2> {
                // Downmix to stereo
                s16 left = ClampToS16(DownmixToS32(gain * sample[0] + gain * sample[2]));
                s16 right = ClampToS16(DownmixToS32(gain * sample[1] + gain * sample[3]));
                // Mix into current frame
                return AddAndClampToS16(accumulator, {left, right});
            });
        return;
    }

    UNREACHABLE_MSG("Invalid output_format {}", static_cast<std::size_t>(state.output_format));
}

void Mixers::AuxReturn(const IntermediateMixSamples& read_samples) {
    // NOTE: read_samples.mix{1,2}.pcm32 annoyingly have their dimensions in reverse order to
    // QuadFrame32.

    if (state.aux_bus_enable[0]) {
        TransposeAuxReturn(state.intermediate_mix_buffer[1], read_samples.mix1);
    }

    if (state.aux_bus_enable[1]) {
        TransposeAuxReturn(state.intermediate_mix_buffer[2], read_samples.mix2);
    }
}

void Mixers::AuxSend(IntermediateMixSamples& write_samples,
                     const std::array<QuadFrame32, 3>& input) {
    // NOTE: read_samples.mix{1,2}.pcm32 annoyingly have their dimensions in reverse order to
    // QuadFrame32.

    state.intermediate_mix_buffer[0] = input[0];

    if (state.aux_bus_enable[0]) {
        TransposeAuxSend(write_samples.mix1, input[1]);
    } else {
        state.intermediate_mix_buffer[1] = input[1];
    }

    if (state.aux_bus_enable[1]) {
        TransposeAuxSend(write_samples.mix2, input[2]);
    } else {
        state.intermediate_mix_buffer[2] = input[2];
    }
}

void Mixers::MixCurrentFrame() {
    current_frame.fill({});

    // TODO(SachinV): This is probably not accurate, based on symbols from FE:Fates,
    // state.intermediate_mixer_volume[0] represents the master volume
    for (std::size_t mix = 0; mix < 3; mix++) {
        // Sm3dl: with a zero gain every product, sum and conversion below is zero (the samples
        // are finite: s32 converted to float), and adding zero with the clamp leaves
        // current_frame unchanged, however the compiler associates the expression.
        if (state.intermediate_mixer_volume[mix] == 0.0f)
            continue;
        DownmixAndMixIntoCurrentFrame(state.intermediate_mixer_volume[mix],
                                      state.intermediate_mix_buffer[mix]);
    }

    // TODO(merry): Compressor. (We currently assume a disabled compressor.)
}

DspStatus Mixers::GetCurrentStatus() const {
    DspStatus status;
    status.unknown = 0;
    status.dropped_frames = 0;
    return status;
}

} // namespace AudioCore::HLE
