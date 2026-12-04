#include "fast/sm3dl/builtin_pass_shaders.h"
#include "fast/sm3dl/brixelizer_gi_prepare_shader.h"
#include "fast/sm3dl/contact_shadows.h"
#include "fast/sm3dl/diffuse_gi_adapter.h"
#include "fast/sm3dl/grass_shader_sources.h"
#include "fast/sm3dl/hiz_depth_pyramid.h"
#include "fast/sm3dl/hiz_reflection.h"
#include "fast/sm3dl/linear_scene_color.h"
#include "fast/sm3dl/motion_vectors.h"
#include "fast/sm3dl/normal_space_shader.h"
#include "fast/sm3dl/pica_display_transfer.h"
#include "fast/sm3dl/pica_directional_shadow_caster.h"
#include "fast/sm3dl/pica_scanout_effects.h"
#include "fast/sm3dl/reflection_ibl.h"
#include "fast/sm3dl/scene_composite.h"
#include "fast/sm3dl/smaa_1x.h"
#include "fast/sm3dl/temporal_aa.h"
#include "fast/sm3dl/upscaler_guides.h"
#include "fast/sm3dl/upscaler_orientation.h"
#include "fast/sm3dl/native_ui_overlay.h"
#include "fast/renderer/diffuse_gi_pass_shader.h"
#include "fast/renderer/gtao_shader.h"
#include "fast/renderer3ds/pica_surface_lighting_shader.h"
#include "fast/renderer3ds/pica_texture_copy_derive_gpu.h"

