// Harness for the port's whole deko3d renderer (GfxRenderingAPIDeko3d, linked
// from the Switch build's runtime library) without the game: synthetic PICA
// draws with hand-written shaders, a presented display transfer per frame,
// and a hash of the window picture of chosen frames.
//
// Purpose: config/deko3d_early_submit (and any later change of the draw path)
// must not change the picture. Run it once without the file and once with it;
// the "hash" lines of logs/dk3render.txt must be the same in both runs.
//
// A frame: a background quad over the whole 240x400 PICA target, then a grid
// of small quads, each with its own uniforms; every third one samples one of
// eight 32x32 textures (new textures appear every 16 frames, so uploads and
// descriptor writes fall between parts); every fifth one is blended over what
// is under it (order matters); half of the quads use the geometry cache, a
// quarter are indexed. Then the transfer to the window.
//
// Shaders: the three stages below are compiled by uam into a pack like the
// game's. The first run finds no pack entry for them: the renderer writes
// their GL 4.3 texts to sdmc:/switch/sm3dl/logs/deko3d_shaders/ (and skips
// the draws). port/dk3render/run.sh builds the pack from those files and
// runs again. With config/shader_fast "0" (run.sh writes it; fast arithmetic is the default since
// 2026-12-08) the renderer reads shadercache/deko3d.pack.
//
// Report: sdmc:/switch/sm3dl/logs/dk3render.txt; the renderer's own log is
// logs/deko3d.txt. Written 2026-12-01 in a cloud session and run there in
// Ryujinx 1.3.3 with a software Vulkan driver.
#include "gfx_deko3d_api.h"

#include "fast/backends/gfx_deko3d.h"
#include "fast/backends/pica_ab_cycle.h"

#include <malloc.h>

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

void Line(const char* format, ...) {
    char line[2000];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/logs/dk3render.txt", "a")) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

// Canonical (Vulkan dialect) texts, as the game's generator declares its
// blocks: the renderer translates them to GL 4.3 and looks the result up in
// the pack by its hash.
const char kVertexSource[] = R"(#version 450
layout(location=0) in vec4 a_position;
layout(location=1) in vec4 a_color;
layout(location=0) out vec4 pica_primary_color;
layout(location=1) out vec2 pica_texcoord0;
layout(set=0,binding=0,std140) uniform PicaVertexUniforms {
    uint b;
    int flip_viewport;
    uvec4 i[4];
    vec4 f[96];
} uniforms;
void main() {
    vec4 pica_position = vec4(a_position.xy * uniforms.f[0].xy + uniforms.f[0].zw, a_position.z, 1.0);
    pica_primary_color = a_color * uniforms.f[1];
    pica_texcoord0 = a_position.xy * 0.5 + vec2(0.5);
    gl_Position = vec4(pica_position.x, pica_position.y, -pica_position.z, pica_position.w);
}
)";

#define DK3RENDER_FRAGMENT_BLOCK \
    "struct PicaTevProgram {\n    uvec4 stages[6];\n    uvec4 control;\n};\n" \
    "struct PicaLightingProgram {\n    uvec4 control;\n    uvec4 lights[8];\n    vec4 luts[7];\n};\n" \
    "struct PicaProcTexProgram { uvec4 registers[2]; uvec4 lut[224]; };\n" \
    "layout(set=0,binding=4,std140) uniform PicaFragmentUniforms {\n" \
    "    vec4 tev_constants[6];\n    vec4 combiner_buffer_color;\n    int alpha_reference;\n" \
    "    float depth_scale;\n    float depth_offset;\n    int w_buffering;\n    vec4 fog_color;\n" \
    "    vec4 fog_lut[64];\n    vec4 texture_lod_bias;\n    vec4 lighting_specular0[8];\n" \
    "    vec4 lighting_specular1[8];\n    vec4 lighting_diffuse[8];\n    vec4 lighting_ambient[8];\n" \
    "    vec4 lighting_position[8];\n    vec4 lighting_spot_direction[8];\n    vec4 lighting_attenuation[8];\n" \
    "    vec4 lighting_global_ambient;\n    int shadow_texture_bias;\n    int shadow_orthographic;\n" \
    "    float shadow_bias_constant;\n    float shadow_bias_linear;\n    PicaTevProgram tev_program;\n" \
    "    PicaLightingProgram lighting_program;\n    uvec4 fragment_control;\n" \
    "    PicaProcTexProgram proctex_program;\n} fragment_uniforms;\n"

