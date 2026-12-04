#include "fast/sm3dl/graphics_settings_persistence.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {

Fast::Sm3dl::GraphicsSettings CompleteSettings() {
    using namespace Fast::Sm3dl;
    auto settings =
        GraphicsSettingsService::Preset(GraphicsPreset::Custom);
    settings.Window = WindowMode::ExclusiveFullscreen;
    settings.DisplayIndex = 2U;
    settings.OutputWidth = 2560U;
    settings.OutputHeight = 1440U;
    settings.RefreshRate = 144U;
    settings.InternalResolutionScale = 1.35F;
    settings.AntiAliasing = AntiAliasingMode::Upscaler;
    settings.Upscaler = UpscalerProvider::Fsr;
    settings.UpscalerMode = UpscalerQuality::Balanced;
    settings.UpscalerSharpness = 0.42F;
    settings.TaaHistoryWeight = 0.87F;
    settings.TaaClampExpansion = 0.12F;
    settings.TaaSharpness = 0.28F;
    settings.FrameRate = FrameRateMode::Interpolated3x;
    settings.VSync = false;
    settings.FovMultiplier = 1.32F;
    settings.TexturePacks.Azahar.DumpTextures = true;
    settings.TexturePacks.Azahar.LoadCustomTextures = true;
    settings.TexturePacks.Azahar.LoadDirectory =
        "D:/texture-packs/sm3dl";
    settings.TexturePacks.Azahar.DumpDirectory =
        "E:/texture-dumps/sm3dl";
    settings.Effects.SurfaceLighting = SurfaceLightingMode::PerPixelPbr;

    auto& grass = settings.Grass;
    grass.Quality = GrassQuality::Custom;
    grass.MaxInstancesPerRoom = 123456U;
    grass.DrawDistance = 1750.0F;
    grass.LodReferenceDistance = 1000.0F;
    grass.SegmentLodStartDistance = 125.0F;
    grass.SegmentLodEndDistance = 675.0F;
    grass.DrawFadeFraction = 0.23F;
    grass.DensityFadeFraction = 0.31F;
    grass.TuftTransitionFraction = 0.42F;
    grass.FarTuftDensity = 2.4F;
    grass.FarTuftSpread = 1.8F;
    grass.SegmentLodSoftness = 0.7F;
    grass.Appearance.RootColor = {0.08F, 0.16F, 0.24F};
    grass.Appearance.TipColor = {0.42F, 0.64F, 0.31F};
    grass.Appearance.HeightScale = 1.35F;
    grass.Generation.InstancesPerSquareMeter = 4096.0F;
    grass.Appearance.BladeCurvature = 1.7F;
    grass.Appearance.BladeDroop = 0.75F;
    grass.Appearance.ShapeVariation = 0.9F;
    grass.Appearance.BladeTwistDegrees = 160.0F;
    grass.Appearance.BladeSegments = 7U;
    grass.Appearance.ToonRimEnabled = false;
    grass.Appearance.ToonRimFadeStart = 350.0F;
    grass.Appearance.ToonRimFadeEnd = 1400.0F;
    grass.WindDirectionDegrees = 271.0F;
    grass.WindStrength = 0.73F;
    grass.WindSpeed = 2.3F;
    grass.WindSpatialScale = 1.7F;
    grass.WindGustStrength = 0.8F;
    grass.WindGustFrequency = 0.45F;
    grass.WindTurbulence = 0.51F;
    grass.WindRandomness = 0.67F;
    grass.CollisionPush = 1.3F;
    grass.CollisionVelocityResponse = 0.82F;
    grass.ColliderRadiusMultiplier = 1.2F;
    grass.ColliderHeightMultiplier = 1.4F;
    grass.RecoverySeconds = 1.7F;
    grass.InteractionDamping = 1.1F;
    grass.MaximumBend = 0.92F;
    grass.InteractionFieldRadius = 820.0F;
    grass.InteractionFieldResolution = 256U;
    grass.InteractionVerticalMargin = 18.0F;
    grass.Generation.InstancesPerSquareMeter = 11.0F;
    grass.Generation.MinimumSpacing = 6.0F;
    grass.Generation.Seed = 42U;
    grass.Generation.IndividualRandomness = 0.72F;
    grass.Generation.ClusterStrength = 0.54F;
    grass.Generation.ClusterScale = 310.0F;
    grass.Generation.ClusterCoverage = 0.43F;
    grass.Generation.BladeHeightMin = 16.0F;
    grass.Generation.BladeHeightMax = 48.0F;
    grass.Generation.BladeWidthMin = 2.0F;
    grass.Generation.BladeWidthMax = 5.0F;
    GrassPlacementRule grassRule;
    grassRule.RuleId = 7U;
    grassRule.Target.AssetName = "field/grass_mask";
    grassRule.Target.Rgba8Hash = 0xFEDCBA9876543210ULL;
    grassRule.Target.Width = 64U;
    grassRule.Target.Height = 32U;
    grassRule.Target.MapperSlotMask = 0x03U;
    grassRule.Channel = GrassSampleChannel::Green;
    grassRule.Wrap = GrassWrapOverride::Mirror;
    grassRule.Invert = true;
    grassRule.InputBlack = 0.21F;
    grassRule.InputWhite = 0.84F;
    grassRule.ResponseExponent = 1.4F;
    grassRule.OutputBlack = 0.08F;
    grassRule.OutputWhite = 0.93F;
    grassRule.MaximumSlopeDegrees = 37.0F;
    grassRule.NormalOffset = 0.7F;
    grassRule.ActiveRects = {{0.1F, 0.2F, 0.5F, 0.6F}, {0.7F, 0.0F, 1.0F, 0.25F}};
    grass.Rules.push_back(grassRule);
    GrassPlacementRule secondGrassRule = grassRule;
    secondGrassRule.ActiveRects.clear();
    secondGrassRule.RuleId = 8U;
    secondGrassRule.Target.AssetName = "field/flowers_mask";
    secondGrassRule.Target.Rgba8Hash = 0x1020304050607080ULL;
    secondGrassRule.Target.Width = 128U;
    secondGrassRule.Target.Height = 64U;
    secondGrassRule.Target.MapperSlotMask = 0x04U;
    secondGrassRule.Channel = GrassSampleChannel::Alpha;
    secondGrassRule.Invert = false;
    secondGrassRule.InputBlack = 0.55F;
    secondGrassRule.InputWhite = 1.0F;
    grass.Rules.push_back(secondGrassRule);
    settings.GrassSavedPreset = grass;
    settings.GrassSavedPreset.DrawDistance = 930.0F;
    settings.GrassSavedPreset.WindStrength = 0.27F;

    auto& effects = settings.Effects;
    effects.DirectionalShadows.Mode =
        DirectionalShadowMode::VirtualShadowMaps;
    effects.DirectionalShadows.Resolution = 2048U;
    effects.DirectionalShadows.MaximumDistance = 3200.0F;
    effects.DirectionalShadows.DepthBiasConstant = 1.5F;
    effects.DirectionalShadows.DepthBiasSlope = 2.25F;
    effects.DirectionalShadows.Strength = 3.25F;
    effects.DirectionalShadows.PcfRadius = 2U;
    effects.DirectionalShadows.NormalBias = 2.5F;
    effects.DirectionalShadows.ContactShadows = {true, 2U, 0.02F, 0.75F, 0.5F, false};
    effects.PointShadows.Mode = PointShadowMode::CubeMaps;
    effects.PointShadows.Resolution = 1024U;
    effects.PointShadows.MaxLights = 6U;
    effects.PointShadows.Range = 0.75F;
    effects.PointShadows.Strength = 0.5F;
    effects.GlobalIllumination.Mode = GlobalIlluminationMode::BrixelizerGi;
    effects.GlobalIllumination.Resolution = GlobalIlluminationResolution::Quarter;
    effects.GlobalIllumination.DiffuseIntensity = 1.75F;
    effects.AmbientOcclusion = AmbientOcclusionMode::Gtao;
    effects.AoQuality = 1U;
    effects.AoRadius = 4.25F;
    effects.AoDetailRadius = 1.25F;
    effects.AoStrength = 1.35F;
    effects.AoShadowPower = 2.1F;
    effects.AoShadowClamp = 0.91F;
    effects.AoFadeOutFrom = 75.0F;
    effects.AoFadeOutTo = 1400.0F;
    effects.AoSharpness = 0.77F;
    effects.AoDetailStrength = 0.68F;
    effects.Reflections = ReflectionMode::FidelityFxSssr;
    effects.ReflectionStrength = 0.88F;
    effects.ReflectionMaxDistance = 2800.0F;
    effects.ReflectionThickness = 4.2F;
    effects.ReflectionEdgeFade = 0.14F;
    effects.ReflectionMaxSteps = 56U;
    effects.ReflectionRoughnessBias = -0.08F;
    effects.ReflectionDebugView = 3U;
    ReflectionMaterialRule reflectionRule;
    reflectionRule.RuleId = 9U;
    reflectionRule.Target.ContentHash =
        0xBE15AFF93DFDCD88ULL;
    reflectionRule.Target.Width = 128U;
    reflectionRule.Target.Height = 64U;
    reflectionRule.Target.MapperSlotMask = 0x05U;
    reflectionRule.Profile = ReflectionMaterialProfile::Custom;
    reflectionRule.Reflectivity = 0.58F;
    reflectionRule.Roughness = 0.32F;
    effects.ReflectionMaterials.push_back(reflectionRule);
    effects.Toon = ToonMode::PicaMaterial;
    effects.ToonStyle.LightBands = 5U;
    effects.ToonStyle.CustomLightBands = true;
    effects.ToonStyle.LightBandLevels =
        {0.05F, 0.2F, 0.45F, 0.72F, 1.0F, 1.0F};
    effects.ToonStyle.LightBandThresholds =
        {0.1F, 0.32F, 0.58F, 0.85F, 1.0F};
    effects.ToonStyle.BandSoftness = 0.19F;
    effects.ToonStyle.Saturation = 1.22F;
    effects.ToonStyle.ShadowTint = {0.31F, 0.42F, 0.57F};
    effects.ToonStyle.ShadowStrength = 0.83F;
    effects.ToonStyle.RimStrength = 0.61F;
    effects.ToonStyle.RimWidth = 4.1F;
    effects.ToonStyle.RimTint = {0.94F, 0.81F, 0.65F};
    effects.ToonStyle.OutlineEnabled = true;
    effects.ToonStyle.OutlineWidth = 2.2F;
    effects.ToonStyle.OutlineSoftness = 0.35F;
    effects.ToonStyle.OutlineDepthSensitivity = 1.7F;
    effects.ToonStyle.OutlineNormalSensitivity = 2.3F;
    effects.ToonStyle.OutlineTint = {0.02F, 0.03F, 0.05F};
    effects.ToonStyle.OutlineOpacity = 0.72F;
    return settings;
}

