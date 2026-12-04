// Generates the fragment GLSL the deko3d backend would ask for, from PICA
// register values written offline (for example from CMB materials by
// tools/sm3dl/cmb_tev_registers.py). Each input line is
//   <id> <reg>=<value> [<reg>=<value> ...]
// with hex registers and values; the registers are applied over a minimal
// draw (one triangle, texture 0 on). Writes <dir>/<id>.glsl (GLSL 4.3, the
// text the pack is keyed by) and prints "<id> frag_<key>" per line.
//
//   sm3dl_deko3d_register_glsl_dump <entrada.txt> <diretório>
#include "fast/backends/gfx_deko3d_shader_pack.h"
#include "fast/renderer3ds/pica_gl_shader_dialect.h"
#include "sm3dl_native_pica_fragment_shader_gen.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

Sm3dlNativeGame::Sm3dlPicaDrawPacket BasePacket() {
    Sm3dlNativeGame::Sm3dlPicaDrawPacket packet;
    packet.VertexShader.ProgramWordCount = 1;
    packet.Registers[0x04FU] = 1U;
    packet.Registers[0x050U] = 0x03020100U;
    packet.Registers[0x080U] = 1U;
    packet.Registers[0x103U] = 0x00000F01U;
    for (const uint32_t stage : {0x0C0U, 0x0C8U, 0x0D0U, 0x0D8U, 0x0F0U, 0x0F8U}) {
        packet.Registers[stage + 0U] = 0x000F000FU;  // PREVIOUS, REPLACE
        packet.Registers[stage + 3U] = 0xFFFFFFFFU;
    }
    return packet;
}

Sm3dlNativeGame::Sm3dlPicaDecodedDrawState BaseState() {
    Sm3dlNativeGame::Sm3dlPicaDecodedDrawState state;
    state.ShaderInterface.OutputMask = 1U;
    state.VertexInput.AttributeCount = 1U;
    state.VertexInput.Attributes[0].Format = Sm3dlNativeGame::Sm3dlPicaVertexFormat::Float;
    state.VertexInput.Attributes[0].ComponentCount = 3U;
    state.VertexInput.Loaders[0].ByteStride = 12U;
    state.VertexInput.Loaders[0].ComponentCount = 1U;
    state.VertexInput.VertexCount = 3U;
    state.Framebuffer.Width = 240U;
    state.Framebuffer.Height = 400U;
    state.OutputMerger.ColorWriteMask = 0x0FU;
    return state;
}

} // namespace

int main(int argc, char** argv) {
    bool rasterDepth = false;
    int argIndex = 1;
    if (argIndex < argc && std::string(argv[argIndex]) == "--raster-depth") {
        rasterDepth = true;
        ++argIndex;
    }
    if (argc - argIndex != 2) {
        std::fprintf(stderr, "uso: %s [--raster-depth] <entrada.txt> <diretório>\n", argv[0]);
        return 2;
    }
    std::ifstream input(argv[argIndex]);
    const std::filesystem::path directory(argv[argIndex + 1]);
    std::filesystem::create_directories(directory);
    int written = 0, failed = 0;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string id, assignment;
        if (!(fields >> id) || id[0] == '#') continue;
        auto packet = BasePacket();
        while (fields >> assignment) {
            const auto equals = assignment.find('=');
            const unsigned long reg = std::stoul(assignment.substr(0, equals), nullptr, 16);
            if (equals == std::string::npos || reg >= packet.Registers.size()) {
                std::fprintf(stderr, "%s: registrador inválido %s\n", id.c_str(), assignment.c_str());
                return 1;
            }
            packet.Registers[reg] = static_cast<uint32_t>(std::stoul(assignment.substr(equals + 1), nullptr, 16));
        }
        auto state = BaseState();
        if (rasterDepth) {
            state.Viewport.ZBuffering = true;
            state.Viewport.DepthRange = -1.0F;
            state.Viewport.NearPlane = 0.0F;
        }
        for (unsigned unit = 0; unit < 3U; ++unit) {
            state.Textures[unit].Enabled = (packet.Registers[0x080U] >> unit & 1U) != 0U;  // 2D
        }
        state.Texture2UsesCoordinate1 = (packet.Registers[0x080U] >> 13 & 1U) != 0U;
        Sm3dlNativeGame::Sm3dlPicaGeneratedFragmentShader generated;
        std::string error, translated;
        if (!Sm3dlNativeGame::GenerateSm3dlPicaFragmentShader(packet, state, generated, &error,
                                                              Sm3dlNativeGame::Sm3dlPicaShaderBuildPurpose::OfflineSource) ||
            !Fast::Renderer3ds::TranslatePicaShaderToOpenGl43(generated.Source, translated, &error)) {
            std::printf("%s erro %s\n", id.c_str(), error.c_str());
            ++failed;
            continue;
        }
        const uint64_t key = Fast::Deko3d::ShaderTextKey(Fast::Deko3d::ShaderStage::Fragment, translated);
        std::ofstream(directory / (id + ".glsl"), std::ios::binary | std::ios::trunc) << translated;
        std::printf("%s frag_%016llx\n", id.c_str(), static_cast<unsigned long long>(key));
        ++written;
    }
    std::fprintf(stderr, "%d gerados, %d com erro\n", written, failed);
    return written > 0 ? 0 : 1;
}