const char kPlainFragmentSource[] =
    "#version 450\n"
    "layout(location=0) in vec4 pica_primary_color;\n"
    "layout(location=1) in vec2 pica_texcoord0;\n" DK3RENDER_FRAGMENT_BLOCK
    "layout(location=0) out vec4 pica_color;\n"
    "void main() {\n"
    "    pica_color = pica_primary_color * fragment_uniforms.tev_constants[0];\n"
    "}\n";

const char kTexturedFragmentSource[] =
    "#version 450\n"
    "layout(location=0) in vec4 pica_primary_color;\n"
    "layout(location=1) in vec2 pica_texcoord0;\n"
    "layout(set=0,binding=1) uniform sampler2D pica_texture0;\n" DK3RENDER_FRAGMENT_BLOCK
    "layout(location=0) out vec4 pica_color;\n"
    "void main() {\n"
    "    pica_color = texture(pica_texture0, pica_texcoord0) * pica_primary_color * "
    "fragment_uniforms.tev_constants[0];\n"
    "}\n";

constexpr uint32_t kTargetWidth = 240U;
constexpr uint32_t kTargetHeight = 400U;
constexpr uint32_t kColorAddress = 0x18000000U;
constexpr uint32_t kDepthAddress = 0x18200000U;
constexpr uint32_t kDisplayAddress = 0x1F000000U;
constexpr uint64_t kNamespace = 1U;

constexpr size_t kVertexUniformBytes = 1616U; // b, flip_viewport, i[4], f[96]
constexpr size_t kVertexFloatsOffset = 80U;
constexpr size_t kFragmentUniformBytes = 6112U;

struct Vertex {
    float Position[4];
    float Color[4];
};

// A unit quad as two triangles; `shade` varies the corner colours.
std::array<Vertex, 6> Quad(float shade, float z = -0.5F) {
    const float corners[4][2] = {{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}};
    const uint8_t order[6] = {0, 1, 2, 0, 2, 3};
    std::array<Vertex, 6> quad{};
    for (size_t i = 0; i < 6; ++i) {
        const auto& corner = corners[order[i]];
        quad[i] = {{corner[0], corner[1], z, 1.0F},
                   {0.5F + 0.5F * shade, 0.75F + 0.25F * corner[0] * shade, 0.75F + 0.25F * corner[1] * shade, 1.0F}};
    }
    return quad;
}

// A 32x32 RGBA8 texture in the PICA's layout; only its content matters here.
std::vector<uint8_t> MakeTexture(uint32_t seed) {
    std::vector<uint8_t> bytes(32U * 32U * 4U);
    uint32_t state = seed * 2654435761U + 12345U;
    for (size_t i = 0; i < bytes.size(); i += 4U) {
        state = state * 1664525U + 1013904223U;
        bytes[i] = 0xFFU; // PICA RGBA8 is stored A, B, G, R
        bytes[i + 1U] = static_cast<uint8_t>(0x40U + ((state >> 8U) & 0xBFU));
        bytes[i + 2U] = static_cast<uint8_t>(0x40U + ((state >> 16U) & 0xBFU));
        bytes[i + 3U] = static_cast<uint8_t>(0x40U + ((state >> 24U) & 0xBFU));
    }
    return bytes;
}

uint64_t Fnv(const uint8_t* bytes, size_t size) {
    uint64_t value = 1469598103934665603ULL;
    for (size_t i = 0; i < size; ++i) value = (value ^ bytes[i]) * 1099511628211ULL;
    return value;
}

} // namespace