void DowngradeGrassToVersionNine(nlohmann::json& grass) {
    const auto generation = grass["Generation"];
    auto sources = grass["Sources"];
    for (auto& source : sources) {
        source["Minimum"] = source["InputBlack"];
        source["Maximum"] = source["InputWhite"];
        source["Gamma"] = source["ResponseExponent"];
        source.erase("InputBlack");
        source.erase("InputWhite");
        source.erase("ResponseExponent");
        source.erase("OutputBlack");
        source.erase("OutputWhite");
        for (const auto& [name, value] :
             generation.items()) {
            source[name] = value;
        }
    }
    grass.erase("Generation");
    grass.erase("Sources");
    grass["Rules"] = std::move(sources);
}

void DowngradeGrassDocumentToVersionTen(
    nlohmann::json& document) {
    const auto downgrade = [](nlohmann::json& grass) {
        for (auto& source : grass["Sources"]) {
            source["Minimum"] = source["InputBlack"];
            source["Maximum"] = source["InputWhite"];
            source["Gamma"] = source["ResponseExponent"];
            source.erase("InputBlack");
            source.erase("InputWhite");
            source.erase("ResponseExponent");
            source.erase("OutputBlack");
            source.erase("OutputWhite");
        }
    };
    downgrade(document["Grass"]);
    if (document.contains("GrassSavedPreset")) {
        downgrade(document["GrassSavedPreset"]);
    }
}

void DowngradeGrassDocumentToVersionNine(
    nlohmann::json& document) {
    DowngradeGrassToVersionNine(document["Grass"]);
    if (document.contains("GrassSavedPreset")) {
        DowngradeGrassToVersionNine(
            document["GrassSavedPreset"]);
    }
}

TEST(Sm3dlGraphicsSettingsPersistence, PreservesLegacyCacaoAndExistingGtaoChoices) {
    using namespace Fast::Sm3dl;
    auto document = SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 12;
    auto& ao = document["Effects"]["AO"];
    ao["Mode"] = "CACAO";
    ao["Radius"] = 8.0F;
    ao["Strength"] = 2.0F;
    ao["DetailStrength"] = 0.0F;
    ao["HorizonAngleThreshold"] = 0.12F;
    ao["BlurPassCount"] = 5;
    ao.erase("DetailRadius");
    const auto migrated = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(migrated.NeedsRewrite);
    EXPECT_EQ(migrated.Value.Effects.AmbientOcclusion, AmbientOcclusionMode::Cacao);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.AoRadius, 8.0F);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.AoDetailRadius, 2.0F);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.AoStrength, 2.0F);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.AoDetailStrength, 0.0F);
    auto saved = SerializeGraphicsSettings(migrated.Value);
    EXPECT_EQ(saved["Effects"]["AO"]["Mode"], "CACAO");
    EXPECT_FLOAT_EQ(migrated.Value.Effects.AoHorizonAngleThreshold, 0.12F);
    EXPECT_EQ(migrated.Value.Effects.AoBlurPassCount, 5U);
    saved["Effects"]["AO"]["DetailRadius"] = 1.25F;
    const auto reloaded = DeserializeGraphicsSettings(saved);
    EXPECT_FALSE(reloaded.NeedsRewrite);
    EXPECT_EQ(SerializeGraphicsSettings(reloaded.Value)["Effects"]["AO"], saved["Effects"]["AO"]);
    saved["SchemaVersion"] = 13;
    saved["Effects"]["AO"]["Mode"] = "GTAO";
    const auto gtao = DeserializeGraphicsSettings(saved);
    EXPECT_EQ(gtao.Value.Effects.AmbientOcclusion, AmbientOcclusionMode::Gtao);
    EXPECT_FLOAT_EQ(gtao.Value.Effects.AoDetailRadius, 1.25F);
    ao["Mode"] = "Off";
    EXPECT_EQ(DeserializeGraphicsSettings(document).Value.Effects.AmbientOcclusion, AmbientOcclusionMode::Off);
}

