// Copyright 2016 Citra Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <nlohmann/json.hpp>
#include "audio_core/hle/common.h"
#include "audio_core/hle/filter.h"
#include "audio_core/hle/shared_memory.h"
#include "common/common_types.h"

namespace AudioCore::HLE {

namespace {

void SetStateError(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
}

// TriAevum (B31): bit-identical per-frame filter implementations.
// Original FilterFrame called ProcessSample sample-by-sample across both channels with member
// reloads and std::clamp inside the IIR feedback chain. The helpers below keep the exact same
// modulo-2^32 products/sums, arithmetic shifts and s16 clamping while:
//  1. skipping passthrough filters (only updating filter delay state),
//  2. running a single channel when all 160 frame samples and delay registers are mono,
//  3. precomputing the input-only FIR sum so it auto-vectorizes,
//  4. breaking the IIR recurrence out of the clamp on the common non-clipping path (falling back
//     to the exact clamped recurrence whenever any sample leaves [-32768, 32767]), and
//  5. pairing stereo L/R recurrences in one loop for instruction-level parallelism.

inline bool IsMonoFrame(const StereoFrame16& frame) {
    u64 diff = 0;
    const auto* bytes = reinterpret_cast<const char*>(frame.data());
    for (std::size_t i = 0; i < samples_per_frame; i += 2) {
        u64 pair = 0;
        std::memcpy(&pair, bytes + i * 4, sizeof(pair));
        diff |= (pair ^ (pair >> 16)) & 0x0000FFFF0000FFFFULL;
    }
    return diff == 0;
}

inline void StoreMonoSample(std::array<s16, 2>& dst, s32 value) {
    const u32 both = (static_cast<u32>(value) & 0xFFFFU) * 0x10001U;
    std::memcpy(&dst, &both, sizeof(both));
}

inline void StoreStereoSample(std::array<s16, 2>& dst, s32 left, s32 right) {
    const u32 both = (static_cast<u32>(left) & 0xFFFFU) | (static_cast<u32>(right) << 16);
    std::memcpy(&dst, &both, sizeof(both));
}

void ProcessSimpleMono(StereoFrame16& frame, s32 b0_s, s32 a1_s, std::array<s16, 2>& y1_state) {
    const u32 b0 = static_cast<u32>(b0_s);
    const u32 a1 = static_cast<u32>(a1_s);
    alignas(16) u32 fir[samples_per_frame];
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        fir[i] = b0 * static_cast<u32>(static_cast<s32>(frame[i][0]));
    }

    if (a1 == 0U) {
        s32 last = 0;
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 val = std::clamp(static_cast<s32>(fir[i]) >> 15, -32768, 32767);
            StoreMonoSample(frame[i], val);
            last = val;
        }
        y1_state = {static_cast<s16>(last), static_cast<s16>(last)};
        return;
    }

    u32 y1 = static_cast<u32>(static_cast<s32>(y1_state[0]));
    u32 outside = 0;
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        u32 base = fir[i];
#if defined(__GNUC__)
        asm("" : "+r"(base));
#endif
        const s32 val = static_cast<s32>(base + a1 * y1) >> 15;
        outside |= static_cast<u32>(val + 32768);
        y1 = static_cast<u32>(val);
        StoreMonoSample(frame[i], val);
    }
    if ((outside >> 16) != 0U) {
        s32 y1_clamped = y1_state[0];
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 tmp = static_cast<s32>(fir[i] + a1 * static_cast<u32>(y1_clamped)) >> 15;
            y1_clamped = std::clamp(tmp, -32768, 32767);
            StoreMonoSample(frame[i], y1_clamped);
        }
        y1_state = {static_cast<s16>(y1_clamped), static_cast<s16>(y1_clamped)};
    } else {
        const s16 end = static_cast<s16>(static_cast<s32>(y1));
        y1_state = {end, end};
    }
}

