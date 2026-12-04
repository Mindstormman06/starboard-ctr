// B31: sample-for-sample equivalence tests and per-sample benchmark for the
// vendored Azahar DSP audio mixer (SimpleFilter, BiquadFilter, AudioInterp::Linear,
// DecodeADPCMInto, Source::MixInto).
//
//   sm3dl_native_audio_mix_equivalence_tests          sample-for-sample tests vs reference
//   sm3dl_native_audio_mix_equivalence_tests --bench  tests + ns/sample benchmark
#include "audio_core/codec.h"
#include "audio_core/hle/filter.h"
#include "audio_core/hle/mixers.h"
#include "audio_core/hle/shared_memory.h"
#include "audio_core/hle/source.h"
#include "audio_core/interpolate.h"
#include "sm3dl_native_a32_dsp_hle.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace AudioCore;
using namespace AudioCore::HLE;
using Configuration = SourceConfiguration::Configuration;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

void TestSourceFiltersEquivalence() {
    std::mt19937 rng(0xB3100001U);
    auto randS16 = [&](int lo, int hi) -> s16 {
        return static_cast<s16>(lo + static_cast<int>(rng() % static_cast<unsigned>(hi - lo + 1)));
    };

    for (unsigned trial = 0; trial < 1000U; ++trial) {
        SourceFilters fast;
        SourceFilters ref;
        const bool mono = (trial % 3U) != 2U;
        const int mode = static_cast<int>(trial % 10U);
        const bool enableSimple = mode != 1 && mode != 4 && mode != 7;
        const bool enableBiquad = mode != 0 && mode != 3;
        fast.Enable(enableSimple, enableBiquad);
        ref.Enable(enableSimple, enableBiquad);

        Configuration::SimpleFilter sc{};
        if (mode == 2) {
            // Passthrough simple filter.
            sc.b0 = static_cast<s16>(0x7FFF);
            sc.a1 = 0;
        } else if (mode == 8) {
            // Extreme clipping simple filter (saturates s16 without overflowing s32 sum).
            sc.b0 = randS16(-28000, 28000);
            sc.a1 = randS16(-28000, 28000);
        } else {
            sc.b0 = randS16(-24000, 24000);
            sc.a1 = randS16(-20000, 20000);
        }
        fast.Configure(sc);
        ref.Configure(sc);

        Configuration::BiquadFilter bc{};
        if (mode == 5) {
            // Exact passthrough biquad (b0 = 1 << 14, others 0).
            bc.b0 = 1 << 14;
            bc.b1 = bc.b2 = bc.a1 = bc.a2 = 0;
        } else if (mode == 6) {
            // Pure FIR (a1 = a2 = 0).
            bc.b0 = randS16(-16384, 16384);
            bc.b1 = randS16(-16384, 16384);
            bc.b2 = randS16(-16384, 16384);
            bc.a1 = 0;
            bc.a2 = 0;
        } else if (mode == 8 || mode == 9) {
            // Extreme / resonant coefficients that force s16 saturation mid-frame
            // (5 * 12500 * 32768 < INT32_MAX, while >> 14 reaches +-125000).
            bc.b0 = randS16(-12500, 12500);
            bc.b1 = randS16(-12500, 12500);
            bc.b2 = randS16(-12500, 12500);
            bc.a1 = randS16(-12500, 12500);
            bc.a2 = randS16(-12500, 12500);
        } else {
            // Stable realistic low-pass / band-pass biquad.
            bc.b0 = randS16(1000, 12000);
            bc.b1 = randS16(-8000, 8000);
            bc.b2 = randS16(-6000, 6000);
            bc.a1 = randS16(-12000, 12000);
            bc.a2 = randS16(-6000, 6000);
        }
        fast.Configure(bc);
        ref.Configure(bc);

        // Run 3 consecutive frames so history carries across frame boundaries
        // (including mono -> stereo transitions on frame 2).
        for (unsigned frameIdx = 0; frameIdx < 3U; ++frameIdx) {
            StereoFrame16 fFast{};
            const bool thisMono = mono && !(frameIdx == 2U && (trial % 7U) == 0U);
            for (std::size_t i = 0; i < samples_per_frame; ++i) {
                s16 l = (mode == 9 && (i % 13U == 0U))
                            ? static_cast<s16>((i & 1U) ? -32768 : 32767)
                            : randS16(-32768, 32767);
                s16 r = thisMono ? l : randS16(-32768, 32767);
                fFast[i] = {l, r};
            }
            StereoFrame16 fRef = fFast;
            fast.ProcessFrame(fFast);
            ref.ProcessFrameReference(fRef);
            Require(fFast == fRef, "SourceFilters::ProcessFrame sample mismatch vs reference");
            Require(fast.CaptureState() == ref.CaptureState(),
                    "SourceFilters::ProcessFrame internal state mismatch vs reference");
        }
    }
}