TEST(Sm3dlGraphicsSettingsPersistence, RoundTripsMxaoAndAddsItsDefaultsToOlderFiles) {
    using namespace Fast::Sm3dl;
    auto settings = CompleteSettings();
    settings.Effects.AmbientOcclusion = AmbientOcclusionMode::Mxao;
    settings.Effects.MxaoMethod = MxaoEstimator::SolidAngle;
    settings.Effects.MxaoQuality = 4;
    settings.Effects.MxaoFilter = 2;
    settings.Effects.MxaoTemporal = true;
    settings.Effects.MxaoNormals = MxaoNormalSource::Renderer;
    settings.Effects.MxaoShadingRate = 2;
    settings.Effects.MxaoRadiusGrowsWithDistance = true;
    settings.Effects.MxaoScreenRadius = 4.5F;
    settings.Effects.MxaoOriginalFade = true;
    settings.Effects.MxaoFadeDistance = 0.4F;
    settings.Effects.MxaoDebug = MxaoDebugView::NormalDisagreement;
    const auto saved = SerializeGraphicsSettings(settings);
    EXPECT_EQ(saved["Effects"]["AO"]["Mxao"]["Normals"], "Renderer");
    EXPECT_EQ(saved["Effects"]["AO"]["Mxao"]["ShadingRate"], 2U);
    EXPECT_FALSE(saved["Effects"]["AO"]["Mxao"].contains("Debug"));
    EXPECT_EQ(saved["Effects"]["AO"]["Mode"], "MXAO");
    EXPECT_EQ(saved["Effects"]["AO"]["Mxao"]["Method"], "SolidAngle");
    EXPECT_EQ(saved["Effects"]["AO"]["Mxao"]["Temporal"], true);
    const auto loaded = DeserializeGraphicsSettings(saved);
    EXPECT_FALSE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.Effects.AmbientOcclusion, AmbientOcclusionMode::Mxao);
    EXPECT_EQ(loaded.Value.Effects.MxaoMethod, MxaoEstimator::SolidAngle);
    EXPECT_EQ(loaded.Value.Effects.MxaoQuality, 4U);
    EXPECT_EQ(loaded.Value.Effects.MxaoFilter, 2U);
    EXPECT_TRUE(loaded.Value.Effects.MxaoTemporal);
    EXPECT_EQ(loaded.Value.Effects.MxaoNormals, MxaoNormalSource::Renderer);
    EXPECT_EQ(loaded.Value.Effects.MxaoShadingRate, 2U);
    EXPECT_TRUE(loaded.Value.Effects.MxaoRadiusGrowsWithDistance);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.MxaoScreenRadius, 4.5F);
    EXPECT_TRUE(loaded.Value.Effects.MxaoOriginalFade);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.MxaoFadeDistance, 0.4F);
    // Debug views are not saved.
    EXPECT_EQ(loaded.Value.Effects.MxaoDebug, MxaoDebugView::Off);
    // Files written before the original's remaining options get the defaults
    // (face normals) and are rewritten.
    // Face normals round-trip under their own name.
    auto geometry = settings;
    geometry.Effects.MxaoNormals = MxaoNormalSource::Geometry;
    const auto savedGeometry = SerializeGraphicsSettings(geometry);
    EXPECT_EQ(savedGeometry["Effects"]["AO"]["Mxao"]["Normals"], "Geometry");
    EXPECT_EQ(DeserializeGraphicsSettings(savedGeometry).Value.Effects.MxaoNormals, MxaoNormalSource::Geometry);
    auto withoutOptions = saved;
    for (const char* name : { "Normals", "ShadingRate", "IncreaseRadiusWithDistance", "ScreenRadius",
                              "OriginalFade", "FadeDistance" })
        withoutOptions["Effects"]["AO"]["Mxao"].erase(name);
    const auto optionDefaults = DeserializeGraphicsSettings(withoutOptions);
    EXPECT_TRUE(optionDefaults.NeedsRewrite);
    EXPECT_EQ(optionDefaults.Value.Effects.MxaoNormals, MxaoNormalSource::Geometry);
    EXPECT_EQ(optionDefaults.Value.Effects.MxaoShadingRate, 0U);
    EXPECT_FALSE(optionDefaults.Value.Effects.MxaoRadiusGrowsWithDistance);
    EXPECT_FLOAT_EQ(optionDefaults.Value.Effects.MxaoScreenRadius, 2.5F);
    EXPECT_FALSE(optionDefaults.Value.Effects.MxaoOriginalFade);
    EXPECT_FLOAT_EQ(optionDefaults.Value.Effects.MxaoFadeDistance, 0.25F);
    EXPECT_TRUE(optionDefaults.Value.Effects.MxaoTemporal);
    // Files written before temporal accumulation keep it off and are rewritten.
    auto spatial = saved;
    spatial["Effects"]["AO"]["Mxao"].erase("Temporal");
    const auto withoutTemporal = DeserializeGraphicsSettings(spatial);
    EXPECT_TRUE(withoutTemporal.NeedsRewrite);
    EXPECT_FALSE(withoutTemporal.Value.Effects.MxaoTemporal);
    EXPECT_EQ(withoutTemporal.Value.Effects.MxaoQuality, 4U);
    auto older = saved;
    older["Effects"]["AO"].erase("Mxao");
    const auto defaults = DeserializeGraphicsSettings(older);
    EXPECT_TRUE(defaults.NeedsRewrite);
    EXPECT_EQ(defaults.Value.Effects.AmbientOcclusion, AmbientOcclusionMode::Mxao);
    EXPECT_EQ(defaults.Value.Effects.MxaoMethod, MxaoEstimator::VisibilityBitmask);
    EXPECT_EQ(defaults.Value.Effects.MxaoQuality, 1U);
    EXPECT_EQ(defaults.Value.Effects.MxaoFilter, 1U);
    EXPECT_FALSE(defaults.Value.Effects.MxaoTemporal);
}

TEST(Sm3dlGraphicsSettingsPersistence, RoundTripsAoTextureReliefAndDefaultsOlderFilesToOff) {
    using namespace Fast::Sm3dl;
    auto settings = CompleteSettings();
    settings.Effects.AmbientOcclusion = AmbientOcclusionMode::Mxao;
    settings.Effects.AoRelief = AoTextureRelief::Strong;
    const auto saved = SerializeGraphicsSettings(settings);
    EXPECT_EQ(saved["Effects"]["AO"]["TextureRelief"], "Strong");
    const auto loaded = DeserializeGraphicsSettings(saved);
    EXPECT_FALSE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.Effects.AoRelief, AoTextureRelief::Strong);
    auto older = saved;
    older["Effects"]["AO"].erase("TextureRelief");
    const auto defaults = DeserializeGraphicsSettings(older);
    EXPECT_TRUE(defaults.NeedsRewrite);
    EXPECT_TRUE(defaults.Issues.empty());
    EXPECT_EQ(defaults.Value.Effects.AoRelief, AoTextureRelief::Off);
    auto unknown = saved;
    unknown["Effects"]["AO"]["TextureRelief"] = "Extreme";
    const auto corrected = DeserializeGraphicsSettings(unknown);
    EXPECT_EQ(corrected.Value.Effects.AoRelief, AoTextureRelief::Off);
    EXPECT_FALSE(corrected.Issues.empty());
}