namespace Fast {
// The window layer's hook around the window acquire (timing); none here.
using WindowAcquireHook = void (*)(bool after);
__attribute__((weak)) WindowAcquireHook GetWindowAcquireHook() {
    return nullptr;
}
} // namespace Fast

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    std::remove("sdmc:/switch/sm3dl/logs/dk3render.txt");
    Line("dk3render: the port's deko3d renderer with synthetic draws");
    Fast::GfxRenderingAPIDeko3d api;
    api.Init();

    // 200 frames; sdmc:/switch/sm3dl/config/dk3render_frames holds another count
    // (a soak: the heap figure at the end shows what the run kept).
    uint32_t kFrames = 200U;
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/config/dk3render_frames", "rb")) {
        unsigned long count = 0;
        if (std::fscanf(file, "%lu", &count) == 1 && count >= 16U && count <= 1000000U) {
            kFrames = static_cast<uint32_t>(count);
        }
        std::fclose(file);
    }
    constexpr uint32_t kColumns = 10U;
    constexpr uint32_t kRows = 20U;
    constexpr uint32_t kQuads = kColumns * kRows;
    // sdmc:/switch/sm3dl/config/dk3render_toggle holds K: every K frames the
    // early submit is turned to the opposite of its configured state, the way
    // the comparison cycle and the settings menu turn it while the game runs.
    uint32_t toggleEvery = 0U;
    if (FILE* file = std::fopen("sdmc:/switch/sm3dl/config/dk3render_toggle", "rb")) {
        unsigned long count = 0;
        if (std::fscanf(file, "%lu", &count) == 1 && count >= 1U && count <= 100000U) {
            toggleEvery = static_cast<uint32_t>(count);
        }
        std::fclose(file);
    }
    uint32_t toggles = 0U;
    // sdmc:/switch/sm3dl/config/dk3render_depth (any content): the depth buffer
    // is cleared every frame, the cells are drawn with the depth test Less at
    // two depths (the nearer cells first in every second column pair, so the
    // test decides pictures the drawing order would not), opaque cells write
    // depth. With dk3render_prepass (any content) as well, a depth-only copy
    // of every opaque cell is drawn before the frame's draws, as
    // config/depth_prepass does in the game (PicaDrawView::DepthOnly: the
    // embedded stage without outputs, depth pushed back by the bias). The
    // pictures must be the same with and without the copies.
    const auto exists = [](const char* path) {
        if (FILE* file = std::fopen(path, "rb")) {
            std::fclose(file);
            return true;
        }
        return false;
    };
    const bool depthMode = exists("sdmc:/switch/sm3dl/config/dk3render_depth");
    const bool prepass = depthMode && exists("sdmc:/switch/sm3dl/config/dk3render_prepass");
    Line("depth test %s, depth-only copies %s", depthMode ? "on" : "off", prepass ? "on" : "off");
    uint32_t rejectedFills = 0U;
    const std::array<Vertex, 6> quads[2] = {Quad(0.0F, depthMode ? -0.3F : -0.5F),
                                            Quad(1.0F, depthMode ? -0.7F : -0.5F)};
    const std::array<uint8_t, 6> indices8 = {0, 1, 2, 3, 4, 5};
    std::vector<std::vector<uint8_t>> textures;
    for (uint32_t i = 0; i < 8U + kFrames / 16U + 1U; ++i) textures.push_back(MakeTexture(i));

    const Fast::Renderer3ds::PicaVertexAttributeView attributes[2] = {
        {0, 0, Fast::Renderer3ds::PicaVertexFormat::Float, 4, 0},
        {1, 0, Fast::Renderer3ds::PicaVertexFormat::Float, 4, 16},
    };
    std::vector<uint8_t> window(1280U * 720U * 3U);
    uint64_t submission = 1U;
    uint64_t completion = 1U;
    uint32_t rejectedDraws = 0U, hashes = 0U;
    struct mallinfo before = mallinfo();

    for (uint32_t frame = 0; frame < kFrames && appletMainLoop(); ++frame) {
        // The heap is compared from frame 64 on: by then the slabs, stream
        // blocks and caches of a frame exist.
        if (frame == 64U) before = mallinfo();
        if (toggleEvery != 0U && frame != 0U && frame % toggleEvery == 0U) {
            Fast::PicaAbCycle::gState.Bits.fetch_xor(Fast::PicaAbCycle::kEarlySubmit, std::memory_order_relaxed);
            ++toggles;
        }
        api.StartFrame();
        if (depthMode) {
            Fast::Renderer3ds::PicaMemoryFillView fill;
            fill.RenderTargetNamespace = kNamespace;
            fill.StartPhysicalAddress = kDepthAddress;
            fill.EndPhysicalAddress = kDepthAddress + kTargetWidth * kTargetHeight * 4U;
            fill.Value = 0x00FFFFFFU; // depth 1, stencil 0
            fill.Control = 0x0201U;   // 32-bit elements, fill requested
            std::string error;
            if (!api.SubmitPicaMemoryFill(fill, &error) && rejectedFills++ < 3U) {
                Line("depth fill of frame %u rejected: %s", frame, error.c_str());
            }
        }
        const auto submitDraw = [&](uint32_t draw, bool depthOnly) {
            std::array<uint8_t, kVertexUniformBytes> vertexUniforms{};
            std::array<uint8_t, kFragmentUniformBytes> fragmentUniforms{};
            float f0[4], f1[4], tint[4];
            const bool background = draw == 0U;
            const uint32_t quad = draw - 1U;
            if (background) {
                f0[0] = 1.0F; f0[1] = 1.0F; f0[2] = 0.0F; f0[3] = 0.0F;
                f1[0] = 0.1F; f1[1] = 0.2F + 0.002F * static_cast<float>(frame % 100U); f1[2] = 0.3F; f1[3] = 1.0F;
            } else {
                const uint32_t column = quad % kColumns;
                const uint32_t row = quad / kColumns;
                // Cells overlap their neighbours a little and drift with the frame.
                f0[0] = 1.4F / kColumns;
                f0[1] = 1.4F / kRows;
                f0[2] = -1.0F + (2.0F * column + 1.0F) / kColumns + 0.01F * static_cast<float>((frame + quad) % 7U);
                f0[3] = -1.0F + (2.0F * row + 1.0F) / kRows;
                f1[0] = 0.3F + 0.07F * static_cast<float>(quad % 10U);
                f1[1] = 0.3F + 0.035F * static_cast<float>((quad * 7U + frame) % 20U);
                f1[2] = 0.9F - 0.04F * static_cast<float>(quad % 17U);
                f1[3] = (quad % 5U) == 4U ? 0.5F : 1.0F;
            }
            tint[0] = 1.0F; tint[1] = background ? 1.0F : 0.5F + 0.5F * static_cast<float>(quad % 2U);
            tint[2] = 1.0F; tint[3] = 1.0F;
            std::memcpy(vertexUniforms.data() + kVertexFloatsOffset, f0, sizeof(f0));
            std::memcpy(vertexUniforms.data() + kVertexFloatsOffset + 16U, f1, sizeof(f1));
            std::memcpy(fragmentUniforms.data(), tint, sizeof(tint));

            const bool textured = !background && (quad % 3U) == 0U;
            const bool blended = !background && (quad % 5U) == 4U;
            const bool cached = !background && (quad % 2U) == 0U;
            const bool indexed = !background && (quad % 4U) == 1U;
            const auto& vertices = quads[background ? 0U : quad % 2U];
            const Fast::Renderer3ds::PicaVertexBindingView binding = {
                0, sizeof(Vertex), false,
                std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(vertices.data()), sizeof(vertices))};
            Fast::Renderer3ds::PicaTextureView texture;
            if (textured) {
                // Eight textures in use at a time; one of them is replaced every 16 frames.
                const size_t which = (quad / 3U) % 8U + frame / 16U;
                texture.Slot = 0;
                texture.Width = 32;
                texture.Height = 32;
                texture.NativeFormat = 0; // RGBA8
                texture.MinLinear = (quad % 2U) != 0U;
                texture.MagLinear = texture.MinLinear;
                texture.PhysicalAddress = 0x14000000U + static_cast<uint32_t>(which) * 0x1000U;
                texture.NativeBytes = textures[which % textures.size()];
            }

            Fast::Renderer3ds::PicaDrawView view;
            view.SubmissionId = submission++;
            view.RenderTargetNamespace = kNamespace;
            view.VertexShaderSource = kVertexSource;
            view.FragmentShaderSource = textured ? kTexturedFragmentSource : kPlainFragmentSource;
            view.VertexUniformBytes = vertexUniforms;
            view.FragmentUniformBytes = fragmentUniforms;
            view.VertexBindings = std::span<const Fast::Renderer3ds::PicaVertexBindingView>(&binding, 1);
            view.VertexAttributes = attributes;
            view.GeometryIdentity = cached ? 0x1000U + quad % 2U + (indexed ? 2U : 0U) : 0U;
            view.GeometryContentVersion = 1U;
            view.GeometryIdentityAvailable = cached;
            if (indexed) {
                view.IndexBytes = indices8;
                view.Indexed = true;
            }
            view.VertexCount = 6U;
            if (textured) view.Textures = std::span<const Fast::Renderer3ds::PicaTextureView>(&texture, 1);
            view.ViewportWidth = static_cast<float>(kTargetWidth);
            view.ViewportHeight = static_cast<float>(kTargetHeight);
            view.DepthRange = -1.0F;
            view.FramebufferWidth = kTargetWidth;
            view.FramebufferHeight = kTargetHeight;
            view.FramebufferColorPhysicalAddress = kColorAddress;
            view.FramebufferDepthPhysicalAddress = kDepthAddress;
            view.FramebufferColorFormat = 0; // RGBA8
            view.FramebufferDepthFormat = 3; // D24S8
            view.ColorWriteMask = 0xFU;
            view.Blend.Enabled = blended;
            if (depthMode && !background) {
                view.DepthTestEnabled = true;
                view.DepthCompare = Fast::Renderer3ds::PicaCompareFunction::Less;
                view.DepthWriteEnabled = !blended;
            }
            view.DepthOnly = depthOnly;
            if (blended) {
                view.Blend.SourceRgb = Fast::Renderer3ds::NativeBlendFactor::SourceAlpha;
                view.Blend.DestRgb = Fast::Renderer3ds::NativeBlendFactor::OneMinusSourceAlpha;
                view.Blend.SourceAlpha = Fast::Renderer3ds::NativeBlendFactor::One;
                view.Blend.DestAlpha = Fast::Renderer3ds::NativeBlendFactor::Zero;
            }
            std::string error;
            if (!api.SubmitPicaDraw(view, &error)) {
                if (rejectedDraws++ < 5U) Line("draw %u of frame %u rejected: %s", draw, frame, error.c_str());
            }
        };
        if (prepass) {
            for (uint32_t draw = 1; draw <= kQuads; ++draw) {
                if (((draw - 1U) % 5U) != 4U) submitDraw(draw, true); // the opaque cells
            }
        }
        for (uint32_t draw = 0; draw <= kQuads; ++draw) submitDraw(draw, false);
        Fast::Renderer3ds::PicaDisplayTransferView transfer;
        transfer.CompletionId = completion++;
        transfer.RenderTargetNamespace = kNamespace;
        transfer.InputPhysicalAddress = kColorAddress;
        transfer.OutputPhysicalAddress = kDisplayAddress;
        transfer.InputWidth = kTargetWidth;
        transfer.InputHeight = kTargetHeight;
        transfer.OutputWidth = kTargetWidth;
        transfer.OutputHeight = kTargetHeight;
        transfer.Present = true;
        transfer.AfterDrawSubmissionId = submission - 1U;
        std::string error;
        if (!api.SubmitPicaDisplayTransfer(transfer, &error) && frame < 3U) {
            Line("transfer of frame %u rejected: %s", frame, error.c_str());
        }
        if (frame % 8U == 5U) {
            // The window picture of this frame (its top-left 1280x720).
            if (api.ReadFramebufferRgb8ToCPU(1280U, 720U, window.data())) {
                size_t lit = 0;
                for (size_t i = 0; i < window.size(); i += 3U * 997U) lit += window[i] > 16U ? 1U : 0U;
                Line("hash frame %3u %016llx (samples over black: %zu)", frame,
                     static_cast<unsigned long long>(Fnv(window.data(), window.size())), lit);
                ++hashes;
                if (frame == 5U) {
                    // One picture to look at: sdmc:/switch/sm3dl/logs/dk3render.ppm, 640x360.
                    if (FILE* image = std::fopen("sdmc:/switch/sm3dl/logs/dk3render.ppm", "wb")) {
                        std::fprintf(image, "P6\n640 360\n255\n");
                        for (uint32_t y = 0; y < 720U; y += 2U) {
                            for (uint32_t x = 0; x < 1280U; x += 2U) {
                                std::fwrite(window.data() + (static_cast<size_t>(y) * 1280U + x) * 3U, 1, 3, image);
                            }
                        }
                        std::fclose(image);
                    }
                }
            } else {
                Line("frame %u: no window picture", frame);
            }
        }
        api.EndFrame(); // the interpreter's order: EndFrame, the pacer's wait, FinishRender
        api.FinishRender();
    }
    const struct mallinfo after = mallinfo();
    if (toggleEvery != 0U) Line("early submit turned %u times (every %u frames)", toggles, toggleEvery);
    Line("frames %u, hashes %u, rejected draws %u, heap since frame 64 %+ld bytes", kFrames, hashes, rejectedDraws,
         static_cast<long>(after.uordblks) - static_cast<long>(before.uordblks));
    Line("%s", Fast::Deko3dPerfReport(kFrames).c_str());
    api.Shutdown();
    Line("done");
    return 0;
}