void TestLinearInterpolationEquivalence() {
    std::mt19937 rng(0xB3100002U);
    auto randS16 = [&]() -> s16 {
        return static_cast<s16>(static_cast<int32_t>(rng() & 0xFFFFU) - 32768);
    };

    const std::array<float, 12> rates{
        1.0f, 1.0f, 0.5f, 0.25f, 0.73125f, 0.9993f, 1.0007f, 1.37f, 1.83f, 2.0f, 3.14159f, 5.5f};

    for (unsigned trial = 0; trial < 1000U; ++trial) {
        const bool mono = (trial % 3U) != 2U;
        const std::size_t inputLen = (trial % 9U == 0U)
                                         ? (1U + (rng() % 20U))
                                         : (64U + (rng() % 512U));
        StereoBuffer16 raw(inputLen);
        for (std::size_t i = 0; i < inputLen; ++i) {
            const s16 l = (trial % 11U == 0U) ? static_cast<s16>((i & 1U) ? -32768 : 32767) : randS16();
            const s16 r = mono ? l : randS16();
            raw[i] = {l, r};
        }

        AudioInterp::StereoBuffer16 qFast(raw);
        AudioInterp::StereoBuffer16 qRef(raw);
        if (mono && (trial % 2U == 0U)) {
            qFast.SetMono(true);
        }
        AudioInterp::State sFast{};
        AudioInterp::State sRef{};
        // Intentionally test stereo history (xn1/xn2) transitioning into a mono buffer as well.
        const bool stereoHistory = (trial % 6U == 0U);
        sFast.xn2 = (!mono || stereoHistory) ? std::array<s16, 2>{randS16(), randS16()}
                                             : std::array<s16, 2>{randS16(), 0};
        if (mono && !stereoHistory) sFast.xn2[1] = sFast.xn2[0];
        sFast.xn1 = (!mono || stereoHistory) ? std::array<s16, 2>{randS16(), randS16()}
                                             : std::array<s16, 2>{randS16(), 0};
        if (mono && !stereoHistory) sFast.xn1[1] = sFast.xn1[0];
        // Test aligned fposition=0 on rate=1.0 trials as well as arbitrary fractions.
        sFast.fposition = (trial % 5U == 0U) ? 0ULL : (rng() & ((1ULL << 26U) - 1ULL));
        sRef = sFast;

        const float rate = rates[trial % rates.size()];
        StereoFrame16 outFast{};
        StereoFrame16 outRef{};
        std::size_t posFast = (trial % 7U == 0U) ? (rng() % 40U) : 0U;
        std::size_t posRef = posFast;

        AudioInterp::Linear(sFast, qFast, rate, outFast, posFast);
        AudioInterp::LinearReference(sRef, qRef, rate, outRef, posRef);

        Require(posFast == posRef, "AudioInterp::Linear outputi mismatch vs reference");
        Require(outFast == outRef, "AudioInterp::Linear output samples mismatch vs reference");
        Require(sFast.xn1 == sRef.xn1 && sFast.xn2 == sRef.xn2 && sFast.fposition == sRef.fposition,
                "AudioInterp::Linear state mismatch vs reference");
        Require(qFast.size() == qRef.size(), "AudioInterp::Linear consumed count mismatch vs reference");
    }
}

