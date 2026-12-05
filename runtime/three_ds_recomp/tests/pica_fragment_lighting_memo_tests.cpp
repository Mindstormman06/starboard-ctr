// Differential test: DecodePicaFragmentLighting memoizes per thread on the
// registers it reads. Every result must equal a decode on a fresh thread,
// whose cache is empty, including after changes outside the decoded range.
#include "fast/sm3dl/pica_fragment_lighting.h"
#include "fast/backends/pica_ab_cycle.h"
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
    // Enable widened caches (kCaches) to verify 16-slot and 32-slot residency
    // without thrash, then verify default 4-slot (v68) mode and mid-run toggles.
    Fast::PicaAbCycle::gState.Bits.store(Fast::PicaAbCycle::kCaches);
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
    // 32 distinct lighting configurations must stay resident without conflict
    // thrash, and evicting past 32 entries must keep HashIndex consistent.
    {
        std::vector<std::vector<uint32_t>> configs(48U, std::vector<uint32_t>(0x300, 0U));
        for (size_t c = 0U; c < configs.size(); ++c) {
            configs[c][0x08FU] = 1U;
            configs[c][0x142U] = 0x00302010U + static_cast<uint32_t>(c) * 0x00030507U;
            configs[c][0x1C0U] = 0x00403020U + static_cast<uint32_t>(c) * 0x00050301U;
            configs[c][0x1C2U] = static_cast<uint32_t>(c & 7U);
        }
        std::vector<uint64_t> revisions(32U, 0U);
        for (size_t c = 0U; c < 32U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
            revisions[c] = LastDecodedPicaFragmentLightingDataRevision();
        }
        for (int round = 0; round < 2; ++round) {
            for (size_t c = 0U; c < 32U; ++c) {
                (void)DecodePicaFragmentLighting(configs[c]);
                if (LastDecodedPicaFragmentLightingDataRevision() != revisions[c]) {
                    std::printf("32-slot thrash at round %d config %zu\n", round, c);
                    ++failures;
                }
            }
        }
        // Push 16 more configs to exercise backward-shift deletion in HashIndex,
        // then verify remaining 16 resident entries keep their revisions and all
        // 48 configs still decode identically to a fresh thread.
        for (size_t c = 32U; c < 48U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
        }
        for (size_t c = 16U; c < 32U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
            if (LastDecodedPicaFragmentLightingDataRevision() != revisions[c]) {
                std::printf("post-eviction thrash at config %zu\n", c);
                ++failures;
            }
        }
        for (size_t c = 0U; c < 48U; c += 5U) {
            const auto cached = Signature(DecodePicaFragmentLighting(configs[c]));
            std::vector<uint32_t> fresh;
            std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(configs[c])); }).join();
            if (cached != fresh) {
                std::printf("post-eviction mismatch at config %zu\n", c);
                ++failures;
            }
        }
        // Toggle back to default (0U: v68 4-slot cap) and back to kCaches (32-slot):
        // every decode must remain bit-identical to a fresh thread.
        Fast::PicaAbCycle::gState.Bits.store(0U);
        for (size_t c = 0U; c < 6U; ++c) {
            (void)DecodePicaFragmentLighting(configs[c]);
        }
        const uint64_t rev0Legacy = LastDecodedPicaFragmentLightingDataRevision();
        for (size_t c = 0U; c < 6U; ++c) {
            const auto cached = Signature(DecodePicaFragmentLighting(configs[c]));
            std::vector<uint32_t> fresh;
            std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(configs[c])); }).join();
            if (cached != fresh) {
                std::printf("kCaches default 4-slot mismatch at config %zu\n", c);
                ++failures;
            }
        }
        (void)rev0Legacy;
        Fast::PicaAbCycle::gState.Bits.store(Fast::PicaAbCycle::kCaches);
        for (size_t c = 0U; c < 32U; ++c) {
            const auto cached = Signature(DecodePicaFragmentLighting(configs[c]));
            std::vector<uint32_t> fresh;
            std::thread([&] { fresh = Signature(DecodePicaFragmentLighting(configs[c])); }).join();
            if (cached != fresh) {
                std::printf("kCaches restore mismatch at config %zu\n", c);
                ++failures;
            }
        }
        Fast::PicaAbCycle::gState.Bits.store(0U);
    }
    // Exhaustive bit-exactness of color (256 byte values), signed fixed13
    // (all 8192 values), and zero-light fast path against reference math.
    {
        for (uint32_t b = 0U; b < 256U; ++b) {
            std::vector<uint32_t> r2(0x300U, 0U);
            r2[0x08FU] = 1U;
            r2[0x1C0U] = (b << 20U) | (((b + 17U) & 0xFFU) << 10U) | ((255U - b) & 0xFFU);
            r2[0x140U] = r2[0x1C0U];
            const auto& decoded = DecodePicaFragmentLighting(r2);
            const float expectedR = static_cast<float>(b) / 255.0F;
            const float expectedG = static_cast<float>((b + 17U) & 0xFFU) / 255.0F;
            const float expectedB = static_cast<float>((255U - b) & 0xFFU) / 255.0F;
            if (std::bit_cast<uint32_t>(decoded.GlobalAmbient.Rgb[0]) != std::bit_cast<uint32_t>(expectedR) ||
                std::bit_cast<uint32_t>(decoded.GlobalAmbient.Rgb[1]) != std::bit_cast<uint32_t>(expectedG) ||
                std::bit_cast<uint32_t>(decoded.GlobalAmbient.Rgb[2]) != std::bit_cast<uint32_t>(expectedB) ||
                std::bit_cast<uint32_t>(decoded.Lights[0].Specular0.Rgb[0]) != std::bit_cast<uint32_t>(expectedR)) {
                std::printf("color bit-exact mismatch at byte %u\n", b);
                ++failures;
                break;
            }
            // Lights[1..7] are all zero -> must stay exactly +0.0F.
            for (size_t li = 1U; li < 8U; ++li) {
                if (std::bit_cast<uint32_t>(decoded.Lights[li].Position[0]) != 0U ||
                    std::bit_cast<uint32_t>(decoded.Lights[li].SpotDirection[2]) != 0U) {
                    std::printf("zero-light fast path mismatch at light %zu\n", li);
                    ++failures;
                    break;
                }
            }
        }
        for (uint32_t raw = 0U; raw < 0x2000U; ++raw) {
            std::vector<uint32_t> r2(0x300U, 0U);
            r2[0x08FU] = 1U;
            r2[0x146U] = raw | (raw << 16U);
            r2[0x147U] = raw;
            const auto& decoded = DecodePicaFragmentLighting(r2);
            int32_t signedVal = static_cast<int32_t>(raw);
            if ((signedVal & 0x1000) != 0) signedVal -= 0x2000;
            const float expected = static_cast<float>(signedVal) / 2047.0F;
            if (std::bit_cast<uint32_t>(decoded.Lights[0].SpotDirection[0]) != std::bit_cast<uint32_t>(expected) ||
                std::bit_cast<uint32_t>(decoded.Lights[0].SpotDirection[1]) != std::bit_cast<uint32_t>(expected) ||
                std::bit_cast<uint32_t>(decoded.Lights[0].SpotDirection[2]) != std::bit_cast<uint32_t>(expected)) {
                std::printf("fixed13 bit-exact mismatch at raw %u\n", raw);
                ++failures;
                break;
            }
        }
    }
    // Paged view (PicaPagedRegisterView) tests under default 4-slot LRU mode:
    // verify hot slot survives eviction of colder slots, PageL1 8-slot slice
    // keeps 4 alternating materials resident without thrashing DataRevision,
    // and uncacheable (ImmutableSlabId==0) views match fresh decode.
    {
        Fast::PicaAbCycle::gState.Bits.store(0U);
        constexpr size_t kNumConfigs = 6U;
        // Slab: slot 0 = all zero, then 2 pages per config (page 10 and page 14) + 1 enable page.
        std::vector<uint32_t> slab((1U + kNumConfigs * 2U + 1U) * 32U, 0U);
        const uint16_t enableSlot = static_cast<uint16_t>(1U + kNumConfigs * 2U);
        slab[size_t{enableSlot} * 32U + (0x08FU & 31U)] = 1U;
        std::array<std::array<uint16_t, 24>, kNumConfigs> slotTables{};
        std::array<Fast::Renderer3ds::PicaPagedRegisterView, kNumConfigs> views{};
        std::array<Fast::Renderer3ds::PicaPagedRegisterView, kNumConfigs> uncacheableViews{};
        for (size_t c = 0U; c < kNumConfigs; ++c) {
            const uint16_t p10 = static_cast<uint16_t>(1U + c * 2U);
            const uint16_t p14 = static_cast<uint16_t>(2U + c * 2U);
            slab[size_t{p10} * 32U + 2U] = 0x00112233U + static_cast<uint32_t>(c) * 0x00030507U;
            slab[size_t{p14} * 32U + 0U] = 0x00445566U + static_cast<uint32_t>(c) * 0x00010101U;
            slab[size_t{p14} * 32U + 2U] = static_cast<uint32_t>(c & 7U);
            slotTables[c][0x08FU >> 5U] = enableSlot;
            slotTables[c][10U] = p10;
            slotTables[c][14U] = p14;
            views[c] = {slab.data(), slotTables[c].data(), 1U};
            uncacheableViews[c] = {slab.data(), slotTables[c].data(), 0U};
        }
        // Warm configs 0..3 and record their revisions.
        std::array<uint64_t, 4> revs{};
        for (size_t c = 0U; c < 4U; ++c) {
            (void)DecodePicaFragmentLighting(views[c], revs[c]);
        }
        // Alternate all 4 configs across 3 rounds -> zero thrash.
        for (int round = 0; round < 3; ++round) {
            for (size_t c = 0U; c < 4U; ++c) {
                uint64_t rev = 0U;
                (void)DecodePicaFragmentLighting(views[c], rev);
                if (rev != revs[c]) {
                    std::printf("default 4-slot paged thrash round=%d cfg=%zu\n", round, c);
                    ++failures;
                }
            }
        }
        // Touch config 0 right before inserting config 4 -> LRU must keep config 0
        // resident (FIFO would have evicted slot 0!).
        uint64_t rev0 = 0U;
        (void)DecodePicaFragmentLighting(views[0], rev0);
        uint64_t rev4 = 0U;
        (void)DecodePicaFragmentLighting(views[4], rev4);
        uint64_t rev0After = 0U;
        (void)DecodePicaFragmentLighting(views[0], rev0After);
        if (rev0After != revs[0]) {
            std::printf("default 4-slot LRU failed to keep hot config 0 resident\n");
            ++failures;
        }
        // Uncacheable repeat must hit LastSlotIndex and return identical signature.
        uint64_t uRev1 = 0U;
        uint64_t uRev2 = 0U;
        const auto sig1 = Signature(DecodePicaFragmentLighting(uncacheableViews[5], uRev1));
        const auto sig2 = Signature(DecodePicaFragmentLighting(uncacheableViews[5], uRev2));
        if (sig1 != sig2 || uRev1 != uRev2) {
            std::printf("uncacheable paged LastSlotIndex mismatch\n");
            ++failures;
        }
    }
    std::printf("%s (%d steps outside the decoded range)\n", failures ? "FAILED" : "lighting memo matches fresh decode", hits);
    return failures != 0;
}