void ProcessSimpleStereo(StereoFrame16& frame, s32 b0_s, s32 a1_s, std::array<s16, 2>& y1_state) {
    const u32 b0 = static_cast<u32>(b0_s);
    const u32 a1 = static_cast<u32>(a1_s);
    alignas(16) u32 fir_l[samples_per_frame];
    alignas(16) u32 fir_r[samples_per_frame];
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        fir_l[i] = b0 * static_cast<u32>(static_cast<s32>(frame[i][0]));
        fir_r[i] = b0 * static_cast<u32>(static_cast<s32>(frame[i][1]));
    }

    if (a1 == 0U) {
        s32 last_l = 0;
        s32 last_r = 0;
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            last_l = std::clamp(static_cast<s32>(fir_l[i]) >> 15, -32768, 32767);
            last_r = std::clamp(static_cast<s32>(fir_r[i]) >> 15, -32768, 32767);
            StoreStereoSample(frame[i], last_l, last_r);
        }
        y1_state = {static_cast<s16>(last_l), static_cast<s16>(last_r)};
        return;
    }

    u32 y1_l = static_cast<u32>(static_cast<s32>(y1_state[0]));
    u32 y1_r = static_cast<u32>(static_cast<s32>(y1_state[1]));
    u32 outside = 0;
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        u32 base_l = fir_l[i];
        u32 base_r = fir_r[i];
#if defined(__GNUC__)
        asm("" : "+r"(base_l), "+r"(base_r));
#endif
        const s32 val_l = static_cast<s32>(base_l + a1 * y1_l) >> 15;
        const s32 val_r = static_cast<s32>(base_r + a1 * y1_r) >> 15;
        outside |= static_cast<u32>(val_l + 32768) | static_cast<u32>(val_r + 32768);
        y1_l = static_cast<u32>(val_l);
        y1_r = static_cast<u32>(val_r);
        StoreStereoSample(frame[i], val_l, val_r);
    }
    if ((outside >> 16) != 0U) {
        s32 cl = y1_state[0];
        s32 cr = y1_state[1];
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            cl = std::clamp(static_cast<s32>(fir_l[i] + a1 * static_cast<u32>(cl)) >> 15, -32768,
                            32767);
            cr = std::clamp(static_cast<s32>(fir_r[i] + a1 * static_cast<u32>(cr)) >> 15, -32768,
                            32767);
            StoreStereoSample(frame[i], cl, cr);
        }
        y1_state = {static_cast<s16>(cl), static_cast<s16>(cr)};
    } else {
        y1_state = {static_cast<s16>(static_cast<s32>(y1_l)),
                    static_cast<s16>(static_cast<s32>(y1_r))};
    }
}

void ProcessBiquadMono(StereoFrame16& frame, s32 b0_s, s32 b1_s, s32 b2_s, s32 a1_s, s32 a2_s,
                       std::array<s16, 2>& x1_state, std::array<s16, 2>& x2_state,
                       std::array<s16, 2>& y1_state, std::array<s16, 2>& y2_state) {
    const u32 b0 = static_cast<u32>(b0_s);
    const u32 b1 = static_cast<u32>(b1_s);
    const u32 b2 = static_cast<u32>(b2_s);
    const u32 a1 = static_cast<u32>(a1_s);
    const u32 a2 = static_cast<u32>(a2_s);

    alignas(16) s16 x[samples_per_frame + 2];
    x[0] = x2_state[0];
    x[1] = x1_state[0];
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        x[i + 2] = frame[i][0];
    }

    alignas(16) u32 fir[samples_per_frame];
    if (b0_s == static_cast<s16>(b0_s) && b1_s == static_cast<s16>(b1_s) &&
        b2_s == static_cast<s16>(b2_s)) {
        const s16 b0_16 = static_cast<s16>(b0_s);
        const s16 b1_16 = static_cast<s16>(b1_s);
        const s16 b2_16 = static_cast<s16>(b2_s);
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const u32 p0 = static_cast<u32>(static_cast<s32>(b0_16) * static_cast<s32>(x[i + 2]));
            const u32 p1 = static_cast<u32>(static_cast<s32>(b1_16) * static_cast<s32>(x[i + 1]));
            const u32 p2 = static_cast<u32>(static_cast<s32>(b2_16) * static_cast<s32>(x[i]));
            fir[i] = p0 + p1 + p2;
        }
    } else {
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            fir[i] = b0 * static_cast<u32>(static_cast<s32>(x[i + 2])) +
                     b1 * static_cast<u32>(static_cast<s32>(x[i + 1])) +
                     b2 * static_cast<u32>(static_cast<s32>(x[i]));
        }
    }

    x2_state = {x[samples_per_frame], x[samples_per_frame]};
    x1_state = {x[samples_per_frame + 1], x[samples_per_frame + 1]};

    if (a1 == 0U && a2 == 0U) {
        s32 y2 = y1_state[0];
        s32 y1 = y2;
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 val = std::clamp(static_cast<s32>(fir[i]) >> 14, -32768, 32767);
            StoreMonoSample(frame[i], val);
            y2 = y1;
            y1 = val;
        }
        y2_state = {static_cast<s16>(y2), static_cast<s16>(y2)};
        y1_state = {static_cast<s16>(y1), static_cast<s16>(y1)};
        return;
    }

    u32 y1 = static_cast<u32>(static_cast<s32>(y1_state[0]));
    u32 y2 = static_cast<u32>(static_cast<s32>(y2_state[0]));
    u32 outside = 0;
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        u32 base = fir[i] + a2 * y2;
#if defined(__GNUC__)
        asm("" : "+r"(base));