void TestAdpcmDecodeEquivalence() {
    std::mt19937 rng(0xB3100003U);
    for (unsigned trial = 0; trial < 500U; ++trial) {
        std::array<s16, 16> coeff{};
        for (auto& c : coeff) {
            c = static_cast<s16>(static_cast<int32_t>(rng() % 8192U) - 4096);
        }
        const std::size_t sampleCount = 1U + (rng() % 400U);
        const std::size_t outCount = Codec::ADPCMOutputSamples(sampleCount);
        const std::size_t frameCount = (outCount + 13U) / 14U;
        std::vector<u8> encoded(frameCount * 8U);
        for (std::size_t f = 0; f < frameCount; ++f) {
            const u8 scale = static_cast<u8>((trial % 7U == 0U) ? (rng() % 13U) : (rng() % 8U));
            const u8 idx = static_cast<u8>(rng() % 8U);
            encoded[f * 8U] = static_cast<u8>((idx << 4U) | scale);
            for (std::size_t b = 1U; b < 8U; ++b) {
                encoded[f * 8U + b] = static_cast<u8>(rng() & 0xFFU);
            }
        }
        Codec::ADPCMState stFast{static_cast<s16>(rng()), static_cast<s16>(rng())};
        Codec::ADPCMState stRef = stFast;
        std::vector<std::array<s16, 2>> outFast(outCount);
        std::vector<std::array<s16, 2>> outRef(outCount);
        Codec::DecodeADPCMInto(outFast.data(), encoded.data(), sampleCount, coeff, stFast);
        Codec::DecodeADPCMIntoReference(outRef.data(), encoded.data(), sampleCount, coeff, stRef);
        Require(outFast == outRef, "DecodeADPCMInto output mismatch vs reference");
        Require(stFast.yn1 == stRef.yn1 && stFast.yn2 == stRef.yn2,
                "DecodeADPCMInto predictor state mismatch vs reference");
    }
}

void TestSourceMixIntoEquivalence() {
    std::mt19937 rng(0xB3100004U);
    constexpr u32 kBufAddr = 0x20000000U;
    std::vector<u8> pcmBytes(4096U);
    for (auto& b : pcmBytes) b = static_cast<u8>(rng() & 0xFFU);

    s16_le coeffs[16]{};
    for (int i = 0; i < 16; ++i) coeffs[i] = static_cast<s16>((i * 257) - 1024);

    for (unsigned trial = 0; trial < 400U; ++trial) {
        Source src(trial % num_sources);
        src.SetMemoryResolver([&](u32, std::size_t) -> const u8* { return pcmBytes.data(); });

        Configuration cfg{};
        std::memset(&cfg, 0, sizeof(cfg));
        cfg.enable = 1;
        cfg.enable_dirty.Assign(1);
        cfg.rate_multiplier = 0.75f + 0.05f * static_cast<float>(trial % 15U);
        cfg.rate_multiplier_dirty.Assign(1);
        cfg.interpolation_mode = Configuration::InterpolationMode::Linear;
        cfg.interpolation_dirty.Assign(1);
        cfg.format.Assign((trial & 1U) ? Configuration::Format::PCM16 : Configuration::Format::ADPCM);
        cfg.mono_or_stereo.Assign((trial % 4U == 1U) ? Configuration::MonoOrStereo::Stereo
                                                     : Configuration::MonoOrStereo::Mono);
        cfg.format_dirty.Assign(1);
        cfg.mono_or_stereo_dirty.Assign(1);
        cfg.physical_address = kBufAddr;
        cfg.length = 512;
        cfg.is_looping.Assign(1);
        cfg.embedded_buffer_dirty.Assign(1);

        auto randGain = [&](int kind) -> float {
            if (kind == 0) return 0.0f;
            const int v = static_cast<int>(rng() % 2001U) - 1000;
            return static_cast<float>(v) * 0.001f;
        };
        const int gmode = static_cast<int>(trial % 5U);
        for (int c = 0; c < 4; ++c) {
            if (gmode == 0) cfg.gain[0][c] = 0.0f;
            else if (gmode == 1) cfg.gain[0][c] = (c < 2) ? randGain(1) : 0.0f;
            else if (gmode == 2) cfg.gain[0][c] = (c >= 2) ? randGain(1) : 0.0f;
            else cfg.gain[0][c] = randGain(1);
        }
        cfg.gain_0_dirty.Assign(1);

        src.Tick(cfg, coeffs);

        QuadFrame32 destFast{};
        for (auto& s : destFast) {
            for (auto& ch : s) ch = static_cast<s32>(rng() % 200000U) - 100000;
        }
        QuadFrame32 destRef = destFast;
        src.MixInto(destFast, 0U);
        src.MixIntoReference(destRef, 0U);
        Require(destFast == destRef, "Source::MixInto output mismatch vs reference");
    }
}

