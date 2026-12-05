// Dump-free host benchmark for EvaluatePicaVertexProgramOnCpu (backlog B28).
// Evaluates (1) the sprite program from ctr_single_screen_tests.cpp (MakeDraw)
// and (2) a matrix-transform program with relative addressing, a LOOP, and a
// CMP + IFC conditional on N synthetic vertex inputs (default 1,000,000),
// printing nanoseconds per evaluation.

#include "pica_vertex_program_cpu.h"
#include "pica_vertex_program_cpu_bench_programs.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

using Sm3dlNativeGame::EvaluatePicaVertexProgramOnCpu;
using Sm3dlNativeGame::PicaVertexProgramCpuInput;
using Sm3dlNativeGame::PicaVertexProgramCpuTaint;
using PicaVertexProgramBenchPrograms::BenchShader;

volatile float gSink = 0.0F;

std::vector<std::array<std::array<float, 4>, 16>> BuildInputPool(size_t count) {
    std::vector<std::array<std::array<float, 4>, 16>> pool(count);
    uint32_t state = 0xC0FFEE11U;
    const auto nextFloat = [&] {
        state = state * 1664525U + 1013904223U;
        return static_cast<float>(static_cast<int32_t>(state >> 8U) - 8388608) / 8388608.0F;
    };
    for (size_t i = 0; i < count; ++i) {
        auto& v = pool[i];
        // v0: corner / position
        v[0] = {static_cast<float>(i & 1U), static_cast<float>((i >> 1U) & 1U),
                static_cast<float>(i & 15U), 1.0F};
        // v1: normal
        v[1] = {nextFloat(), nextFloat(), nextFloat() + 0.5F, 0.0F};
        // v2: relative indices in [0..5] so both branches and valid c[] rows run
        v[2] = {static_cast<float>(i % 6U), static_cast<float>((i / 3U) % 6U), 0.0F, 0.0F};
        // v3: vertex colour
        v[3] = {0.5F + 0.4F * nextFloat(), 0.5F + 0.4F * nextFloat(),
                0.5F + 0.4F * nextFloat(), 0.8F};
        // Toggle v0.x sign across vertices so CMP + IFC exercises both then and else.
        if ((i & 1U) != 0U) v[0][0] = -1.5F + nextFloat();
        else v[0][0] = 1.5F + nextFloat();
    }
    return pool;
}

struct BenchTiming {
    double PlainNs = 0.0;
    double ReadsNs = 0.0;
    double Out0Ns = 0.0;
    double TaintNs = 0.0;
};