TEST(Sm3dlGraphicsSettingsPersistence, RoundTripsExtendedDrawDistanceAndDefaultsOlderFilesToNative) {
    using namespace Fast::Sm3dl;
    auto settings = CompleteSettings();
    settings.ExtendedDrawDistance = true;
    const auto saved = SerializeGraphicsSettings(settings);
    EXPECT_EQ(saved["Camera"]["ExtendedDrawDistance"], true);
    const auto loaded = DeserializeGraphicsSettings(saved);
    EXPECT_TRUE(loaded.Issues.empty());
    EXPECT_TRUE(loaded.Value.ExtendedDrawDistance);
    auto older = saved;
    older["Camera"].erase("ExtendedDrawDistance");
    const auto defaults = DeserializeGraphicsSettings(older);
    EXPECT_TRUE(defaults.Issues.empty());
    EXPECT_FALSE(defaults.Value.ExtendedDrawDistance);
    auto invalid = saved;
    invalid["Camera"]["ExtendedDrawDistance"] = "far";
    const auto corrected = DeserializeGraphicsSettings(invalid);
    EXPECT_FALSE(corrected.Value.ExtendedDrawDistance);
    EXPECT_FALSE(corrected.Issues.empty());
}

TEST(Sm3dlGraphicsSettingsPersistence, MigratesSingleCascadeWithoutLosingTheOffChoiceOrLightResponse) {
    using namespace Fast::Sm3dl;
    auto document = SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 11;
    auto& shadows = document["Effects"]["DirectionalShadows"];
    shadows["Mode"] = "SingleCascade";
    shadows["Resolution"] = 1024;
    shadows["MaximumDistance"] = 1310;
    shadows.erase("NormalBias");
    shadows.erase("ContactShadows");
    shadows["DepthPadding"] = 30;
    shadows["Stabilize"] = false;
    const auto migrated = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(migrated.NeedsRewrite);
    EXPECT_EQ(migrated.Value.Effects.DirectionalShadows.Mode, DirectionalShadowMode::VirtualShadowMaps);
    EXPECT_EQ(migrated.Value.Effects.DirectionalShadows.Resolution, 2048U);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.DirectionalShadows.MaximumDistance, 65536.0F);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.DirectionalShadows.Strength, 3.25F);
    EXPECT_FLOAT_EQ(migrated.Value.Effects.DirectionalShadows.DepthBiasSlope, 2.25F);
    // Documents from before the normal bias take its default.
    EXPECT_FLOAT_EQ(migrated.Value.Effects.DirectionalShadows.NormalBias, DirectionalShadowSettings{}.NormalBias);
    EXPECT_EQ(migrated.Value.Effects.DirectionalShadows.ContactShadows, ContactShadowSettings{});
    const auto saved = SerializeGraphicsSettings(migrated.Value);
    const auto reloaded = DeserializeGraphicsSettings(saved);
    EXPECT_FALSE(reloaded.NeedsRewrite);
    EXPECT_EQ(SerializeGraphicsSettings(reloaded.Value)["Effects"]["DirectionalShadows"],
              saved["Effects"]["DirectionalShadows"]);
    EXPECT_FALSE(saved["Effects"]["DirectionalShadows"].contains("DepthPadding"));
    EXPECT_FALSE(saved["Effects"]["DirectionalShadows"].contains("Stabilize"));
    shadows["Mode"] = "Off";
    EXPECT_EQ(DeserializeGraphicsSettings(document).Value.Effects.DirectionalShadows.Mode, DirectionalShadowMode::Off);
}

TEST(Sm3dlGraphicsSettingsPersistence, MigratesCoupledSegmentLodWithoutMovingItsThresholds) {
    auto settings = CompleteSettings();
    settings.Grass.DrawDistance = 5000.0F;
    settings.Grass.LodStartFraction = 0.3F;
    settings.Grass.LodEndFraction = 0.6F;
    auto document = Fast::Sm3dl::SerializeGraphicsSettings(settings);
    auto& performance = document["Grass"]["Performance"];
    performance.erase("SegmentLodStartDistance");
    performance.erase("SegmentLodEndDistance");
    const auto loaded = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.SegmentLodStartDistance, 1500.0F);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.SegmentLodEndDistance, 3000.0F);
}

TEST(Sm3dlGraphicsSettingsPersistence, NullActiveRectsMeanTheWholeMask) {
    // The title's shipped rules write null; it is not a malformed document.
    auto document = Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["Grass"]["Sources"][0]["ActiveRects"] = nullptr;
    const auto loaded = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.Issues.empty());
    ASSERT_EQ(loaded.Value.Grass.Rules.size(), 2U);
    EXPECT_TRUE(loaded.Value.Grass.Rules[0].ActiveRects.empty());
}

TEST(Sm3dlGraphicsSettingsPersistence, RoundTripsCompleteSettings) {
    const auto original = CompleteSettings();
    const auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(original);
    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_FALSE(loaded.NeedsRewrite);
    EXPECT_FALSE(loaded.UnsupportedFutureVersion);
    EXPECT_TRUE(loaded.Issues.empty());
    EXPECT_EQ(Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value),
              document);
    EXPECT_EQ(loaded.Value.Effects.SurfaceLighting,
              Fast::Sm3dl::SurfaceLightingMode::PerPixelPbr);
    ASSERT_EQ(loaded.Value.Grass.Rules.size(), 2U);
    EXPECT_EQ(loaded.Value.Grass.Rules[0].Target.Rgba8Hash,
              0xFEDCBA9876543210ULL);
    ASSERT_EQ(loaded.Value.Grass.Rules[0].ActiveRects.size(), 2U);
    EXPECT_EQ(loaded.Value.Grass.Rules[0].ActiveRects[1],
              (Fast::Sm3dl::GrassMaskRect{0.7F, 0.0F, 1.0F, 0.25F}));
    EXPECT_TRUE(loaded.Value.Grass.Rules[1].ActiveRects.empty());
    EXPECT_EQ(
        loaded.Value.Grass.Rules[1].Channel,
        Fast::Sm3dl::GrassSampleChannel::Alpha);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Generation
            .InstancesPerSquareMeter,
        11.0F);
    ASSERT_EQ(loaded.Value.Effects.ReflectionMaterials.size(),
              1U);
    EXPECT_EQ(
        loaded.Value.Effects.ReflectionMaterials[0]
            .Target.ContentHash,
        0xBE15AFF93DFDCD88ULL);
    EXPECT_FLOAT_EQ(
        loaded.Value.GrassSavedPreset.DrawDistance, 930.0F);
    EXPECT_FLOAT_EQ(
        loaded.Value.GrassSavedPreset.WindStrength, 0.27F);
    EXPECT_EQ(loaded.Value.Effects.GlobalIllumination.Mode,
              Fast::Sm3dl::GlobalIlluminationMode::BrixelizerGi);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.GlobalIllumination.DiffuseIntensity, 1.75F);
}

TEST(Sm3dlGraphicsSettingsPersistence, AddsGlobalIlluminationOffToOlderFiles) {
    using namespace Fast::Sm3dl;
    auto document = SerializeGraphicsSettings(CompleteSettings());
    EXPECT_EQ(document["Effects"]["GlobalIllumination"]["Mode"], "BrixelizerGI");
    EXPECT_EQ(document["Effects"]["GlobalIllumination"]["Resolution"], "Quarter");
    document["Effects"].erase("GlobalIllumination");
    const auto loaded = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_TRUE(loaded.Issues.empty());
    EXPECT_EQ(loaded.Value.Effects.GlobalIllumination.Mode, GlobalIlluminationMode::Off);
    EXPECT_EQ(loaded.Value.Effects.GlobalIllumination.Resolution, GlobalIlluminationResolution::Half);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.GlobalIllumination.DiffuseIntensity, 1.0F);
}

