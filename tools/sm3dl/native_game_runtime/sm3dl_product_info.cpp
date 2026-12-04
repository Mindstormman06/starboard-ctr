#include "sm3dl_product_info.h"
#include "sm3dl_product_build.h"

#include "fast/sm3dl/graphics_settings.h"
#include "fast/sm3dl/graphics_settings_persistence.h"
#include <nlohmann/json.hpp>
#include <ostream>
#if defined(SM3DL_REQUIRE_WHOLE_AOT_PLUGIN_V2)
#include "sm3dl_native_direct_aot.h"
#endif

void WriteSm3dlProductInfo(std::ostream& output) {
    using namespace Fast::Sm3dl;
    // A new installation starts from the Enhanced preset with the title's grass
    // source texture rules, which no preset owns. Existing installations
    // retain their config.
    auto graphics = GraphicsSettingsService::Preset(GraphicsPreset::Enhanced);
    const auto defaults = nlohmann::json::parse(
#include "sm3dl_product_graphics.inc"
    );
    auto document = SerializeGraphicsSettings(graphics);
    document.merge_patch(defaults);
    document["GrassSavedPreset"] = document["Grass"];
    graphics = DeserializeGraphicsSettings(document, graphics).Value;
    graphics.OutputWidth = 1280;
    graphics.OutputHeight = 720;
    const nlohmann::json info = {
        {"format", "sm3dl_product_info_v1"},
        {"runtime", "sm3dl_native_game"},
        {"source_commit", kSm3dlSourceCommit},
        {"whole_aot_plugin_abi", kSm3dlProductPlugin ? 2 : 0},
#if defined(SM3DL_REQUIRE_WHOLE_AOT_PLUGIN_V2)
        {"private_title_loaded", Sm3dlNativeGame::Sm3dlWholeAotPluginV2Available()},
#else
        {"private_title_loaded", false},
#endif
        {"capabilities", {{"nri", kSm3dlProductNri},
                          {"experimental_global_illumination", kSm3dlProductExperimentalGi},
                          {"developer_tools", kSm3dlProductDeveloperTools},
#ifdef SM3DL_NATIVE_A32_WINDOW_AVAILABLE
                          {"f1", true}, {"topscreen", true}}},
#else
                          {"f1", false}, {"topscreen", false}}},
#endif
        {"default_config", {{"Graphics", SerializeGraphicsSettings(graphics)}}},
        {"default_ui_profile", "topscreen"},
    };
    output << info.dump(2) << '\n';
}