#endif
        const s32 val = static_cast<s32>(base + a1 * y1) >> 14;
        outside |= static_cast<u32>(val + 32768);
        y2 = y1;
        y1 = static_cast<u32>(val);
        StoreMonoSample(frame[i], val);
    }
    if ((outside >> 16) != 0U) {
        s32 cy1 = y1_state[0];
        s32 cy2 = y2_state[0];
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 tmp =
                static_cast<s32>(fir[i] + a1 * static_cast<u32>(cy1) + a2 * static_cast<u32>(cy2)) >>
                14;
            const s32 val = std::clamp(tmp, -32768, 32767);
            cy2 = cy1;
            cy1 = val;
            StoreMonoSample(frame[i], val);
        }
        y2_state = {static_cast<s16>(cy2), static_cast<s16>(cy2)};
        y1_state = {static_cast<s16>(cy1), static_cast<s16>(cy1)};
    } else {
        const s16 end1 = static_cast<s16>(static_cast<s32>(y1));
        const s16 end2 = static_cast<s16>(static_cast<s32>(y2));
        y2_state = {end2, end2};
        y1_state = {end1, end1};
    }
}

void ProcessBiquadStereo(StereoFrame16& frame, s32 b0_s, s32 b1_s, s32 b2_s, s32 a1_s, s32 a2_s,
                         std::array<s16, 2>& x1_state, std::array<s16, 2>& x2_state,
                         std::array<s16, 2>& y1_state, std::array<s16, 2>& y2_state) {
    const u32 b0 = static_cast<u32>(b0_s);
    const u32 b1 = static_cast<u32>(b1_s);
    const u32 b2 = static_cast<u32>(b2_s);
    const u32 a1 = static_cast<u32>(a1_s);
    const u32 a2 = static_cast<u32>(a2_s);

    alignas(16) s16 xl[samples_per_frame + 2];
    alignas(16) s16 xr[samples_per_frame + 2];
    xl[0] = x2_state[0];
    xr[0] = x2_state[1];
    xl[1] = x1_state[0];
    xr[1] = x1_state[1];
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        xl[i + 2] = frame[i][0];
        xr[i + 2] = frame[i][1];
    }

    alignas(16) u32 fir_l[samples_per_frame];
    alignas(16) u32 fir_r[samples_per_frame];
    if (b0_s == static_cast<s16>(b0_s) && b1_s == static_cast<s16>(b1_s) &&
        b2_s == static_cast<s16>(b2_s)) {
        const s16 b0_16 = static_cast<s16>(b0_s);
        const s16 b1_16 = static_cast<s16>(b1_s);
        const s16 b2_16 = static_cast<s16>(b2_s);
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            fir_l[i] = static_cast<u32>(static_cast<s32>(b0_16) * static_cast<s32>(xl[i + 2])) +
                       static_cast<u32>(static_cast<s32>(b1_16) * static_cast<s32>(xl[i + 1])) +
                       static_cast<u32>(static_cast<s32>(b2_16) * static_cast<s32>(xl[i]));
            fir_r[i] = static_cast<u32>(static_cast<s32>(b0_16) * static_cast<s32>(xr[i + 2])) +
                       static_cast<u32>(static_cast<s32>(b1_16) * static_cast<s32>(xr[i + 1])) +
                       static_cast<u32>(static_cast<s32>(b2_16) * static_cast<s32>(xr[i]));
        }
    } else {
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            fir_l[i] = b0 * static_cast<u32>(static_cast<s32>(xl[i + 2])) +
                       b1 * static_cast<u32>(static_cast<s32>(xl[i + 1])) +
                       b2 * static_cast<u32>(static_cast<s32>(xl[i]));
            fir_r[i] = b0 * static_cast<u32>(static_cast<s32>(xr[i + 2])) +
                       b1 * static_cast<u32>(static_cast<s32>(xr[i + 1])) +
                       b2 * static_cast<u32>(static_cast<s32>(xr[i]));
        }
    }

    x2_state = {xl[samples_per_frame], xr[samples_per_frame]};
    x1_state = {xl[samples_per_frame + 1], xr[samples_per_frame + 1]};

    if (a1 == 0U && a2 == 0U) {
        s32 y2_l = y1_state[0], y1_l = y2_l;
        s32 y2_r = y1_state[1], y1_r = y2_r;
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 vl = std::clamp(static_cast<s32>(fir_l[i]) >> 14, -32768, 32767);
            const s32 vr = std::clamp(static_cast<s32>(fir_r[i]) >> 14, -32768, 32767);
            StoreStereoSample(frame[i], vl, vr);
            y2_l = y1_l;
            y1_l = vl;
            y2_r = y1_r;
            y1_r = vr;
        }
        y2_state = {static_cast<s16>(y2_l), static_cast<s16>(y2_r)};
        y1_state = {static_cast<s16>(y1_l), static_cast<s16>(y1_r)};
        return;
    }

    u32 y1_l = static_cast<u32>(static_cast<s32>(y1_state[0]));
    u32 y2_l = static_cast<u32>(static_cast<s32>(y2_state[0]));
    u32 y1_r = static_cast<u32>(static_cast<s32>(y1_state[1]));
    u32 y2_r = static_cast<u32>(static_cast<s32>(y2_state[1]));
    u32 outside = 0;
    for (std::size_t i = 0; i < samples_per_frame; ++i) {
        u32 base_l = fir_l[i] + a2 * y2_l;
        u32 base_r = fir_r[i] + a2 * y2_r;
#if defined(__GNUC__)
        asm("" : "+r"(base_l), "+r"(base_r));
#endif
        const s32 vl = static_cast<s32>(base_l + a1 * y1_l) >> 14;
        const s32 vr = static_cast<s32>(base_r + a1 * y1_r) >> 14;
        outside |= static_cast<u32>(vl + 32768) | static_cast<u32>(vr + 32768);
        y2_l = y1_l;
        y1_l = static_cast<u32>(vl);
        y2_r = y1_r;
        y1_r = static_cast<u32>(vr);
        StoreStereoSample(frame[i], vl, vr);
    }
    if ((outside >> 16) != 0U) {
        s32 cy1_l = y1_state[0], cy2_l = y2_state[0];
        s32 cy1_r = y1_state[1], cy2_r = y2_state[1];
        for (std::size_t i = 0; i < samples_per_frame; ++i) {
            const s32 vl = std::clamp(
                static_cast<s32>(fir_l[i] + a1 * static_cast<u32>(cy1_l) +
                                 a2 * static_cast<u32>(cy2_l)) >>
                    14,
                -32768, 32767);
            const s32 vr = std::clamp(
                static_cast<s32>(fir_r[i] + a1 * static_cast<u32>(cy1_r) +
                                 a2 * static_cast<u32>(cy2_r)) >>
                    14,
                -32768, 32767);
            cy2_l = cy1_l;
            cy1_l = vl;
            cy2_r = cy1_r;
            cy1_r = vr;
            StoreStereoSample(frame[i], vl, vr);
        }
        y2_state = {static_cast<s16>(cy2_l), static_cast<s16>(cy2_r)};
        y1_state = {static_cast<s16>(cy1_l), static_cast<s16>(cy1_r)};
    } else {
        y2_state = {static_cast<s16>(static_cast<s32>(y2_l)),
                    static_cast<s16>(static_cast<s32>(y2_r))};
        y1_state = {static_cast<s16>(static_cast<s32>(y1_l)),
                    static_cast<s16>(static_cast<s32>(y1_r))};
    }
}

} // namespace