TEST(Sm3dlGraphicsSettingsPersistence, AddsSoftGrassLodDefaultsWithoutMovingExistingDistances) {
    using namespace Fast::Sm3dl;
    const auto original = CompleteSettings();
    auto document = SerializeGraphicsSettings(original);
    for (const auto* section : {"Grass", "GrassSavedPreset"}) {
        for (const auto* key : {"DrawFadeFraction", "DensityFadeFraction", "TuftTransitionFraction",
                                "FarTuftDensity", "FarTuftSpread", "SegmentLodSoftness"})
            document[section]["Performance"].erase(key);
    }
    const auto loaded = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.Issues.empty());
    EXPECT_FLOAT_EQ(loaded.Value.Grass.DrawDistance, original.Grass.DrawDistance);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.LodReferenceDistance, original.Grass.LodReferenceDistance);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.SegmentLodEndDistance, original.Grass.SegmentLodEndDistance);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.DrawFadeFraction, 0.15F);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.FarTuftDensity, 1);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.FarTuftSpread, 1);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.TuftTransitionFraction, 0.2F);
    EXPECT_EQ(loaded.Value.Grass.Rules.size(), original.Grass.Rules.size());
}

TEST(Sm3dlGraphicsSettingsPersistence, MigratesLegacyFixed60NameToInterpolated2x) {
    auto document = Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["FrameRate"]["Mode"] = "Fixed60";
    const auto loaded = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_EQ(loaded.Value.FrameRate, Fast::Sm3dl::FrameRateMode::Interpolated2x);
    EXPECT_EQ(Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value)["FrameRate"]["Mode"], "Interpolated2x");
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionSixLiveGrassAsSavedPreset) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 6U;
    DowngradeGrassDocumentToVersionNine(document);
    document.erase("GrassSavedPreset");
    document["Grass"]["Budget"]["DrawDistance"] = 2468.0F;
    document["Grass"]["Wind"]["Strength"] = 0.91F;

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_FLOAT_EQ(loaded.Value.Grass.DrawDistance, 2468.0F);
    EXPECT_FLOAT_EQ(
        loaded.Value.GrassSavedPreset.DrawDistance, 2468.0F);
    EXPECT_FLOAT_EQ(
        loaded.Value.GrassSavedPreset.WindStrength, 0.91F);
    const auto migrated =
        Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value);
    EXPECT_EQ(migrated["GrassSavedPreset"], migrated["Grass"]);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionSevenWithTexturePacksDisabled) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 7U;
    DowngradeGrassDocumentToVersionNine(document);
    document.erase("TexturePacks");

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_FALSE(
        loaded.Value.TexturePacks.Azahar.DumpTextures);
    EXPECT_FALSE(
        loaded.Value.TexturePacks.Azahar.LoadCustomTextures);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionEightWithDefaultTextureDirectories) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 8U;
    DowngradeGrassDocumentToVersionNine(document);
    document["TexturePacks"]["Azahar"].erase("LoadDirectory");
    document["TexturePacks"]["Azahar"].erase("DumpDirectory");

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_TRUE(
        loaded.Value.TexturePacks.Azahar.DumpTextures);
    EXPECT_TRUE(
        loaded.Value.TexturePacks.Azahar.LoadCustomTextures);
    EXPECT_TRUE(
        loaded.Value.TexturePacks.Azahar.LoadDirectory.empty());
    EXPECT_TRUE(
        loaded.Value.TexturePacks.Azahar.DumpDirectory.empty());
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionNineToSharedGrassGeneration) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 9U;
    DowngradeGrassDocumentToVersionNine(document);
    document["Grass"]["Rules"][0]
            ["InstancesPerSquareMeter"] = 777.0F;
    document["Grass"]["Rules"][1]
            ["InstancesPerSquareMeter"] = 12.0F;

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    ASSERT_EQ(loaded.Value.Grass.Rules.size(), 2U);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Generation
            .InstancesPerSquareMeter,
        777.0F);
    EXPECT_EQ(
        loaded.Value.Grass.Rules[0].Channel,
        Fast::Sm3dl::GrassSampleChannel::Green);
    EXPECT_EQ(
        loaded.Value.Grass.Rules[1].Channel,
        Fast::Sm3dl::GrassSampleChannel::Alpha);

    const auto migrated =
        Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value);
    EXPECT_TRUE(migrated["Grass"].contains("Generation"));
    EXPECT_TRUE(migrated["Grass"].contains("Sources"));
    EXPECT_FALSE(migrated["Grass"].contains("Rules"));
    EXPECT_FALSE(
        migrated["Grass"]["Sources"][0].contains(
            "InstancesPerSquareMeter"));
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionTenGrassThresholdsToMaskLevels) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 10U;
    DowngradeGrassDocumentToVersionTen(document);

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    ASSERT_EQ(loaded.Value.Grass.Rules.size(), 2U);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Rules[0].InputBlack, 0.21F);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Rules[0].InputWhite, 0.84F);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Rules[0].ResponseExponent, 1.4F);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Rules[0].OutputBlack, 0.0F);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Rules[0].OutputWhite, 1.0F);

    const auto migrated =
        Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value);
    EXPECT_TRUE(
        migrated["Grass"]["Sources"][0].contains("InputBlack"));
    EXPECT_FALSE(
        migrated["Grass"]["Sources"][0].contains("Minimum"));
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionOneToEqualLightBandProfile) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 1U;
    DowngradeGrassDocumentToVersionNine(document);
    auto& toon = document["Effects"]["Toon"];
    toon.erase("CustomLightBands");
    toon.erase("LightBandLevels");
    toon.erase("LightBandThresholds");

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    const auto& style = loaded.Value.Effects.ToonStyle;
    EXPECT_FALSE(style.CustomLightBands);
    EXPECT_FLOAT_EQ(style.LightBandLevels[0], 0.0F);
    EXPECT_FLOAT_EQ(style.LightBandLevels[1], 0.25F);
    EXPECT_FLOAT_EQ(style.LightBandLevels[4], 1.0F);
    EXPECT_FLOAT_EQ(style.LightBandThresholds[0], 0.125F);
    EXPECT_FLOAT_EQ(style.LightBandThresholds[3], 0.875F);
}

TEST(Sm3dlGraphicsSettingsPersistence, PointShadowsRoundTripAndDefaultWhenAbsent) {
    const auto settings = CompleteSettings();
    auto document = Fast::Sm3dl::SerializeGraphicsSettings(settings);
    const auto& saved = document["Effects"]["PointShadows"];
    EXPECT_EQ(saved["Mode"], "CubeMaps");
    EXPECT_EQ(saved["Resolution"], 1024U);
    EXPECT_EQ(saved["MaxLights"], 6U);
    const auto loaded = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_EQ(loaded.Value.Effects.PointShadows.Mode, Fast::Sm3dl::PointShadowMode::CubeMaps);
    EXPECT_EQ(loaded.Value.Effects.PointShadows.Resolution, 1024U);
    EXPECT_EQ(loaded.Value.Effects.PointShadows.MaxLights, 6U);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.PointShadows.Range, 0.75F);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.PointShadows.Strength, 0.5F);

    document["Effects"].erase("PointShadows");
    const auto absent = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(absent.Found);
    EXPECT_EQ(absent.Value.Effects.PointShadows.Mode, Fast::Sm3dl::PointShadowMode::Off);
    EXPECT_EQ(absent.Value.Effects.PointShadows.Resolution, Fast::Sm3dl::PointShadowSettings{}.Resolution);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionTwoWithDirectionalShadowsDisabled) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 2U;
    DowngradeGrassDocumentToVersionNine(document);
    document["Effects"].erase("DirectionalShadows");

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.Effects.DirectionalShadows.Mode,
              Fast::Sm3dl::DirectionalShadowMode::Off);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionThreeGrassAppearanceDefaults) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 3U;
    DowngradeGrassDocumentToVersionNine(document);
    document["Grass"].erase("Appearance");
    document["Grass"]["Wind"].erase("Randomness");

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.Grass.Appearance.BladeSegments, 2U);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Appearance.HeightScale, 1.0F);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.WindRandomness, 1.0F);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesVersionFiveGrassControlsToCanonicalDensity) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] = 5U;
    DowngradeGrassDocumentToVersionNine(document);
    auto& rule = document["Grass"]["Rules"][0];
    rule["InstancesPerSquareMeter"] = 20.0F;
    rule["DensityMultiplier"] = 2.0F;
    rule["ClusterSeed"] = 99U;
    rule["MaximumInstancesPerMesh"] = 1234U;

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.NeedsRewrite);
    ASSERT_EQ(loaded.Value.Grass.Rules.size(), 2U);
    EXPECT_FLOAT_EQ(
        loaded.Value.Grass.Generation
            .InstancesPerSquareMeter,
        40.0F);

    const auto migrated =
        Fast::Sm3dl::SerializeGraphicsSettings(loaded.Value);
    const auto& migratedRule =
        migrated["Grass"]["Sources"][0];
    EXPECT_FALSE(migratedRule.contains("DensityMultiplier"));
    EXPECT_FALSE(migratedRule.contains("ClusterSeed"));
    EXPECT_FALSE(migratedRule.contains(
        "MaximumInstancesPerMesh"));
}