void TestMixersAndDspSliceIoEquivalence() {
    std::mt19937 rng(0xB3100005U);
    for (unsigned mode = 0; mode < 8U; ++mode) {
        const bool aux0 = (mode & 1U) != 0U;
        const bool aux1 = (mode & 2U) != 0U;
        const bool mono = (mode & 4U) != 0U;
        Mixers tickMixer;
        Mixers splitMixer;

        DspConfiguration cfgA{};
        std::memset(&cfgA, 0, sizeof(cfgA));
        cfgA.master_volume = 0.85f;
        cfgA.master_volume_dirty.Assign(1);
        cfgA.aux_return_volume[0] = 0.6f;
        cfgA.aux_return_volume_0_dirty.Assign(1);
        cfgA.aux_return_volume[1] = 0.4f;
        cfgA.aux_return_volume_1_dirty.Assign(1);
        cfgA.aux_bus_enable[0] = aux0 ? 1U : 0U;
        cfgA.aux_bus_enable_0_dirty.Assign(1);
        cfgA.aux_bus_enable[1] = aux1 ? 1U : 0U;
        cfgA.aux_bus_enable_1_dirty.Assign(1);
        cfgA.output_format = mono ? DspConfiguration::OutputFormat::Mono
                                  : DspConfiguration::OutputFormat::Stereo;
        cfgA.output_format_dirty.Assign(1);
        DspConfiguration cfgB = cfgA;

        IntermediateMixSamples readSamples{};
        for (std::size_t ch = 0; ch < 4U; ++ch) {
            for (std::size_t s = 0; s < samples_per_frame; ++s) {
                readSamples.mix1.pcm32[ch][s] = static_cast<s32>(rng() % 65536U) - 32768;
                readSamples.mix2.pcm32[ch][s] = static_cast<s32>(rng() % 65536U) - 32768;
            }
        }
        std::array<QuadFrame32, 3> input{};
        for (auto& frame : input) {
            for (auto& sample : frame) {
                for (auto& ch : sample) {
                    ch = static_cast<s32>(rng() % 65536U) - 32768;
                }
            }
        }

        IntermediateMixSamples writeTick{};
        IntermediateMixSamples writeSplit{};
        std::memset(&writeTick, 0x5A, sizeof(writeTick));
        std::memset(&writeSplit, 0x5A, sizeof(writeSplit));

        const DspStatus stTick = tickMixer.Tick(cfgA, readSamples, writeTick, input);

        std::array<QuadFrame32*, 3> targets{};
        std::array<QuadFrame32, 2> auxScratch{};
        splitMixer.BeginFrame(cfgB, targets, auxScratch);
        for (std::size_t m = 0; m < 3U; ++m) {
            *targets[m] = input[m];
        }
        const DspStatus stSplit = splitMixer.FinishFrame(readSamples, writeSplit, auxScratch);

        Require(stTick.unknown == stSplit.unknown &&
                    stTick.dropped_frames == stSplit.dropped_frames,
                "Mixers BeginFrame/FinishFrame status mismatch");
        Require(tickMixer.Output() == splitMixer.Output(),
                "Mixers BeginFrame/FinishFrame PCM output mismatch");
        Require(std::memcmp(&writeTick, &writeSplit, sizeof(writeTick)) == 0,
                "Mixers BeginFrame/FinishFrame aux send transpose mismatch");
        Require(tickMixer.CaptureState() == splitMixer.CaptureState(),
                "Mixers BeginFrame/FinishFrame internal state mismatch");
        Require(cfgA.dirty_raw == 0U && cfgB.dirty_raw == 0U,
                "Mixers BeginFrame did not clear dirty_raw");
    }

    // Verify NativeA32DspHle slice I/O reads/writes only active fields, clears
    // dirty flags, preserves padding bytes, and stays far below 128 KiB/frame.
    constexpr u32 kRegion0 = 0x1FF50000U;
    constexpr u32 kRegion1 = 0x1FF70000U;
    constexpr u32 kDspBase = 0x1FF40000U;
    std::vector<u8> dsp(0x40000U, 0xA5U);
    std::vector<u8> samples(4096U, 0x11U);
    std::size_t bytesRead = 0;
    std::size_t bytesWritten = 0;
    Sm3dlNativeGame::NativeDspMemoryAccess access;
    access.Read = [&](u32 addr, std::span<u8> out) {
        if (addr < kDspBase || addr - kDspBase + out.size() > dsp.size()) return false;
        std::memcpy(out.data(), dsp.data() + (addr - kDspBase), out.size());
        bytesRead += out.size();
        return true;
    };
    access.Write = [&](u32 addr, std::span<const u8> in) {
        if (addr < kDspBase || addr - kDspBase + in.size() > dsp.size()) return false;
        std::memcpy(dsp.data() + (addr - kDspBase), in.data(), in.size());
        bytesWritten += in.size();
        return true;
    };
    access.ResolvePhysical = [&](u32 addr, std::size_t size) -> const u8* {
        if (addr < 0x20000000U || addr - 0x20000000U + size > samples.size()) return nullptr;
        return samples.data() + (addr - 0x20000000U);
    };

    auto regionAt = [&](unsigned idx) -> SharedMemory& {
        return *reinterpret_cast<SharedMemory*>(
            dsp.data() + ((idx ? kRegion1 : kRegion0) - kDspBase));
    };
    std::memset(&regionAt(0).dsp_configuration, 0, sizeof(DspConfiguration));
    std::memset(&regionAt(1).dsp_configuration, 0, sizeof(DspConfiguration));
    std::memset(&regionAt(0).source_configurations, 0, sizeof(SourceConfiguration));
    std::memset(&regionAt(1).source_configurations, 0, sizeof(SourceConfiguration));
    regionAt(0).frame_counter = 1;
    regionAt(1).frame_counter = 0;
    regionAt(0).dsp_configuration.master_volume = 1.0f;
    regionAt(0).dsp_configuration.master_volume_dirty.Assign(1);
    regionAt(0).dsp_configuration.aux_bus_enable[0] = 1U;
    regionAt(0).dsp_configuration.aux_bus_enable_0_dirty.Assign(1);
    regionAt(0).dsp_configuration.output_format = DspConfiguration::OutputFormat::Stereo;
    regionAt(0).dsp_configuration.output_format_dirty.Assign(1);
    regionAt(0).source_configurations.config[0].buffer_queue_dirty.Assign(1);
    regionAt(0).source_configurations.config[0].buffers_dirty = 0x1U;
    regionAt(0).source_configurations.config[0].buffers[0].physical_address = 0x20000000U;
    regionAt(0).source_configurations.config[0].buffers[0].length = 320U;

    Sm3dlNativeGame::NativeA32DspHle hle({{0x20000000U, 0x14000000U, samples.size()}});
    std::vector<int16_t> pcm;
    std::string error;
    Require(hle.ProcessFrame(access, pcm, &error), "NativeA32DspHle initial frame failed");
    Require(regionAt(0).dsp_configuration.dirty_raw == 0U, "dsp_configuration.dirty_raw not cleared");
    Require(regionAt(0).source_configurations.config[0].dirty_raw == 0U, "source dirty_raw not cleared");
    Require(regionAt(0).source_configurations.config[0].buffers_dirty == 0U, "buffers_dirty not cleared");
    // Untouched padding in both regions must remain 0xA5.
    Require(dsp[(kRegion0 - kDspBase) + 0U] == 0xA5U && dsp[(kRegion1 - kDspBase) + 0U] == 0xA5U,
            "NativeA32DspHle unexpectedly modified DSP region padding");

    // Steady-state frame with aux0=1, aux1=0 and no dirty configs.
    regionAt(1).frame_counter = 2;
    bytesRead = 0;
    bytesWritten = 0;
    pcm.clear();
    Require(hle.ProcessFrame(access, pcm, &error), "NativeA32DspHle steady aux0 frame failed");
    Require(bytesRead <= 8192U && bytesWritten <= 4096U,
            "NativeA32DspHle steady-state slice I/O exceeded 12 KiB budget");

    // Steady-state frame after disabling aux0: must skip both aux buffers.
    regionAt(0).frame_counter = 3;
    regionAt(0).dsp_configuration.aux_bus_enable[0] = 0U;
    regionAt(0).dsp_configuration.aux_bus_enable_0_dirty.Assign(1);
    bytesRead = 0;
    bytesWritten = 0;
    pcm.clear();
    Require(hle.ProcessFrame(access, pcm, &error), "NativeA32DspHle aux-off frame failed");
    Require(bytesRead <= 5120U && bytesWritten <= 1024U,
            "NativeA32DspHle aux-off slice I/O unexpectedly copied aux mix buffers");
}