void SourceFilters::Reset() {
    Enable(false, false);
}

void SourceFilters::Enable(bool simple, bool biquad) {
    simple_filter_enabled = simple;
    biquad_filter_enabled = biquad;

    if (!simple)
        simple_filter.Reset();
    if (!biquad)
        biquad_filter.Reset();
}

void SourceFilters::Configure(SourceConfiguration::Configuration::SimpleFilter config) {
    simple_filter.Configure(config);
}

void SourceFilters::Configure(SourceConfiguration::Configuration::BiquadFilter config) {
    biquad_filter.Configure(config);
}

void SourceFilters::ProcessFrame(StereoFrame16& frame) {
    if (!simple_filter_enabled && !biquad_filter_enabled)
        return;

    int mono_known = -1; // -1 = unknown, 0 = stereo, 1 = mono
    if (simple_filter_enabled) {
        if (simple_filter.a1 == 0 && simple_filter.b0 == (1 << 15)) {
            simple_filter.y1 = frame[samples_per_frame - 1];
        } else {
            const bool frame_mono = IsMonoFrame(frame);
            if (frame_mono && (simple_filter.a1 == 0 || simple_filter.y1[0] == simple_filter.y1[1])) {
                ProcessSimpleMono(frame, simple_filter.b0, simple_filter.a1, simple_filter.y1);
                mono_known = 1;
            } else {
                ProcessSimpleStereo(frame, simple_filter.b0, simple_filter.a1, simple_filter.y1);
                mono_known = 0;
            }
        }
    }

    if (biquad_filter_enabled) {
        if (biquad_filter.a1 == 0 && biquad_filter.a2 == 0 && biquad_filter.b1 == 0 &&
            biquad_filter.b2 == 0 && biquad_filter.b0 == (1 << 14)) {
            biquad_filter.x2 = frame[samples_per_frame - 2];
            biquad_filter.x1 = frame[samples_per_frame - 1];
            biquad_filter.y2 = frame[samples_per_frame - 2];
            biquad_filter.y1 = frame[samples_per_frame - 1];
        } else {
            const bool frame_mono = (mono_known >= 0) ? (mono_known == 1) : IsMonoFrame(frame);
            const bool state_mono =
                (biquad_filter.b1 == 0 || biquad_filter.x1[0] == biquad_filter.x1[1]) &&
                (biquad_filter.b2 == 0 || biquad_filter.x2[0] == biquad_filter.x2[1]) &&
                (biquad_filter.a1 == 0 || biquad_filter.y1[0] == biquad_filter.y1[1]) &&
                (biquad_filter.a2 == 0 || biquad_filter.y2[0] == biquad_filter.y2[1]);
            if (frame_mono && state_mono) {
                ProcessBiquadMono(frame, biquad_filter.b0, biquad_filter.b1, biquad_filter.b2,
                                  biquad_filter.a1, biquad_filter.a2, biquad_filter.x1,
                                  biquad_filter.x2, biquad_filter.y1, biquad_filter.y2);
            } else {
                ProcessBiquadStereo(frame, biquad_filter.b0, biquad_filter.b1, biquad_filter.b2,
                                    biquad_filter.a1, biquad_filter.a2, biquad_filter.x1,
                                    biquad_filter.x2, biquad_filter.y1, biquad_filter.y2);
            }
        }
    }
}