TEST(Sm3dlGraphicsSettingsPersistence,
     RepairsMalformedValuesAndBoundsRuleArrays) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["Output"]["Width"] = 1U;
    document["AA"]["Mode"] = "UnknownAA";
    const auto grassRule = document["Grass"]["Sources"][0];
    const auto reflectionRule =
        document["Effects"]["Reflections"]["Materials"][0];
    document["Grass"]["Sources"] = nlohmann::json::array();
    document["Effects"]["Reflections"]["Materials"] =
        nlohmann::json::array();
    for (uint32_t index = 0; index < 300U; ++index) {
        auto nextGrass = grassRule;
        nextGrass["RuleId"] = index + 1U;
        document["Grass"]["Sources"].push_back(nextGrass);
        auto nextReflection = reflectionRule;
        nextReflection["RuleId"] = index + 1U;
        document["Effects"]["Reflections"]["Materials"]
            .push_back(nextReflection);
    }

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.OutputWidth, 320U);
    EXPECT_EQ(loaded.Value.AntiAliasing,
              Fast::Sm3dl::AntiAliasingMode::Off);
    EXPECT_EQ(loaded.Value.Grass.Rules.size(), 256U);
    EXPECT_EQ(
        loaded.Value.Effects.ReflectionMaterials.size(), 256U);
    EXPECT_GE(loaded.Issues.size(), 3U);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     Schema15TakesTitleGrassRulesAndKeepsOtherGrassSettings) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    ASSERT_FALSE(document["Grass"]["Sources"].empty());
    auto titleRule = document["Grass"]["Sources"][0];
    titleRule["Target"]["Rgba8Hash"] = "a35e3fe6f83ca9c2";
    titleRule["InputWhite"] = 0.5;
    const nlohmann::json titleRules = {
        {"Sources", nlohmann::json::array({titleRule})},
        {"Masks", nlohmann::json::array()}};

    document["SchemaVersion"] = 14U;
    document["Grass"]["Budget"]["DrawDistance"] = 1234.0;
    document["Grass"]["Performance"]["FarDensity"] = 0.25;
    document["Grass"]["Generation"]["Seed"] = 77U;
    document["GrassSavedPreset"] = document["Grass"];
    document["GrassSavedPreset"]["Budget"]["DrawDistance"] = 4321.0;

    Fast::Sm3dl::InstallTitleGrassRuleDefaults(titleRules);
    const auto migrated = Fast::Sm3dl::DeserializeGraphicsSettings(document);
    auto current = document;
    current["SchemaVersion"] = Fast::Sm3dl::kGraphicsSettingsSchemaVersion;
    const auto unchanged = Fast::Sm3dl::DeserializeGraphicsSettings(current);
    Fast::Sm3dl::ClearTitleGrassRuleDefaults();
    const auto withoutTitle = Fast::Sm3dl::DeserializeGraphicsSettings(document);

    EXPECT_TRUE(migrated.NeedsRewrite);
    const auto saved = Fast::Sm3dl::SerializeGraphicsSettings(migrated.Value);
    for (const char* block : {"Grass", "GrassSavedPreset"}) {
        ASSERT_EQ(saved[block]["Sources"].size(), 1U);
        EXPECT_EQ(saved[block]["Sources"][0]["Target"]["Rgba8Hash"], "a35e3fe6f83ca9c2");
        EXPECT_FLOAT_EQ(saved[block]["Sources"][0]["InputWhite"].get<float>(), 0.5F);
        EXPECT_TRUE(saved[block]["Masks"].empty());
        EXPECT_FLOAT_EQ(saved[block]["Performance"]["FarDensity"].get<float>(), 0.25F);
        EXPECT_EQ(saved[block]["Generation"]["Seed"], 77U);
    }
    EXPECT_FLOAT_EQ(saved["Grass"]["Budget"]["DrawDistance"].get<float>(), 1234.0F);
    EXPECT_FLOAT_EQ(saved["GrassSavedPreset"]["Budget"]["DrawDistance"].get<float>(), 4321.0F);

    // A current-schema configuration keeps its own rules, and without
    // installed title rules an old one keeps them too.
    const auto ownHash = document["Grass"]["Sources"][0]["Target"]["Rgba8Hash"];
    EXPECT_EQ(Fast::Sm3dl::SerializeGraphicsSettings(unchanged.Value)["Grass"]["Sources"][0]["Target"]["Rgba8Hash"],
              ownHash);
    EXPECT_EQ(Fast::Sm3dl::SerializeGraphicsSettings(withoutTitle.Value)["Grass"]["Sources"][0]["Target"]["Rgba8Hash"],
              ownHash);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     PreservesUnsupportedFutureSchema) {
    auto fallback = CompleteSettings();
    fallback.OutputWidth = 3440U;
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["SchemaVersion"] =
        Fast::Sm3dl::kGraphicsSettingsSchemaVersion + 1U;
    document["Output"]["Width"] = 640U;

    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document,
                                                  fallback);
    EXPECT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.UnsupportedFutureVersion);
    EXPECT_FALSE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.OutputWidth, 3440U);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     NormalizesOutOfRangeDocumentAndRequestsRewrite) {
    auto document =
        Fast::Sm3dl::SerializeGraphicsSettings(CompleteSettings());
    document["Output"]["Width"] = 1U;
    document["Camera"]["FovMultiplier"] = 8.0F;
    const auto loaded =
        Fast::Sm3dl::DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.OutputWidth, 320U);
    EXPECT_FLOAT_EQ(loaded.Value.FovMultiplier, 1.5F);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesLegacyWindowAndCvarsOnce) {
    const nlohmann::json config = {
        {"Window",
         {
             {"Fullscreen",
              {
                  {"Enabled", true},
                  {"Width", 1920U},
                  {"Height", 1080U},
              }},
             {"Width", 1280U},
             {"Height", 720U},
         }},
        {"CVars",
         {
             {"gSdlWindowedFullscreen", 1},
             {"gInternalResolution", 1.5F},
             {"gMSAAValue", 4},
             {"gVsyncEnabled", 0},
             {"gAdvancedResolution",
              {
                  {"Enabled", 1},
                  {"VerticalResolutionToggle", 1},
                  {"VerticalPixelCount", 1080},
                  {"AspectRatioX", 16.0F},
                  {"AspectRatioY", 9.0F},
              }},
         }},
    };
    const auto loaded =
        Fast::Sm3dl::LoadGraphicsSettingsConfig(config);
    ASSERT_TRUE(loaded.Found);
    EXPECT_TRUE(loaded.MigratedLegacy);
    EXPECT_TRUE(loaded.NeedsRewrite);
    EXPECT_EQ(loaded.Value.Preset,
              Fast::Sm3dl::GraphicsPreset::Custom);
    EXPECT_EQ(loaded.Value.Window,
              Fast::Sm3dl::WindowMode::Borderless);
    EXPECT_EQ(loaded.Value.OutputWidth, 1920U);
    EXPECT_EQ(loaded.Value.OutputHeight, 1080U);
    EXPECT_FLOAT_EQ(loaded.Value.InternalResolutionScale, 1.5F);
    EXPECT_EQ(loaded.Value.AntiAliasing,
              Fast::Sm3dl::AntiAliasingMode::Msaa);
    EXPECT_EQ(loaded.Value.MsaaSamples, 4U);
    EXPECT_FALSE(loaded.Value.VSync);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     LeavesConfigWithoutGraphicsOrLegacyUntouched) {
    const auto loaded =
        Fast::Sm3dl::LoadGraphicsSettingsConfig(
            nlohmann::json{{"Audio", {{"Volume", 0.5F}}}});
    EXPECT_FALSE(loaded.Found);
    EXPECT_FALSE(loaded.NeedsRewrite);
    EXPECT_FALSE(loaded.MigratedLegacy);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     MigratesNamespacedHarnessCvars) {
    const nlohmann::json config = {
        {"Window",
         {
             {"Fullscreen", {{"Enabled", false}}},
             {"Width", 1600U},
             {"Height", 900U},
         }},
        {"CVars",
         {{"gSettings",
           {
               {"InternalResolution", 1.25F},
               {"MSAAValue", 2},
               {"VsyncEnabled", 1},
               {"SdlWindowedFullscreen", 0},
           }}}},
    };
    const auto loaded =
        Fast::Sm3dl::LoadGraphicsSettingsConfig(config);
    ASSERT_TRUE(loaded.MigratedLegacy);
    EXPECT_EQ(loaded.Value.Window,
              Fast::Sm3dl::WindowMode::Windowed);
    EXPECT_EQ(loaded.Value.OutputWidth, 1600U);
    EXPECT_EQ(loaded.Value.OutputHeight, 900U);
    EXPECT_FLOAT_EQ(loaded.Value.InternalResolutionScale, 1.25F);
    EXPECT_EQ(loaded.Value.AntiAliasing,
              Fast::Sm3dl::AntiAliasingMode::Msaa);
    EXPECT_EQ(loaded.Value.MsaaSamples, 2U);
    EXPECT_TRUE(loaded.Value.VSync);
}

