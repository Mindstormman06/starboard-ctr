// Writes the GLSL 4.3 text of:
//  1) the eight parametric (uber) fragment programs the deko3d backend falls
//     back to, as frag_<key>.glsl; and
//  2) when optional 3DS SHBIN/archive files (code.bin, .shbin, .bsm, .bcsdr,
//     or Yaz0-compressed .szs) are supplied, every PICA vertex DVLE found in
//     them, as vert_<key>.glsl.
//
// Tools/sm3dl/deko3d_shader_pack.py --glsl <dir> then compiles both into
// shadercache/deko3d.pack so neither vertex nor fragment stages miss at runtime.
//
//   sm3dl_deko3d_parametric_glsl_dump <dir> [dvlb_or_szs_file ...]
#include "fast/backends/gfx_deko3d_shader_pack.h"
#include "fast/renderer3ds/pica_gl_shader_dialect.h"
#include "sm3dl_native_pica_fragment_shader_gen.h"
#include "sm3dl_native_pica_shader_gen.h"
#include "pica_dvlb_extract.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <directory> [dvlb_or_szs_file ...]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path directory(argv[1]);
    std::filesystem::create_directories(directory);
    int written = 0;
    for (unsigned index = 0; index < 12U; ++index) {
        const bool lighting = index >= 8U || (index & 1U) != 0U;
        const bool integerTex0 = index >= 8U ? ((index - 8U) & 1U) != 0U : (index & 2U) != 0U;
        const bool procTex = index >= 8U ? ((index - 8U) & 2U) != 0U : (index & 4U) != 0U;
        const bool usesLuts = index < 8U;
        Sm3dlNativeGame::Sm3dlPicaGeneratedFragmentShader generated;
        std::string error;
        if (!Sm3dlNativeGame::GenerateSm3dlPicaParametricBaseFragmentShader(
                lighting, integerTex0, generated, &error, procTex, usesLuts)) {
            std::fprintf(stderr, "base %u: no parametric program (%s)\n", index, error.c_str());
            continue;
        }
        std::string translated;
        if (!Fast::Renderer3ds::TranslatePicaShaderToOpenGl43(generated.Source, translated, &error)) {
            std::fprintf(stderr, "base %u: GL 4.3 translation failed (%s)\n", index, error.c_str());
            return 1;
        }
        const uint64_t key = Fast::Deko3d::ShaderTextKey(Fast::Deko3d::ShaderStage::Fragment, translated);
        char name[64];
        std::snprintf(name, sizeof(name), "frag_%016llx.glsl", static_cast<unsigned long long>(key));
        std::ofstream(directory / name, std::ios::binary | std::ios::trunc) << translated;
        std::printf("base %u (light=%u, luts=%u, integer texture0=%u, proctex=%u): %s, %zu bytes\n",
                    index, lighting ? 1U : 0U, usesLuts ? 1U : 0U, integerTex0 ? 1U : 0U,
                    procTex ? 1U : 0U, name, translated.size());
        ++written;
    }
    if (written != 12) {
        return 1;
    }

    std::unordered_set<uint64_t> emittedVertexKeys;
    size_t primaryDvles = 0U;
    size_t subsetVariants = 0U;
    for (int argIndex = 2; argIndex < argc; ++argIndex) {
        const std::filesystem::path inputPath(argv[argIndex]);
        std::ifstream input(inputPath, std::ios::binary);
        if (!input) {
            std::fprintf(stderr, "error opening %s\n", argv[argIndex]);
            return 1;
        }
        const std::vector<uint8_t> fileBytes(
            (std::istreambuf_iterator<char>(input)),
            std::istreambuf_iterator<char>());
        const std::vector<uint8_t> raw =
            Sm3dlNativeGame::DecompressYaz0IfNeeded(fileBytes);
        if (raw.empty() && !fileBytes.empty()) {
            std::fprintf(stderr, "error decompressing Yaz0: %s\n", argv[argIndex]);
            return 1;
        }
        const auto extracted =
            Sm3dlNativeGame::ExtractPicaDvlbVertexPrograms(raw, true);
        for (const auto& entry : extracted) {
            Sm3dlNativeGame::Sm3dlPicaGeneratedVertexShader generated;
            std::string error;
            if (!Sm3dlNativeGame::GenerateSm3dlPicaVertexShader(
                    entry.Packet, entry.State, generated, &error)) {
                std::fprintf(stderr,
                             "warning: %s@0x%zx dvle[%u] mask=0x%x skipped (%s)\n",
                             argv[argIndex], entry.DvlbOffset, entry.DvleIndex,
                             entry.OutputMask, error.c_str());
                continue;
            }
            std::string translated;
            if (!Fast::Renderer3ds::TranslatePicaShaderToOpenGl43(
                    generated.Source, translated, &error)) {
                std::fprintf(stderr,
                             "GL 4.3 error in %s@0x%zx dvle[%u]: %s\n",
                             argv[argIndex], entry.DvlbOffset, entry.DvleIndex,
                             error.c_str());
                return 1;
            }
            const uint64_t key = Fast::Deko3d::ShaderTextKey(
                Fast::Deko3d::ShaderStage::Vertex, translated);
            if (!emittedVertexKeys.insert(key).second) {
                continue;
            }
            char name[64];
            std::snprintf(name, sizeof(name), "vert_%016llx.glsl",
                          static_cast<unsigned long long>(key));
            std::ofstream(directory / name, std::ios::binary | std::ios::trunc)
                << translated;
            if (entry.SubsetVariant) {
                ++subsetVariants;
            } else {
                ++primaryDvles;
            }
            std::printf("vert %s@0x%zx dvle[%u] main=%u mask=0x%x%s: %s, %zu bytes\n",
                        inputPath.filename().string().c_str(), entry.DvlbOffset,
                        entry.DvleIndex, entry.MainOffset, entry.OutputMask,
                        entry.SubsetVariant ? " (subset)" : "", name,
                        translated.size());
        }
    }
    if (argc > 2) {
        std::printf("generated vertex shaders: %zu unique (%zu DVLEs + %zu UV subsets)\n",
                    emittedVertexKeys.size(), primaryDvles, subsetVariants);
    }
    return 0;
}
