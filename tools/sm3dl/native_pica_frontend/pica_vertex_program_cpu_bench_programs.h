#pragma once

// Shared synthetic vertex programs for sm3dl_pica_vertex_program_cpu_bench and
// the randomized reference-vs-fast equivalence tests in
// pica_vertex_program_cpu_tests.cpp. No game data is involved.

#include "pica_vertex_program_test_assembler.h"

#include <array>
#include <cstdint>
#include <vector>

namespace PicaVertexProgramBenchPrograms {

struct BenchShader {
    std::vector<uint32_t> Code;
    std::vector<uint32_t> Descriptors;
    std::array<std::array<float, 4>, 96> Floats{};
    std::array<std::array<uint8_t, 4>, 4> Integers{};
    std::array<bool, 16> Booleans{};
    uint32_t EntryPoint = 0;
};

// Program 1: the 2D sprite shader from ctr_single_screen_tests.cpp (MakeDraw).
inline BenchShader MakeSpriteBenchShader() {
    using namespace PicaVertexProgramTestAssembler;
    BenchShader shader;
    shader.Descriptors = {
        Descriptor("x", "zzzz"),
        Descriptor("xyzw"),
        Descriptor("xy", "xyzw", "zwzw", "xyzw"),
        Descriptor("xy", "yxyx", "xzxz", "ywyw"),
        Descriptor("zw"),
    };
    shader.Code = {
        F1(MOVA, 0, V(0), 0, 0),
        F1(MOV, R(1), C(20), 0, 1, A0X),
        Mad(R(0), V(0), R(1), R(1), 2),
        F1(MOV, R(3), C(1), 0, 1),
        Mad(O(0), R(0), C(1), R(3), 3),
        F1(MOV, O(0), C(2), 0, 4),
        F2(END, 0, 0),
    };
    shader.Floats[1] = {-1.0F / 120.0F, 1.0F, -1.0F / 160.0F, 1.0F};
    shader.Floats[2] = {0.0F, 0.0F, 0.5F, 1.0F};
    for (uint32_t i = 0; i < 16U; ++i) {
        const float base = static_cast<float>(i);
        shader.Floats[20U + i] = {8.0F + base * 12.0F, 6.0F + base * 8.0F,
                                  40.0F + base * 3.0F, 24.0F + base * 2.0F};
    }
    return shader;
}

// Program 2: a matrix transform with relative addressing, a 3-iteration LOOP,
// normal normalization (DP3 + RSQ + MUL), and a CMP + IFC branch with else.
inline BenchShader MakeMatrixLoopConditionalBenchShader() {
    using namespace PicaVertexProgramTestAssembler;
    BenchShader shader;
    const uint32_t dAll = 0U;      // xyzw, xyzw, xyzw, xyzw
    const uint32_t dX = 1U;        // x
    const uint32_t dY = 2U;        // y
    const uint32_t dZ = 3U;        // z
    const uint32_t dW = 4U;        // w
    const uint32_t dXy = 5U;       // xy
    const uint32_t dXyzSplat = 6U; // xyz, xyzw, xxxx
    const uint32_t dMad = 7U;      // xyzw, xyzw, xxxx, xyzw
    shader.Descriptors = {
        Descriptor("xyzw"),
        Descriptor("x"),
        Descriptor("y"),
        Descriptor("z"),
        Descriptor("w"),
        Descriptor("xy"),
        Descriptor("xyz", "xyzw", "xxxx"),
        Descriptor("xyzw", "xyzw", "xxxx", "xyzw"),
    };
    shader.Code = {
        F1(MOVA, 0, V(2), 0, dXy),                    // 0: a0.xy = bone / material indices
        F1(MOV, R(0), C(5), 0, dAll),                 // 1: r0 = base offset
        F3(LOOP, 7, 0, 0),                            // 2: loop body 3..7 (3 iterations: aL = 16, 21, 26)
        F1(DP4, R(2), C(0), V(0), dX, AL),            // 3
        F1(DP4, R(2), C(1), V(0), dY, AL),            // 4
        F1(DP4, R(2), C(2), V(0), dZ, AL),            // 5
        F1(MOV, R(2), C(3), 0, dW, AL),               // 6
        Mad(R(0), R(2), C(4), R(0), dMad, AL),        // 7: r0 += r2 * weight
        F1(DP3, R(1), C(40), V(1), dX, A0X),          // 8: transform normal by c40[a0.x]
        F1(DP3, R(1), C(41), V(1), dY, A0X),          // 9
        F1(DP3, R(1), C(42), V(1), dZ, A0X),          // 10
        F1(DP3, R(3), R(1), R(1), dX),                // 11: len^2
        F1(ADD, R(3), C(6), R(3), dX),                // 12: + epsilon
        F1(RSQ, R(3), R(3), 0, dX),                   // 13: invLen
        F1(MUL, O(2), R(1), R(3), dXyzSplat),         // 14: normalized normal
        Cmp(R(0), C(8), GT, LT, dAll),                // 15: compare world pos against threshold c8
        F2(IFC, 19, 2, CondX, true, false),           // 16: then = 17..18, else = 19..20, end = 21
        F1(MUL, R(4), C(50), V(3), dAll, A0Y),        // 17: then branch
        F1(MAX, O(1), R(4), C(9), dAll),              // 18
        F1(ADD, R(4), C(50), V(3), dAll, A0Y),        // 19: else branch
        F1(MIN, O(1), R(4), C(10), dAll),             // 20
        F1(DP4, O(0), C(0), R(0), dX),                // 21: 4x4 projection
        F1(DP4, O(0), C(1), R(0), dY),                // 22
        F1(DP4, O(0), C(2), R(0), dZ),                // 23
        F1(DP4, O(0), C(3), R(0), dW),                // 24
        F2(END, 0, 0),                                // 25
    };
    // Projection matrix in c0..c3.
    shader.Floats[0] = {1.25F, 0.0F, 0.0F, 0.0F};
    shader.Floats[1] = {0.0F, 1.75F, 0.0F, 0.0F};
    shader.Floats[2] = {0.0F, 0.0F, -1.02F, -0.20F};
    shader.Floats[3] = {0.0F, 0.0F, -1.0F, 1.0F};
    shader.Floats[5] = {0.0F, 0.0F, 0.0F, 1.0F};
    shader.Floats[6] = {1.0e-5F, 0.0F, 0.0F, 0.0F};
    shader.Floats[8] = {0.25F, -0.25F, 0.0F, 0.0F};
    shader.Floats[9] = {0.1F, 0.1F, 0.1F, 0.2F};
    shader.Floats[10] = {0.95F, 0.95F, 0.95F, 1.0F};
    shader.Integers[0] = {2U, 16U, 5U, 0U}; // 3 iterations: aL = 16, 21, 26
    for (uint32_t iter = 0; iter < 3U; ++iter) {
        const uint32_t base = 16U + iter * 5U;
        const float s = 0.25F + 0.15F * static_cast<float>(iter);
        shader.Floats[base + 0U] = {1.0F, 0.1F * s, 0.0F, 0.5F * s};
        shader.Floats[base + 1U] = {0.0F, 1.0F, -0.1F * s, -0.3F * s};
        shader.Floats[base + 2U] = {-0.05F * s, 0.0F, 1.0F, 0.8F * s};
        shader.Floats[base + 3U] = {0.0F, 0.0F, 0.0F, 1.0F};
        shader.Floats[base + 4U] = {1.0F / 3.0F, 0.0F, 0.0F, 0.0F};
    }
    for (uint32_t k = 0; k < 8U; ++k) {
        const float angle = 0.2F * static_cast<float>(k);
        shader.Floats[40U + k] = {1.0F, angle, 0.0F, 0.0F};
        shader.Floats[41U + k] = {-angle, 1.0F, 0.0F, 0.0F};
        shader.Floats[42U + k] = {0.0F, 0.0F, 1.0F, 0.0F};
        shader.Floats[50U + k] = {0.6F + 0.04F * static_cast<float>(k), 0.7F, 0.8F, 0.9F};
    }
    return shader;
}

// Program 3: NW4C-style boolean-branched ubershader (IFU / CALLU / CALL / JMPU)
// computing o0 position + o1 color + o2/o3 UVs + o4 lighting normal.
inline BenchShader MakeBoolUberBenchShader() {
    using namespace PicaVertexProgramTestAssembler;
    BenchShader shader;
    const uint32_t dAll = 0U;
    const uint32_t dX = 1U;
    const uint32_t dY = 2U;
    const uint32_t dZ = 3U;
    const uint32_t dW = 4U;
    const uint32_t dXyzSplat = 5U;
    shader.Descriptors = {
        Descriptor("xyzw"),
        Descriptor("x"),
        Descriptor("y"),
        Descriptor("z"),
        Descriptor("w"),
        Descriptor("xyz", "xyzw", "xxxx"),
    };
    shader.Code = {
        // 0..3: world transform into r0
        F1(DP4, R(0), C(10), V(0), dX),
        F1(DP4, R(0), C(11), V(0), dY),
        F1(DP4, R(0), C(12), V(0), dZ),
        F1(MOV, R(0), C(13), 0, dW),
        // 4: b0 = projection via subroutine at 19
        F3(CALLU, 19, 4, 0),
        // 5: b1 = vertex colour branch
        F3(IFU, 9, 2, 1),
        F1(MUL, R(2), V(3), C(20), dAll),
        F1(ADD, O(1), R(2), C(21), dAll),
        F2(NOP, 0, 0),
        F1(MOV, O(1), C(22), 0, dAll),
        F2(NOP, 0, 0),
        // 11: b2 = UV0 + UV1 transform
        F3(CALLU, 23, 6, 2),
        // 12: b3 = skip normal/lighting block via JMPU
        F3(JMPU, 18, 0, 3),
        F1(DP3, R(3), C(30), V(1), dX),
        F1(DP3, R(3), C(31), V(1), dY),
        F1(DP3, R(3), C(32), V(1), dZ),
        F1(DP3, R(4), R(3), R(3), dX),
        F1(RSQ, R(4), R(4), 0, dX),
        // 18: end
        F2(END, 0, 0),
        // 19..22: projection subroutine -> o0
        F1(DP4, O(0), C(0), R(0), dX),
        F1(DP4, O(0), C(1), R(0), dY),
        F1(DP4, O(0), C(2), R(0), dZ),
        F1(DP4, O(0), C(3), R(0), dW),
        // 23..28: UV subroutine -> o2, o3, o4
        F1(DP4, O(2), C(24), V(0), dX),
        F1(DP4, O(2), C(25), V(0), dY),
        F1(DP4, O(3), C(26), V(0), dX),
        F1(DP4, O(3), C(27), V(0), dY),
        F1(MUL, O(4), R(3), R(4), dXyzSplat),
        F1(ADD, O(4), O(4), C(28), dAll),
    };
    // Note: O(4) cannot be read; fix last line to read R(3) instead of O(4).
    shader.Code.back() = F1(ADD, O(4), R(3), C(28), dAll);
    shader.Booleans[0] = true;
    shader.Booleans[1] = true;
    shader.Booleans[2] = true;
    shader.Booleans[3] = false; // run normal block too
    shader.Floats[0] = {1.25F, 0.0F, 0.0F, 0.0F};
    shader.Floats[1] = {0.0F, 1.75F, 0.0F, 0.0F};
    shader.Floats[2] = {0.0F, 0.0F, -1.02F, -0.20F};
    shader.Floats[3] = {0.0F, 0.0F, -1.0F, 1.0F};
    shader.Floats[10] = {1.0F, 0.0F, 0.0F, 2.0F};
    shader.Floats[11] = {0.0F, 1.0F, 0.0F, -1.0F};
    shader.Floats[12] = {0.0F, 0.0F, 1.0F, 4.0F};
    shader.Floats[13] = {0.0F, 0.0F, 0.0F, 1.0F};
    for (uint32_t r = 20U; r <= 32U; ++r) {
        shader.Floats[r] = {0.5F, 0.25F, 0.75F, 1.0F};
    }
    return shader;
}

} // namespace PicaVertexProgramBenchPrograms