TEST(Sm3dlGraphicsSettingsPersistence,
     SuppressesAutomationAndUnconfirmedPresentationWrites) {
    using Fast::Sm3dl::ShouldPersistGraphicsSettings;
    EXPECT_TRUE(ShouldPersistGraphicsSettings(false, false));
    EXPECT_FALSE(ShouldPersistGraphicsSettings(true, false));
    EXPECT_FALSE(ShouldPersistGraphicsSettings(false, true));
    EXPECT_FALSE(ShouldPersistGraphicsSettings(true, true));
}

TEST(Sm3dlGraphicsSettingsPersistence, GrassVisibilityMigratesAndDecouplesFalloffDistance) {
    using namespace Fast::Sm3dl;
    auto document=SerializeGraphicsSettings(CompleteSettings());
    auto& performance=document["Grass"]["Performance"];
    document["Grass"]["Budget"]["DrawDistance"]=20000.0F;
    performance.erase("LodReferenceDistance");
    const auto legacy=DeserializeGraphicsSettings(document);
    EXPECT_FLOAT_EQ(legacy.Value.Grass.DrawDistance,20000.0F);
    EXPECT_FLOAT_EQ(legacy.Value.Grass.LodReferenceDistance,20000.0F);
    performance["LodReferenceDistance"]=5000.0F;
    const auto modern=DeserializeGraphicsSettings(document);
    EXPECT_FLOAT_EQ(modern.Value.Grass.DrawDistance,20000.0F);
    EXPECT_FLOAT_EQ(modern.Value.Grass.LodReferenceDistance,5000.0F);
    const auto roundtrip=DeserializeGraphicsSettings(SerializeGraphicsSettings(modern.Value));
    EXPECT_FLOAT_EQ(roundtrip.Value.Grass.LodReferenceDistance,5000.0F);
}

} // namespace

TEST(Sm3dlGraphicsSettingsPersistence, GlobalIlluminationSpecular) {
    using namespace Fast::Sm3dl;
    auto settings = GraphicsSettingsService::Preset(GraphicsPreset::Custom);
    settings.Effects.GlobalIllumination.Specular = true;
    settings.Effects.GlobalIllumination.SpecularIntensity = 7.0F;
    const auto clamped = GraphicsSettingsService::Validate(settings, {});
    EXPECT_FLOAT_EQ(clamped.Value.Effects.GlobalIllumination.SpecularIntensity, 2.0F);

    settings.Effects.GlobalIllumination.SpecularIntensity = 0.5F;
    auto document = SerializeGraphicsSettings(settings);
    const auto loaded = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(loaded.Value.Effects.GlobalIllumination.Specular);
    EXPECT_FLOAT_EQ(loaded.Value.Effects.GlobalIllumination.SpecularIntensity, 0.5F);

    // Written before specular GI existed: defaults, no correction reported.
    document["Effects"]["GlobalIllumination"].erase("Specular");
    document["Effects"]["GlobalIllumination"].erase("SpecularIntensity");
    const auto legacy = DeserializeGraphicsSettings(document);
    EXPECT_FALSE(legacy.Value.Effects.GlobalIllumination.Specular);
    EXPECT_FLOAT_EQ(legacy.Value.Effects.GlobalIllumination.SpecularIntensity, 1.0F);
    EXPECT_TRUE(legacy.NeedsRewrite);
    EXPECT_FLOAT_EQ(legacy.Value.Effects.GlobalIllumination.KeyLight, 1.0F);

    // Source gains round-trip and clamp.
    settings.Effects.GlobalIllumination.SceneLight = 0.4F;
    settings.Effects.GlobalIllumination.KeyLight = 2.0F;
    settings.Effects.GlobalIllumination.DynamicLights = 0.5F;
    settings.Effects.GlobalIllumination.SkyLight = 0.6F;
    const auto composed = DeserializeGraphicsSettings(SerializeGraphicsSettings(settings));
    EXPECT_FLOAT_EQ(composed.Value.Effects.GlobalIllumination.SkyLight, 0.6F);
    EXPECT_FLOAT_EQ(composed.Value.Effects.GlobalIllumination.SceneLight, 0.4F);
    EXPECT_FLOAT_EQ(composed.Value.Effects.GlobalIllumination.KeyLight, 2.0F);
    EXPECT_FLOAT_EQ(composed.Value.Effects.GlobalIllumination.DynamicLights, 0.5F);
    settings.Effects.GlobalIllumination.SceneLight = -1.0F;
    settings.Effects.GlobalIllumination.DynamicLights = 9.0F;
    settings.Effects.GlobalIllumination.DiffuseIntensity = 20.0F;
    const auto limited = GraphicsSettingsService::Validate(settings, {});
    EXPECT_FLOAT_EQ(limited.Value.Effects.GlobalIllumination.SceneLight, 0.0F);
    EXPECT_FLOAT_EQ(limited.Value.Effects.GlobalIllumination.DynamicLights, 4.0F);
    EXPECT_FLOAT_EQ(limited.Value.Effects.GlobalIllumination.DiffuseIntensity, 8.0F);

    // Controls of the retired reference composition are dropped on rewrite.
    auto retired = SerializeGraphicsSettings(composed.Value);
    retired["Effects"]["GlobalIllumination"]["Additive"] = 0.5;
    const auto dropped = DeserializeGraphicsSettings(retired);
    EXPECT_TRUE(dropped.NeedsRewrite);
    EXPECT_FLOAT_EQ(dropped.Value.Effects.GlobalIllumination.KeyLight, 2.0F);
    const auto rewritten = SerializeGraphicsSettings(dropped.Value);
    EXPECT_FALSE(rewritten["Effects"]["GlobalIllumination"].contains("Additive"));
    EXPECT_TRUE(rewritten["Effects"]["GlobalIllumination"].contains("SkyLight"));
    for (const auto& issue : legacy.Issues)
        EXPECT_EQ(issue.Field.find("GlobalIllumination"), std::string::npos) << issue.Field;
}