namespace Fast::Sm3dl {
std::vector<BuiltinPassShader> BuildBuiltinPassShaders() {
    using enum Renderer::SpirvStage;
    std::vector<BuiltinPassShader> shaders{
        {"multiscale_gtao.comp", Compute, Renderer::BuildMultiscaleGtaoShader(), {}},
        {"multiscale_gtao_resolve.comp", Compute, Renderer::BuildMultiscaleGtaoResolveShader(), {}},
        {"sm3dl_pica_display_transfer.comp", Compute, BuildPicaDisplayTransferComputeShader(), {}},
        {"sm3dl_hiz_reduce.comp", Compute, BuildHiZReductionComputeShader(), {}},
        {"sm3dl_hiz_reflection.comp", Compute, BuildHiZReflectionComputeShader(), {}},
        {"sm3dl_hiz_reflection_filter.comp", Compute, BuildHiZReflectionBilateralFilterShader(), {}},
        {"sm3dl_reflection_environment.comp", Compute, BuildReflectionEnvironmentComputeShader(), {}},
        {"sm3dl_reflection_brdf.comp", Compute, BuildReflectionBrdfComputeShader(), {}},
        {"sm3dl_reflection_material_resolve.comp", Compute, BuildReflectionMaterialResolveComputeShader(), {}},
        {"sm3dl_linear_scene_color.comp", Compute, BuildLinearSceneColorComputeShader(), {}},
        {"sm3dl_motion_vectors.comp", Compute, BuildCameraMotionComputeShader(), {}},
        {"sm3dl_temporal_aa.comp", Compute, BuildTemporalAaComputeShader(), {}},
        {"sm3dl_upscaler_guides.comp", Compute, BuildUpscalerGuideResampleShader(), {}},
        {"sm3dl_upscaler_upright_inputs.comp", Compute, BuildUpscalerUprightInputShader(), {}},
        {"sm3dl_upscaler_upright_output.comp", Compute, BuildUpscalerUprightOutputShader(), {}},
        {"sm3dl_native_ui_overlay.comp", Compute, BuildNativeUiOverlayShader(), {}},
        {"sm3dl_scene_composite.comp", Compute, BuildSceneCompositeComputeShader(), {}},
        {"sm3dl_smaa_edges.comp", Compute, BuildSmaa1xComputeShader(Smaa1xStage::EdgeDetection), {}},
        {"sm3dl_smaa_blend_weights.comp", Compute, BuildSmaa1xComputeShader(Smaa1xStage::BlendWeightCalculation), {}},
        {"sm3dl_smaa_neighborhood.comp", Compute, BuildSmaa1xComputeShader(Smaa1xStage::NeighborhoodBlending), {}},
        {"sm3dl_nri_pica_scanout.vert", Vertex, BuildPicaScanoutVertexShader(), {}},
        {"sm3dl_nri_pica_scanout.frag", Fragment, BuildPicaScanoutFragmentShader(true, 0), {}},
        {"interactive_grass.vert", Vertex, BuildGrassVertexShader(), {}},
        {"interactive_grass_canonical.frag", Fragment, BuildGrassFragmentShader(), {{"GRASS_AUXILIARY_OUTPUTS", "0"}}},
        {"interactive_grass_instrumented.frag", Fragment, BuildGrassFragmentShader(), {{"GRASS_AUXILIARY_OUTPUTS", "1"}}},
        {"interactive_grass_canonical_raster_depth.frag", Fragment, BuildGrassFragmentShader(true), {{"GRASS_AUXILIARY_OUTPUTS", "0"}}},
        {"interactive_grass_instrumented_raster_depth.frag", Fragment, BuildGrassFragmentShader(true), {{"GRASS_AUXILIARY_OUTPUTS", "1"}}},
        {"grass_instance_compactor.comp", Compute, BuildGrassCompactionComputeShader(), {}},
        {"grass_shadow_grid.comp", Compute, BuildGrassShadowGridComputeShader(), {}},
        {"pica_surface_lighting_native.frag", Fragment, Renderer3ds::BuildPicaSurfaceLightingFragmentShader(false), {}},
        {"pica_surface_lighting.frag", Fragment, Renderer3ds::BuildPicaSurfaceLightingFragmentShader(true), {}},
        {"pica_surface_lighting_native_coefficients.frag", Fragment, Renderer3ds::BuildPicaSurfaceLightingFragmentShader(false, true), {}},
        {"pica_surface_lighting_coefficients.frag", Fragment, Renderer3ds::BuildPicaSurfaceLightingFragmentShader(true, true), {}},
        {"normal_space.comp", Compute, kNormalSpaceComputeShader, {}},
        {"sm3dl_nri_directional_shadow.frag", Fragment, kPicaDirectionalShadowFragmentShader, {}},
        {"sm3dl_nri_pica_scanout_physical.frag", Fragment,
         BuildPicaScanoutFragmentShader(true, std::nullopt, PicaScanoutOrientation::PhysicalScreen), {}},
        {"sm3dl_nri_pica_scanout_surface.frag", Fragment,
         BuildPicaScanoutFragmentShader(true, std::nullopt, PicaScanoutOrientation::Surface), {}},
        {"sm3dl_pica_texture_copy_derive.comp", Compute, std::string(Renderer3ds::PicaTextureCopyDeriveComputeSource), {}},
        {"brixelizer_gi_prepare.comp", Compute, std::string(kBrixelizerGiPrepareShader), {}},
    };
    // Diffuse screen-space GI runtime pass (title-neutral renderer kernels,
    // docs/SM3DL_SCREEN_SPACE_GI.md "M5"), after every earlier module.
    for (auto& kernel : Renderer::DiffuseGi::BuildDiffuseGiPassKernels())
        shaders.push_back({kernel.Name, Compute, std::move(kernel.Source), {}});
    // Its SM3DL adapter kernel (pass inputs from the renderer's guides).
    shaders.push_back({"sm3dl_diffuse_gi_inputs.comp", Compute, BuildDiffuseGiAdapterShader(), {}});
    // Contact shadows, one kernel per length (Godot's READ_COUNT).
    constexpr const char* kContactShadowNames[kContactShadowLengthCount] = {
        "sm3dl_contact_shadows_0.comp", "sm3dl_contact_shadows_1.comp", "sm3dl_contact_shadows_2.comp"};
    for (uint32_t length = 0; length < kContactShadowLengthCount; ++length)
        shaders.push_back({kContactShadowNames[length], Compute, ContactShadowComputeShader(length), {}});
    return shaders;
}
}