void RunBenchmark() {
    using Clock = std::chrono::steady_clock;
    constexpr unsigned kVoices = 16U;
    constexpr unsigned kFrames = 2000U;
    constexpr double kTotalVoiceSamples =
        static_cast<double>(kVoices) * static_cast<double>(kFrames) * static_cast<double>(samples_per_frame);

    std::mt19937 rng(0xB31BEEFU);
    std::vector<u8> adpcmData(8192U);
    for (std::size_t f = 0; f < adpcmData.size() / 8U; ++f) {
        adpcmData[f * 8U] = static_cast<u8>(((f % 8U) << 4U) | (f % 6U));
        for (std::size_t b = 1U; b < 8U; ++b) {
            adpcmData[f * 8U + b] = static_cast<u8>(rng() & 0xFFU);
        }
    }
    std::vector<u8> pcmData(32768U);
    for (auto& b : pcmData) b = static_cast<u8>(rng() & 0xFFU);

    const std::array<s16, 16> adpcmCoeff{
        0, 0, 2048, 0, 0, 2048, 1024, 1024, 4096, -2048, 3584, -1536, 3072, -1024, 4608, -2560};
    s16_le adpcmCoeffLe[16]{};
    for (int i = 0; i < 16; ++i) adpcmCoeffLe[i] = adpcmCoeff[i];

    // 1. Per-stage microbenchmarks (ns/sample).
    auto timeStage = [](const char* name, double samples, auto&& fn) {
        fn(); // warmup
        const auto t0 = Clock::now();
        const uint64_t sink = fn();
        const double ns = static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        std::printf("audio_b31 %-18s %6.2f ns/sample  (sink=%llx)\n",
                    name, ns / samples, static_cast<unsigned long long>(sink & 0xFFFFULL));
    };

    // BiquadFilter (mono + stereo mix matching SM3DL: 80% mono, 20% stereo).
    timeStage("biquad_filter", 10.0 * kFrames * samples_per_frame, [&]() -> uint64_t {
        std::array<SourceFilters, 10> filters;
        std::array<StereoFrame16, 10> frames{};
        for (std::size_t v = 0; v < 10U; ++v) {
            filters[v].Enable(false, true);
            Configuration::BiquadFilter bc{};
            bc.b0 = 8192; bc.b1 = 4096; bc.b2 = 2048; bc.a1 = 3072; bc.a2 = -1024;
            filters[v].Configure(bc);
            const bool mono = v < 8U;
            for (std::size_t i = 0; i < samples_per_frame; ++i) {
                const s16 l = static_cast<s16>((i * 197 + v * 311) & 0x3FFF);
                frames[v][i] = {l, mono ? l : static_cast<s16>(l ^ 0x1234)};
            }
        }
        uint64_t sink = 0;
        for (unsigned f = 0; f < kFrames; ++f) {
            for (std::size_t v = 0; v < 10U; ++v) {
                StereoFrame16 cur = frames[v];
                filters[v].ProcessFrame(cur);
                sink += static_cast<u16>(cur[159][0]);
            }
        }
        return sink;
    });

    // SimpleFilter (80% mono, 20% stereo).
    timeStage("simple_filter", 6.0 * kFrames * samples_per_frame, [&]() -> uint64_t {
        std::array<SourceFilters, 6> filters;
        std::array<StereoFrame16, 6> frames{};
        for (std::size_t v = 0; v < 6U; ++v) {
            filters[v].Enable(true, false);
            Configuration::SimpleFilter sc{};
            sc.b0 = 20000; sc.a1 = 12000;
            filters[v].Configure(sc);
            const bool mono = v < 5U;
            for (std::size_t i = 0; i < samples_per_frame; ++i) {
                const s16 l = static_cast<s16>((i * 173 + v * 401) & 0x3FFF);
                frames[v][i] = {l, mono ? l : static_cast<s16>(l ^ 0x0555)};
            }
        }
        uint64_t sink = 0;
        for (unsigned f = 0; f < kFrames; ++f) {
            for (std::size_t v = 0; v < 6U; ++v) {
                StereoFrame16 cur = frames[v];
                filters[v].ProcessFrame(cur);
                sink += static_cast<u16>(cur[159][0]);
            }
        }
        return sink;
    });

    // AudioInterp::Linear (12 mono fractional, 2 mono 1.0, 2 stereo fractional).
    timeStage("interp_linear", kTotalVoiceSamples, [&]() -> uint64_t {
        constexpr std::size_t kQueueLen = 4096U;
        StereoBuffer16 monoRaw(kQueueLen);
        StereoBuffer16 stereoRaw(kQueueLen);
        for (std::size_t i = 0; i < kQueueLen; ++i) {
            const s16 l = static_cast<s16>((i * 251) & 0x3FFF);
            monoRaw[i] = {l, l};
            stereoRaw[i] = {l, static_cast<s16>(l ^ 0x1111)};
        }
        const std::array<float, kVoices> rates{
            1.0f, 1.0f, 0.47f, 0.63f, 0.79f, 0.88f, 0.94f, 1.07f,
            1.15f, 1.26f, 1.38f, 1.49f, 1.61f, 1.73f, 0.82f, 1.19f};
        std::array<AudioInterp::State, kVoices> states{};
        std::array<AudioInterp::StereoBuffer16, kVoices> queues{};
        auto refill = [&](unsigned v) {
            const auto& src = (v < 14U) ? monoRaw : stereoRaw;
            std::memcpy(queues[v].Overwrite(kQueueLen), src.data(),
                        kQueueLen * sizeof(StereoBuffer16::value_type));
            queues[v].SetMono(v < 14U);
        };
        for (unsigned v = 0; v < kVoices; ++v) refill(v);
        StereoFrame16 out{};
        uint64_t sink = 0;
        for (unsigned f = 0; f < kFrames; ++f) {
            for (unsigned v = 0; v < kVoices; ++v) {
                if (queues[v].size() < 400U) refill(v);
                std::size_t pos = 0;
                AudioInterp::Linear(states[v], queues[v], rates[v], out, pos);
                sink += static_cast<u16>(out[159][0]);
            }
        }
        return sink;
    });

    // Codec::DecodeADPCMInto (continuous 14-sample frames).
    timeStage("adpcm_decode", 400.0 * 4000.0, [&]() -> uint64_t {
        constexpr std::size_t kSamples = 4000U;
        std::vector<std::array<s16, 2>> out(Codec::ADPCMOutputSamples(kSamples));
        Codec::ADPCMState st{};
        uint64_t sink = 0;
        for (unsigned iter = 0; iter < 400U; ++iter) {
            Codec::DecodeADPCMInto(out.data(), adpcmData.data(), kSamples, adpcmCoeff, st);
            sink += static_cast<u16>(out.back()[0]);
        }
        return sink;
    });

    // Source::MixInto (16 voices, mix 0 + mix 1, typical front-only and quad gains).
    timeStage("mix_into", kTotalVoiceSamples, [&]() -> uint64_t {
        std::vector<Source> sources;
        sources.reserve(kVoices);
        for (unsigned v = 0; v < kVoices; ++v) {
            sources.emplace_back(v);
            sources.back().SetMemoryResolver([&](u32, std::size_t) -> const u8* {
                return pcmData.data();
            });
            Configuration cfg{};
            std::memset(&cfg, 0, sizeof(cfg));
            cfg.enable = 1;
            cfg.enable_dirty.Assign(1);
            cfg.rate_multiplier = 1.0f;
            cfg.rate_multiplier_dirty.Assign(1);
            cfg.interpolation_mode = Configuration::InterpolationMode::Linear;
            cfg.interpolation_dirty.Assign(1);
            cfg.format.Assign(Configuration::Format::PCM16);
            cfg.mono_or_stereo.Assign(Configuration::MonoOrStereo::Stereo);
            cfg.format_dirty.Assign(1);
            cfg.mono_or_stereo_dirty.Assign(1);
            cfg.physical_address = 0x20000000U;
            cfg.length = 1024U;
            cfg.is_looping.Assign(1);
            cfg.embedded_buffer_dirty.Assign(1);
            cfg.gain[0][0] = 0.45f;
            cfg.gain[0][1] = 0.40f;
            cfg.gain[0][2] = (v % 4U == 0U) ? 0.15f : 0.0f;
            cfg.gain[0][3] = (v % 4U == 0U) ? 0.15f : 0.0f;
            cfg.gain_0_dirty.Assign(1);
            if (v % 3U == 0U) {
                cfg.gain[1][0] = 0.2f;
                cfg.gain[1][1] = 0.2f;
            }
            cfg.gain_1_dirty.Assign(1);
            sources.back().Tick(cfg, adpcmCoeffLe);
            Configuration idle{};
            std::memset(&idle, 0, sizeof(idle));
            sources.back().Tick(idle, adpcmCoeffLe);
        }
        QuadFrame32 mix0{};
        QuadFrame32 mix1{};
        uint64_t sink = 0;
        for (unsigned f = 0; f < kFrames; ++f) {
            mix0.fill({});
            mix1.fill({});
            for (unsigned v = 0; v < kVoices; ++v) {
                sources[v].MixInto(mix0, 0U);
                sources[v].MixInto(mix1, 1U);
            }
            sink += static_cast<uint64_t>(static_cast<u32>(mix0[159][0] ^ mix1[159][1]));
        }
        return sink;
    });

    // Full 16-voice multi-source mix (ADPCM + PCM16, non-integer rates,
    // Biquad + Simple filters, MixInto mix 0 + aux mix 1).
    timeStage("voice_mix_total", kTotalVoiceSamples, [&]() -> uint64_t {
        std::vector<Source> sources;
        sources.reserve(kVoices);
        const std::array<float, kVoices> rates{
            1.0f, 1.0f, 0.47f, 0.63f, 0.79f, 0.88f, 0.94f, 1.07f,
            1.15f, 1.26f, 1.38f, 1.49f, 1.61f, 1.73f, 0.82f, 1.19f};
        for (unsigned v = 0; v < kVoices; ++v) {
            sources.emplace_back(v);
            const bool isPcm = v >= 12U;
            sources.back().SetMemoryResolver([&, isPcm](u32, std::size_t) -> const u8* {
                return isPcm ? pcmData.data() : adpcmData.data();
            });
            Configuration cfg{};
            std::memset(&cfg, 0, sizeof(cfg));
            cfg.enable = 1;
            cfg.enable_dirty.Assign(1);
            cfg.rate_multiplier = rates[v];
            cfg.rate_multiplier_dirty.Assign(1);
            cfg.interpolation_mode = Configuration::InterpolationMode::Linear;
            cfg.interpolation_dirty.Assign(1);
            cfg.format.Assign(isPcm ? Configuration::Format::PCM16 : Configuration::Format::ADPCM);
            cfg.mono_or_stereo.Assign(v >= 14U ? Configuration::MonoOrStereo::Stereo
                                               : Configuration::MonoOrStereo::Mono);
            cfg.format_dirty.Assign(1);
            cfg.mono_or_stereo_dirty.Assign(1);
            cfg.physical_address = 0x20000000U + v * 64U;
            cfg.length = isPcm ? 2048U : 4000U;
            cfg.is_looping.Assign(1);
            cfg.embedded_buffer_dirty.Assign(1);
            cfg.adpcm_coefficients_dirty.Assign(1);
            cfg.gain[0][0] = 0.45f;
            cfg.gain[0][1] = 0.40f;
            cfg.gain[0][2] = (v % 4U == 0U) ? 0.15f : 0.0f;
            cfg.gain[0][3] = (v % 4U == 0U) ? 0.15f : 0.0f;
            cfg.gain_0_dirty.Assign(1);
            if (v % 3U == 0U) {
                cfg.gain[1][0] = 0.2f;
                cfg.gain[1][1] = 0.2f;
                cfg.gain[1][2] = 0.0f;
                cfg.gain[1][3] = 0.0f;
            }
            cfg.gain_1_dirty.Assign(1);
            cfg.gain_2_dirty.Assign(1);
            if (v < 10U) {
                cfg.biquad_filter_enabled.Assign(1);
                cfg.biquad_filter.b0 = 8192;
                cfg.biquad_filter.b1 = 4096;
                cfg.biquad_filter.b2 = 2048;
                cfg.biquad_filter.a1 = 3072;
                cfg.biquad_filter.a2 = -1024;
                cfg.biquad_filter_dirty.Assign(1);
            }
            if (v < 6U) {
                cfg.simple_filter_enabled.Assign(1);
                cfg.simple_filter.b0 = 20000;
                cfg.simple_filter.a1 = 12000;
                cfg.simple_filter_dirty.Assign(1);
            }
            cfg.filters_enabled_dirty.Assign(1);
            sources.back().Tick(cfg, adpcmCoeffLe);
        }

        Configuration idleCfg{};
        std::memset(&idleCfg, 0, sizeof(idleCfg));
        QuadFrame32 mix0{};
        QuadFrame32 mix1{};
        uint64_t sink = 0;
        for (unsigned f = 0; f < kFrames; ++f) {
            mix0.fill({});
            mix1.fill({});
            for (unsigned v = 0; v < kVoices; ++v) {
                sources[v].Tick(idleCfg, adpcmCoeffLe);
                sources[v].MixInto(mix0, 0U);
                sources[v].MixInto(mix1, 1U);
            }
            sink += static_cast<uint64_t>(static_cast<u32>(mix0[159][0] ^ mix1[159][1]));
        }
        return sink;
    });
}

} // namespace

int main(int argc, char** argv) {
    AudioInterp::OverrideQuality(AudioInterp::Quality::Original);
    const bool bench = argc > 1 && std::string(argv[1]) == "--bench";
    const bool benchOnly = argc > 1 && std::string(argv[1]) == "--bench-only";
    if (!benchOnly) {
        TestSourceFiltersEquivalence();
        TestLinearInterpolationEquivalence();
        TestAdpcmDecodeEquivalence();
        TestSourceMixIntoEquivalence();
        TestMixersAndDspSliceIoEquivalence();
        std::puts("sm3dl_native_audio_mix_equivalence_tests: ok");
    }
    if (bench || benchOnly) {
        RunBenchmark();
    }
    AudioInterp::OverrideQuality(std::nullopt);
    return 0;
}