TEST(Sm3dlGraphicsSettingsPersistence, ScreenSpaceGlobalIllumination) {
    using namespace Fast::Sm3dl;
    auto settings = GraphicsSettingsService::Preset(GraphicsPreset::Custom);
    settings.Effects.GlobalIllumination.Mode = GlobalIlluminationMode::ScreenSpace;
    settings.Effects.GlobalIllumination.ScreenSpace = {3, 32, 128, 240.0F, 45.0F, false, 2, true};
    auto document = SerializeGraphicsSettings(settings);
    EXPECT_EQ(document["Effects"]["GlobalIllumination"]["Mode"], "ScreenSpaceGI");
    EXPECT_EQ(document["Effects"]["GlobalIllumination"]["ScreenSpace"]["RadialCandidates"], 32);
    const auto loaded = DeserializeGraphicsSettings(document);
    // Exactly what the same preset reports without the screen-space mode.
    const auto baseline =
        DeserializeGraphicsSettings(SerializeGraphicsSettings(GraphicsSettingsService::Preset(GraphicsPreset::Custom)));
    EXPECT_EQ(loaded.NeedsRewrite, baseline.NeedsRewrite);
    EXPECT_EQ(loaded.Issues.size(), baseline.Issues.size());
    for (const auto& issue : loaded.Issues)
        EXPECT_EQ(issue.Field.find("GlobalIllumination"), std::string::npos) << issue.Field;
    EXPECT_EQ(loaded.Value.Effects.GlobalIllumination.Mode, GlobalIlluminationMode::ScreenSpace);
    EXPECT_EQ(loaded.Value.Effects.GlobalIllumination.ScreenSpace, settings.Effects.GlobalIllumination.ScreenSpace);

    // Written before the screen-space mode existed: defaults, rewritten on
    // the next save, no correction reported.
    document["Effects"]["GlobalIllumination"]["Mode"] = "BrixelizerGI";
    document["Effects"]["GlobalIllumination"].erase("ScreenSpace");
    const auto legacy = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(legacy.NeedsRewrite);
    EXPECT_EQ(legacy.Value.Effects.GlobalIllumination.ScreenSpace, ScreenSpaceGiSettings{});
    for (const auto& issue : legacy.Issues)
        EXPECT_EQ(issue.Field.find("GlobalIllumination"), std::string::npos) << issue.Field;
    EXPECT_TRUE(SerializeGraphicsSettings(legacy.Value)["Effects"]["GlobalIllumination"].contains("ScreenSpace"));
    // A missing field keeps its default.
    document = SerializeGraphicsSettings(settings);
    document["Effects"]["GlobalIllumination"]["ScreenSpace"].erase("Thickness");
    const auto partial = DeserializeGraphicsSettings(document);
    EXPECT_TRUE(partial.NeedsRewrite);
    EXPECT_FLOAT_EQ(partial.Value.Effects.GlobalIllumination.ScreenSpace.Thickness, ScreenSpaceGiSettings{}.Thickness);
    EXPECT_EQ(partial.Value.Effects.GlobalIllumination.ScreenSpace.Sectors, 128U);
}

TEST(GrassMaskPersistence, RoundTripDefaultsValidationAndPresetOwnership) {
    using namespace Fast::Sm3dl;
    GraphicsSettings settings;
    settings.Preset = GraphicsPreset::Custom;
    for (auto mode : { GrassMaskMode::Automatic, GrassMaskMode::Custom, GrassMaskMode::Off }) {
        GrassMaskRule rule;
        rule.Mode = mode;
        rule.Coverage.Target = { "", 0x1234 + uint64_t(mode), 64, 128 };
        rule.Coverage.Channel = GrassSampleChannel::Green;
        rule.Coverage.Invert = true;
        rule.Coverage.InputBlack = .2F;
        rule.Coverage.InputWhite = .8F;
        rule.Coverage.OutputBlack = .1F;
        rule.Coverage.OutputWhite = .7F;
        rule.Coverage.ResponseExponent = 2;
        rule.Coverage.ActiveRects = { { .1F, .2F, .7F, .8F } };
        rule.Strength = .4F;
        settings.Grass.Masks.push_back(rule);
    }
    auto document = SerializeGraphicsSettings(settings);
    const auto loaded = DeserializeGraphicsSettings(document);
    ASSERT_EQ(loaded.Value.Grass.Masks.size(), 3);
    EXPECT_EQ(SerializeGraphicsSettings(loaded.Value)["Grass"]["Masks"], document["Grass"]["Masks"]);
    EXPECT_EQ(loaded.Value.Grass.Masks[1].Coverage.ActiveRects, settings.Grass.Masks[1].Coverage.ActiveRects);
    auto kept = GraphicsSettingsService::KeepHostOwnedSettings(GraphicsSettings{}, settings);
    EXPECT_EQ(kept.Grass.Masks.size(), 3);
    document["Grass"].erase("Masks");
    EXPECT_TRUE(DeserializeGraphicsSettings(document).Value.Grass.Masks.empty());
    document["Grass"]["Masks"] = nlohmann::json::array(
        { { { "Target", { { "Rgba8Hash", "0000000000001234" }, { "Width", 64 }, { "Height", 128 } } },
            { "Mode", "unknown" },
            { "Channel", "unknown" },
            { "InputBlack", "mistyped" },
            { "Strength", 2.0 } } });
    auto defaults = DeserializeGraphicsSettings(document);
    ASSERT_EQ(defaults.Value.Grass.Masks.size(), 1);
    const auto& mask = defaults.Value.Grass.Masks[0];
    EXPECT_EQ(mask.Mode, GrassMaskMode::Automatic);
    EXPECT_EQ(mask.Coverage.Channel, GrassSampleChannel::Alpha);
    EXPECT_EQ(mask.Coverage.InputBlack, 0);
    EXPECT_EQ(mask.Strength, 1);
    EXPECT_TRUE(FindGrassMaskRule(defaults.Value.Grass.Masks, 0x1234, 64, 128));
    EXPECT_FALSE(FindGrassMaskRule(defaults.Value.Grass.Masks, 0x1234, 128, 64));
    document["Grass"]["Masks"].push_back(document["Grass"]["Masks"][0]);
    document["Grass"]["Masks"].push_back(17);
    EXPECT_EQ(DeserializeGraphicsSettings(document).Value.Grass.Masks.size(), 1);
    document["Grass"]["Masks"] = "mistyped";
    EXPECT_TRUE(DeserializeGraphicsSettings(document).Value.Grass.Masks.empty());
}