void SourceFilters::ProcessFrameReference(StereoFrame16& frame) {
    if (!simple_filter_enabled && !biquad_filter_enabled)
        return;

    if (simple_filter_enabled) {
        FilterFrame(frame, simple_filter);
    }

    if (biquad_filter_enabled) {
        FilterFrame(frame, biquad_filter);
    }
}

nlohmann::json SourceFilters::CaptureState() const {
    return {
        {"schema", "azahar_source_filters_v1"},
        {"simple_enabled", simple_filter_enabled},
        {"biquad_enabled", biquad_filter_enabled},
        {"simple",
         {{"a1", simple_filter.a1},
          {"b0", simple_filter.b0},
          {"y1", simple_filter.y1}}},
        {"biquad",
         {{"a1", biquad_filter.a1},
          {"a2", biquad_filter.a2},
          {"b0", biquad_filter.b0},
          {"b1", biquad_filter.b1},
          {"b2", biquad_filter.b2},
          {"x1", biquad_filter.x1},
          {"x2", biquad_filter.x2},
          {"y1", biquad_filter.y1},
          {"y2", biquad_filter.y2}}},
    };
}

bool SourceFilters::RestoreState(const nlohmann::json& state,
                                 std::string* error) {
    try {
        if (!state.is_object() ||
            state.value("schema", std::string{}) !=
                "azahar_source_filters_v1") {
            SetStateError(error, "invalid source-filter state schema");
            return false;
        }

        SourceFilters restored;
        restored.simple_filter_enabled = state.at("simple_enabled").get<bool>();
        restored.biquad_filter_enabled = state.at("biquad_enabled").get<bool>();
        const auto& simple = state.at("simple");
        restored.simple_filter.a1 = simple.at("a1").get<s32>();
        restored.simple_filter.b0 = simple.at("b0").get<s32>();
        restored.simple_filter.y1 =
            simple.at("y1").get<std::array<s16, 2>>();
        const auto& biquad = state.at("biquad");
        restored.biquad_filter.a1 = biquad.at("a1").get<s32>();
        restored.biquad_filter.a2 = biquad.at("a2").get<s32>();
        restored.biquad_filter.b0 = biquad.at("b0").get<s32>();
        restored.biquad_filter.b1 = biquad.at("b1").get<s32>();
        restored.biquad_filter.b2 = biquad.at("b2").get<s32>();
        restored.biquad_filter.x1 =
            biquad.at("x1").get<std::array<s16, 2>>();
        restored.biquad_filter.x2 =
            biquad.at("x2").get<std::array<s16, 2>>();
        restored.biquad_filter.y1 =
            biquad.at("y1").get<std::array<s16, 2>>();
        restored.biquad_filter.y2 =
            biquad.at("y2").get<std::array<s16, 2>>();
        *this = restored;
        return true;
    } catch (const std::exception& exception) {
        if (error != nullptr) {
            *error = std::string("invalid source-filter state: ") +
                     exception.what();
        }
        return false;
    }
}

