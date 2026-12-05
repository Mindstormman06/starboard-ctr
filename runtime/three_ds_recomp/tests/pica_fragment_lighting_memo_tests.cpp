// Differential test: DecodePicaFragmentLighting memoizes per thread on the
// registers it reads. Every result must equal a decode on a fresh thread,
// whose cache is empty, including after changes outside the decoded range.
#include "fast/sm3dl/pica_fragment_lighting.h"
#include <bit>
#include <cstdio>
#include <thread>
#include <vector>
using namespace Fast::Sm3dl;
static std::vector<uint32_t> Signature(const PicaFragmentLightingState& s) {
    std::vector<uint32_t> out;
    auto f = [&](float v) { out.push_back(std::bit_cast<uint32_t>(v)); };
    auto c = [&](const PicaLightingColor& v) { for (float x : v.Rgb) f(x); };
    out.insert(out.end(), {s.Enabled, s.ActiveLightCount, s.EnvironmentConfiguration, s.FresnelSelector,
        s.BumpTextureUnit, s.ShadowTextureUnit, uint32_t(s.BumpMode), s.ClampHighlights, s.RecalculateBumpVectors,
        s.ShadowFactorEnabled, s.ShadowPrimary, s.ShadowSecondary, s.ShadowAlpha, s.InvertShadow, s.Config0, s.Config1});
    for (auto p : s.LightPermutation) out.push_back(p);
    for (const auto& l : s.Lights) {
        c(l.Specular0); c(l.Specular1); c(l.Diffuse); c(l.Ambient);
        for (float x : l.Position) f(x);
        for (float x : l.SpotDirection) f(x);
        f(l.DistanceAttenuationBias); f(l.DistanceAttenuationScale);
        out.insert(out.end(), {l.Directional, l.TwoSidedDiffuse, l.GeometricFactor0, l.GeometricFactor1,
            l.ShadowEnabled, l.SpotAttenuationEnabled, l.DistanceAttenuationEnabled});
    }
    c(s.GlobalAmbient);
    for (const auto& l : s.LutSamplers) { out.push_back(l.AbsoluteInput); out.push_back(uint32_t(l.Input)); f(l.Scale); }
    return out;
}
int main() {
    std::vector<uint32_t> regs(0x300, 0);
    uint32_t r = 0x1234567u;
    auto next = [&] { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
    int failures = 0, hits = 0;
    for (int i = 0; i < 20000; ++i) {
        switch (next() % 4) {
        case 0: regs[next() % 0x300] = next(); break;                     // anywhere
        case 1: regs[0x140 + next() % (0x1DA - 0x140)] = next(); break;   // lighting range
        case 2: regs[0x08F] ^= 1; break;                                   // enable
        default: regs[next() % 0x140] = next(); ++hits; break;            // outside the range read
        }
        const auto cached = Signature(DecodePicaFragmentLighting(regs));
        std::vector<uint32_t> fresh;
        std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(regs)); }).join();
        if (cached != fresh && ++failures < 5) std::printf("mismatch at %d\n", i);
    }
    // 16 distinct lighting configurations must stay resident without thrashing
    // their DataRevision across rounds (mirrors multi-material scenes).
    {
        std::vector<std::vector<uint32_t>> configs(17U, std::vector<uint32_t>(0x300, 0U));
        for (size_t c = 0U; c < configs.size(); ++c) {
            configs[c][0x08FU] = 1U;
            configs[c][0x142U] = 0x00101010U + static_cast<uint32_t>(c) * 0x00070503U;
            configs[c][0x1C0U] = 0x00202020U + static_cast<uint32_t>(c) * 0x00010305U;
            configs[c][0x1C2U] = static_cast<uint32_t>(c & 7U);
        }
        std::vector<uint64_t> revisions(16U, 0U);
        for (size_t c = 0U; c < 16U; ++c) {
            const auto cached = Signature(DecodePicaFragmentLighting(configs[c]));
            revisions[c] = LastDecodedPicaFragmentLightingDataRevision();
            if (revisions[c] == 0U) {
                std::printf("missing revision for config %zu\n", c);
                ++failures;
            }
            std::vector<uint32_t> fresh;
            std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(configs[c])); }).join();
            if (cached != fresh) {
                std::printf("16-slot mismatch at %zu\n", c);
                ++failures;
            }
        }
        for (int round = 0; round < 3; ++round) {
            for (size_t c = 0U; c < 16U; ++c) {
                (void)DecodePicaFragmentLighting(configs[c]);
                if (LastDecodedPicaFragmentLightingDataRevision() != revisions[c]) {
                    std::printf("16-slot thrash at round %d config %zu\n", round, c);
                    ++failures;
                }
            }
        }
        // 17th config matches fresh decode.
        const auto cached17 = Signature(DecodePicaFragmentLighting(configs[16U]));
        std::vector<uint32_t> fresh17;
        std::thread([&] { fresh17 = Signature(DecodePicaFragmentLighting(configs[16U])); }).join();
        if (cached17 != fresh17) {
            std::printf("17th config mismatch\n");
            ++failures;
        }
    }
    // 128 distinct lighting configurations must stay resident without conflict
    // thrash, and evicting past 128 entries must keep HashIndex consistent.
    {
        std::vector<std::vector<uint32_t>> configs(160U, std::vector<uint32_t>(0x300, 0U));
        for (size_t c = 0U; c < configs.size(); ++c) {
            configs[c][0x08FU] = 1U;
            configs[c][0x142U] = 0x00302010U + static_cast<uint32_t>(c) * 0x00030507U;
            configs[c][0x1C0U] = 0x00403020U + static_cast<uint32_t>(c) * 0x00050301U;
            configs[c][0x1C2U] = static_cast<uint32_t>(c & 7U);
        }
        std::vector<uint64_t> revisions(128U, 0U);
        for (size_t c = 0U; c < 128U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
            revisions[c] = LastDecodedPicaFragmentLightingDataRevision();
        }
        for (int round = 0; round < 2; ++round) {
            for (size_t c = 0U; c < 128U; ++c) {
                (void)DecodePicaFragmentLighting(configs[c]);
                if (LastDecodedPicaFragmentLightingDataRevision() != revisions[c]) {
                    std::printf("128-slot thrash at round %d config %zu\n", round, c);
                    ++failures;
                }
            }
        }
        // Push 32 more configs to exercise backward-shift deletion in HashIndex,
        // then verify remaining 96 resident entries keep their revisions and all
        // 160 configs still decode identically to a fresh thread.
        for (size_t c = 128U; c < 160U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
        }
        for (size_t c = 32U; c < 128U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
            if (LastDecodedPicaFragmentLightingDataRevision() != revisions[c]) {
                std::printf("post-eviction thrash at config %zu\n", c);
                ++failures;
            }
        }
        for (size_t c = 0U; c < 160U; c += 17U) {
            const auto cached = Signature(DecodePicaFragmentLighting(configs[c]));
            std::vector<uint32_t> fresh;
            std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(configs[c])); }).join();
            if (cached != fresh) {
                std::printf("post-eviction mismatch at config %zu\n", c);
                ++failures;
            }
        }
    }
    std::printf("%s (%d steps outside the decoded range)\n", failures ? "FAILED" : "lighting memo matches fresh decode", hits);
    return failures != 0;
}