BenchTiming RunBench(const char* name, const BenchShader& shader,
                     const std::vector<std::array<std::array<float, 4>, 16>>& pool,
                     uint64_t iterations, bool includeTaint) {
    PicaVertexProgramCpuInput input;
    input.Program = shader.Code;
    input.Swizzles = shader.Descriptors;
    input.FloatUniforms = &shader.Floats;
    input.IntegerUniforms = &shader.Integers;
    input.BooleanUniforms = &shader.Booleans;
    input.EntryPoint = shader.EntryPoint;

    const size_t mask = pool.size() - 1U;
    // Warmup.
    float acc = 0.0F;
    for (size_t i = 0; i < 4096U; ++i) {
        const auto res = EvaluatePicaVertexProgramOnCpu(input, pool[i & mask]);
        if (!res.Completed) {
            std::fprintf(stderr, "benchmark warmup failed on %s\n", name);
            std::exit(1);
        }
        acc += res.Outputs[0][0] + res.Outputs[0][1];
    }

    const auto startPlain = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < iterations; ++i) {
        const auto res = EvaluatePicaVertexProgramOnCpu(input, pool[static_cast<size_t>(i) & mask]);
        acc += res.Outputs[0][0] + res.Outputs[1][0];
    }
    const auto endPlain = std::chrono::steady_clock::now();

    std::array<uint64_t, 2> reads{};
    input.FloatUniformReads = &reads;
    const auto startReads = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < iterations; ++i) {
        const auto res = EvaluatePicaVertexProgramOnCpu(input, pool[static_cast<size_t>(i) & mask]);
        acc += res.Outputs[0][1] + static_cast<float>(reads[0] & 1U);
    }
    const auto endReads = std::chrono::steady_clock::now();

    const auto startOut0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < iterations; ++i) {
        std::array<float, 4> out0;
        if (Sm3dlNativeGame::EvaluatePicaVertexProgramOutputOnCpu(
                input, pool[static_cast<size_t>(i) & mask], 0U, out0)) {
            acc += out0[0] + static_cast<float>(reads[0] & 1U);
        }
    }
    const auto endOut0 = std::chrono::steady_clock::now();
    input.FloatUniformReads = nullptr;

    double taintNs = 0.0;
    if (includeTaint) {
        const uint64_t taintIters = iterations / 10U > 0U ? iterations / 10U : iterations;
        PicaVertexProgramCpuTaint taint;
        input.Taint = &taint;
        const auto startTaint = std::chrono::steady_clock::now();
        for (uint64_t i = 0; i < taintIters; ++i) {
            const auto res = EvaluatePicaVertexProgramOnCpu(input, pool[static_cast<size_t>(i) & mask]);
            acc += res.Outputs[0][0] + static_cast<float>(taint.Read[0] & 1U);
        }
        const auto endTaint = std::chrono::steady_clock::now();
        taintNs = std::chrono::duration<double, std::nano>(endTaint - startTaint).count() /
                  static_cast<double>(taintIters);
        input.Taint = nullptr;
    }

    gSink = acc;
    BenchTiming timing;
    timing.PlainNs = std::chrono::duration<double, std::nano>(endPlain - startPlain).count() /
                     static_cast<double>(iterations);
    timing.ReadsNs = std::chrono::duration<double, std::nano>(endReads - startReads).count() /
                     static_cast<double>(iterations);
    timing.Out0Ns = std::chrono::duration<double, std::nano>(endOut0 - startOut0).count() /
                    static_cast<double>(iterations);
    timing.TaintNs = taintNs;
    if (includeTaint) {
        std::printf("%-24s evals=%llu  plain=%7.2f ns  reads=%7.2f ns  out0=%7.2f ns  taint=%7.2f ns\n",
                    name, static_cast<unsigned long long>(iterations),
                    timing.PlainNs, timing.ReadsNs, timing.Out0Ns, timing.TaintNs);
    } else {
        std::printf("%-24s evals=%llu  plain=%7.2f ns  reads=%7.2f ns  out0=%7.2f ns\n",
                    name, static_cast<unsigned long long>(iterations),
                    timing.PlainNs, timing.ReadsNs, timing.Out0Ns);
    }
    return timing;
}

} // namespace

int main(int argc, char** argv) {
    uint64_t iterations = 1'000'000ULL;
    bool includeTaint = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--evals=", 8) == 0) {
            iterations = std::strtoull(argv[i] + 8, nullptr, 10);
        } else if (std::strcmp(argv[i], "--no-taint") == 0) {
            includeTaint = false;
        }
    }
    if (iterations == 0U) iterations = 1'000'000ULL;

    const auto pool = BuildInputPool(256U);
    const auto sprite = PicaVertexProgramBenchPrograms::MakeSpriteBenchShader();
    const auto matrix = PicaVertexProgramBenchPrograms::MakeMatrixLoopConditionalBenchShader();
    const auto boolUber = PicaVertexProgramBenchPrograms::MakeBoolUberBenchShader();

    (void)RunBench("sprite (MakeDraw, 7w)", sprite, pool, iterations, includeTaint);
    (void)RunBench("matrix_loop_if (26w)", matrix, pool, iterations, includeTaint);
    (void)RunBench("bool_uber (29w)", boolUber, pool, iterations, includeTaint);
    return 0;
}