// SimpleFilter

void SourceFilters::SimpleFilter::Reset() {
    y1.fill(0);
    // Configure as passthrough.
    a1 = 0;
    b0 = 1 << 15;
}

void SourceFilters::SimpleFilter::Configure(
    SourceConfiguration::Configuration::SimpleFilter config) {

    a1 = config.a1;
    b0 = config.b0;
}

std::array<s16, 2> SourceFilters::SimpleFilter::ProcessSample(const std::array<s16, 2>& x0) {
    std::array<s16, 2> y0;
    for (std::size_t i = 0; i < 2; i++) {
        const s32 tmp = (b0 * x0[i] + a1 * y1[i]) >> 15;
        y0[i] = std::clamp(tmp, -32768, 32767);
    }

    y1 = y0;

    return y0;
}

// BiquadFilter

void SourceFilters::BiquadFilter::Reset() {
    x1.fill(0);
    x2.fill(0);
    y1.fill(0);
    y2.fill(0);
    // Configure as passthrough.
    a1 = a2 = b1 = b2 = 0;
    b0 = 1 << 14;
}

void SourceFilters::BiquadFilter::Configure(
    SourceConfiguration::Configuration::BiquadFilter config) {

    a1 = config.a1;
    a2 = config.a2;
    b0 = config.b0;
    b1 = config.b1;
    b2 = config.b2;
}

std::array<s16, 2> SourceFilters::BiquadFilter::ProcessSample(const std::array<s16, 2>& x0) {
    std::array<s16, 2> y0;
    for (std::size_t i = 0; i < 2; i++) {
        const s32 tmp = (b0 * x0[i] + b1 * x1[i] + b2 * x2[i] + a1 * y1[i] + a2 * y2[i]) >> 14;
        y0[i] = std::clamp(tmp, -32768, 32767);
    }

    x2 = x1;
    x1 = x0;
    y2 = y1;
    y1 = y0;

    return y0;
}

} // namespace AudioCore::HLE
