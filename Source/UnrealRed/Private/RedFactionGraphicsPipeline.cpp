#include "RedFactionGraphicsPipeline.h"
#include "RedFactionSky.h"
#include "RedFactionMuzzleBlast.h"
#include "RedFactionUnrealAudio.h"
#include "RedFactionSurfaceDetail.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "Misc/App.h"
#include "Misc/Parse.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "RedFactionImportTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionGraphicsPipeline, Log, All);

FRedFactionGraphicsPipelineProfile FRedFactionGraphicsPipelineProfile::ForPipeline(
    const ERedFactionGraphicsPipeline Pipeline)
{
    FRedFactionGraphicsPipelineProfile Profile;
    if (Pipeline == ERedFactionGraphicsPipeline::Original)
    {
        Profile.bUseSourceLightmapsAsEmissive = true;
        Profile.bAddDynamicLightingOverSourceLightmaps = true;
        Profile.bUseSourceDynamicLightDetail = true;
        Profile.bUseModernMaterialResponse = false;
        Profile.bUseLumen = false;
        Profile.bUseSkyAtmosphere = false;
        Profile.bUseVolumetricFog = false;
        Profile.bUseOriginalLinearDistanceFog = true;
        Profile.bUseOriginalGammaRamp = true;
        Profile.bUseRealTimeSkyCapture = false;
        Profile.bCastDynamicMeshShadows = false;
        Profile.bUseSourceProjectedCharacterShadows = true;
        Profile.bUseInverseSquaredRuntimeLightFalloff = false;
        Profile.bAffectTranslucentRuntimeLighting = false;
        Profile.bUseTextureGroupFiltering = false;
        Profile.bUseUnrealGeoCavityFillLight = false;
        Profile.bUseUnrealGeoApertureTransportLight = false;
        Profile.ModernPBRResponseStrength = 1.0f;
        Profile.LightmapVertexColorStrength = 1.0f;
        Profile.UnrealGeoInteriorVertexColorStrength = 1.0f;
        Profile.ModernLightmapEmissiveFloorStrength = 0.0f;
        Profile.UnrealGeoInteriorEmissiveStrength = 0.22f;
        Profile.UnrealGeoDebrisEmissiveStrength = 0.12f;
        Profile.UnrealGeoCavityLightIndirectIntensity = 0.0f;
        Profile.UnrealGeoCavityLightInverseExposureBlend = 0.0f;
        Profile.UnrealGeoTunnelBounceLightIntensityScale = 0.0f;
        Profile.UnrealGeoTunnelBounceLightIndirectIntensity = 0.0f;
        Profile.RuntimeLightIndirectIntensity = 0.0f;
        Profile.RuntimeFillLightIndirectIntensity = 0.0f;
        Profile.RuntimeLightVolumetricScatteringIntensity = 0.0f;
        Profile.RuntimeFillLightVolumetricScatteringIntensity = 0.0f;
        Profile.RuntimeLightSourceRadiusFraction = 0.0f;
        Profile.RuntimeLightMinimumSourceRadiusCentimeters = 0.0f;
        Profile.RuntimeLightMaximumSourceRadiusCentimeters = 0.0f;
        Profile.RuntimeLightSoftSourceRadiusFraction = 0.0f;
        Profile.RuntimeLightWallClearanceCentimeters = 0.0f;
        Profile.RuntimeWallLightIntensityScale = 1.0f;
        Profile.RuntimeLightFullPowerReachCentimeters = 0.0f;
        Profile.RuntimeLightInvisibleIlluminance = 0.0f;
        Profile.RuntimeLightSpecularScale = 1.0f;
        Profile.LampGlowStrength = 0.0f;
        Profile.RuntimeLightDistanceFadeFraction = 0.0f;
        Profile.RuntimeLightMinimumDistanceFadeCentimeters = 0.0f;
        Profile.RuntimeLightMaximumDistanceFadeCentimeters = 0.0f;
        Profile.ModernEnvironmentInteriorDirectionalScale = 0.0f;
        Profile.ModernEnvironmentInteriorSkyScale = 0.0f;
        Profile.ModernEnvironmentAdjacentSkyExposure = 0.0f;
        Profile.ModernEnvironmentSecondarySkyExposure = 0.0f;
        Profile.ModernEnvironmentTransitionSpeed = 0.0f;
        Profile.ModernAmbientOcclusionIntensity = 0.0f;
        Profile.ModernAmbientOcclusionRadiusCentimeters = 0.0f;
        Profile.ModernAmbientOcclusionQuality = 0.0f;
        Profile.ModernLocalExposureShadowContrastScale = 1.0f;
        Profile.ModernDirectionalSourceAngleDegrees = 0.0f;
        Profile.ModernDirectionalSoftSourceAngleDegrees = 0.0f;
        Profile.SourceProjectedShadowUpwardExtentRadii = 3.0f;
        Profile.SourceProjectedShadowDownwardExtentRadii = 2.5f;
        Profile.SourceProjectedShadowFadeStartDistanceCentimeters = 750.0f;
        Profile.SourceProjectedShadowFadeEndDistanceCentimeters = 1300.0f;
        Profile.SourceDynamicLightDetailUvScale = 4.0f;
        Profile.SourceDynamicLightDetailModulationScale = 2.0f;
        Profile.SourceDynamicLightDetailMipBias = -1.5f;
    }
    return Profile;
}

FRedFactionModernLightingCapabilities FRedFactionModernLightingCapabilities::CaptureRuntime()
{
    FRedFactionModernLightingCapabilities Capabilities;
#if RHI_RAYTRACING
    // RenderUtils explicitly forbids IsRayTracingEnabled during cooking.
    if (!IsRunningCommandlet() && FApp::CanEverRender() && GIsRHIInitialized && !GUsingNullRHI)
    {
        const auto IsEnabled = [](const TCHAR* Name)
        {
            const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
            return Variable && Variable->GetInt() != 0;
        };
        Capabilities.bSupportsLumen = DoesPlatformSupportLumenGI(GMaxRHIShaderPlatform);
        Capabilities.bRayTracingEnabled = IsRayTracingEnabled(GMaxRHIShaderPlatform);
        Capabilities.bLumenHardwareTracingEnabled = IsEnabled(TEXT("r.Lumen.HardwareRayTracing"));
        // Inline tracing alone can only shade the absent surface cache.
        Capabilities.bRayGenerationSupported =
            GRHISupportsRayTracingShaders && GRHISupportsRayTracingDispatchIndirect;
        Capabilities.bProceduralMeshesIncluded = IsEnabled(TEXT("r.RayTracing.Geometry.ProceduralMeshes"));
        Capabilities.bHardwareGiPassEnabled = IsEnabled(TEXT("r.Lumen.DiffuseIndirect.Allow")) &&
            IsEnabled(TEXT("r.Lumen.ScreenProbeGather.HardwareRayTracing"));
        Capabilities.bHardwareReflectionPassEnabled = IsEnabled(TEXT("r.Lumen.Reflections.Allow")) &&
            IsEnabled(TEXT("r.Lumen.Reflections.HardwareRayTracing"));

        static bool bLoggedCapabilities = false;
        if (!bLoggedCapabilities)
        {
            bLoggedCapabilities = true;
            UE_LOG(LogTemp, Display,
                TEXT("RedFaction lighting capabilities: Lumen=%d RT=%d LumenHWRT=%d RayGen=%d ProceduralRT=%d HWGI=%d HWRefl=%d VSM=%d InlineRT=%d RTShadows=%d"),
                Capabilities.bSupportsLumen, Capabilities.bRayTracingEnabled,
                Capabilities.bLumenHardwareTracingEnabled, Capabilities.bRayGenerationSupported,
                Capabilities.bProceduralMeshesIncluded, Capabilities.bHardwareGiPassEnabled,
                Capabilities.bHardwareReflectionPassEnabled,
                IsEnabled(TEXT("r.Shadow.Virtual.Enable")),
                GRHISupportsInlineRayTracing, IsEnabled(TEXT("r.RayTracing.Shadows")));
        }
    }
#endif
    return Capabilities;
}

FRedFactionModernLightingPolicy FRedFactionModernLightingPolicy::Resolve(
    const bool bEnabled, const FRedFactionModernLightingCapabilities& Capabilities)
{
    FRedFactionModernLightingPolicy Policy;
    if (bEnabled)
    {
        Policy.bUseHitLighting = Capabilities.bSupportsLumen && Capabilities.bRayTracingEnabled &&
            Capabilities.bLumenHardwareTracingEnabled && Capabilities.bRayGenerationSupported &&
            Capabilities.bProceduralMeshesIncluded && Capabilities.bHardwareGiPassEnabled &&
            Capabilities.bHardwareReflectionPassEnabled;
        Policy.GlobalIllumination = Policy.bUseHitLighting
            ? EDynamicGlobalIlluminationMethod::Lumen : EDynamicGlobalIlluminationMethod::ScreenSpace;
        Policy.Reflections = Policy.bUseHitLighting ? EReflectionMethod::Lumen : EReflectionMethod::ScreenSpace;
    }
    return Policy;
}

FRedFactionModernLightingPolicy FRedFactionModernLightingPolicy::ForRuntime(const bool bEnabled)
{
    return Resolve(bEnabled, FRedFactionModernLightingCapabilities::CaptureRuntime());
}

void FRedFactionModernLightingPolicy::ApplyTo(FPostProcessSettings& Settings) const
{
    Settings.bOverride_DynamicGlobalIlluminationMethod = true;
    Settings.DynamicGlobalIlluminationMethod = GlobalIllumination;
    Settings.bOverride_ReflectionMethod = true;
    Settings.ReflectionMethod = Reflections;
    Settings.bOverride_LumenRayLightingMode = bUseHitLighting;
    Settings.LumenRayLightingMode = bUseHitLighting
        ? ELumenRayLightingModeOverride::HitLighting : ELumenRayLightingModeOverride::Default;
}

const TCHAR* FRedFactionModernLightingPolicy::Describe() const
{
    return bUseHitLighting ? TEXT("hardware Lumen GI/reflections with hit lighting")
        : GlobalIllumination == EDynamicGlobalIlluminationMethod::ScreenSpace
            ? TEXT("screen-space GI/reflections") : TEXT("GI disabled, screen-space reflections");
}

float FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(const float Gamma)
{
    return FMath::Clamp(FMath::IsFinite(Gamma) ? Gamma : 1.0f, 0.7f, 2.2f);
}

uint8 FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(
    const uint8 InputValue,
    const float Gamma)
{
    const double ClampedGamma = static_cast<double>(ClampOriginalGamma(Gamma));
    const double NormalizedInput = static_cast<double>(InputValue) / 255.0;
    const int32 OutputValue = static_cast<int32>(
        FMath::Pow(NormalizedInput, 1.0 / ClampedGamma) * 255.0);
    return static_cast<uint8>(FMath::Clamp(OutputValue, 0, 255));
}

bool FRedFactionGraphicsPipelineProfile::TryApplyOriginalSelfIlluminationFloor(
    const FColor& LitColor,
    const float SelfIllumination,
    FColor& OutColor)
{
    OutColor = LitColor;
    if (!FMath::IsFinite(SelfIllumination))
    {
        return false;
    }

    // RF.i64 rf_d3d8_submit_mesh_faces @ 0x005D78B0 evaluates the
    // clamped curve, rounds 255*value, and applies the resulting byte as an
    // independent minimum to the already-lit R, G, and B channels.
    const uint8 FloorByte = static_cast<uint8>(FMath::Clamp(
        FMath::RoundToInt(FMath::Clamp(SelfIllumination, 0.0f, 1.0f) * 255.0f),
        0,
        255));
    OutColor.R = FMath::Max(OutColor.R, FloorByte);
    OutColor.G = FMath::Max(OutColor.G, FloorByte);
    OutColor.B = FMath::Max(OutColor.B, FloorByte);
    return true;
}

FColor FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType2Tint(
    const FColor& LitColor,
    const FColor& MaterialTint)
{
    // RF.i64 rf_d3d8_submit_mesh_faces @ 0x005D7F62..0x005D808E
    // multiplies unsigned RGB8 values, divides by 255, and converts with the
    // x87 rounding mode forced to truncation toward zero. Alpha remains owned
    // by the separately evaluated material-alpha curve.
    const auto ModulateByte = [](const uint8 Value, const uint8 Tint)
    {
        return static_cast<uint8>(
            (static_cast<uint32>(Value) * static_cast<uint32>(Tint)) / 255u);
    };
    return FColor(
        ModulateByte(LitColor.R, MaterialTint.R),
        ModulateByte(LitColor.G, MaterialTint.G),
        ModulateByte(LitColor.B, MaterialTint.B),
        LitColor.A);
}

FColor FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType1VertexWeight(
    const FColor& LitColor,
    const float SlotWeight)
{
    // RF.i64 rf_d3d8_submit_mesh_faces @ 0x005D851D..0x005D8639 and
    // 0x005D87B8..0x005D88D4 multiplies each already-lit unsigned RGB8
    // channel by the slot weight, forces x87 truncation toward zero, and
    // stores the byte before vertex interpolation and pass submission.
    const float SafeWeight = FMath::IsFinite(SlotWeight)
        ? FMath::Clamp(SlotWeight, 0.0f, 1.0f)
        : 0.0f;
    const auto WeightByte = [SafeWeight](const uint8 Value)
    {
        return static_cast<uint8>(FMath::Clamp(
            static_cast<int32>(
                static_cast<double>(Value) * static_cast<double>(SafeWeight)),
            0,
            255));
    };
    return FColor(
        WeightByte(LitColor.R),
        WeightByte(LitColor.G),
        WeightByte(LitColor.B),
        LitColor.A);
}

float FRedFactionGraphicsPipelineProfile::QuantizeOriginalMaterialPassAlpha(
    const float MaterialAlpha,
    const float PassWeight)
{
    // RF.i64 rf_d3d8_submit_mesh_faces @ 0x005D8291, 0x005D84B2,
    // 0x005D874D, 0x005D8A21, 0x005D8B4E, and 0x005D8C3E rounds each
    // nonnegative effective pass alpha independently through
    // rf_round_nonnegative_float_to_int before submitting RGBA8 state.
    const float SafeMaterialAlpha = FMath::IsFinite(MaterialAlpha)
        ? FMath::Clamp(MaterialAlpha, 0.0f, 1.0f)
        : 1.0f;
    const float SafePassWeight = FMath::IsFinite(PassWeight)
        ? FMath::Clamp(PassWeight, 0.0f, 1.0f)
        : 0.0f;
    const int32 AlphaByte = FMath::Clamp(
        FMath::RoundToInt(SafeMaterialAlpha * SafePassWeight * 255.0f),
        0,
        255);
    return static_cast<float>(AlphaByte) / 255.0f;
}

float FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverOpacity(
    const float MaterialAlpha,
    const float Crossfade,
    const float PrimaryTextureAlpha,
    const float SecondaryTextureAlpha)
{
    // RF.i64 rf_d3d8_submit_mesh_faces submits slot 0 first with the alpha
    // rounded at 0x005D84B2 and slot 1 second with the alpha rounded at
    // 0x005D874D. Both non-additive paths select the source-over packed states
    // at 0x005D86C8/0x005D86E8 and 0x005D8929/0x005D894A. Collapse those two
    // ordered passes into the equivalent coverage for Unreal's single draw.
    const float SafeCrossfade = FMath::IsFinite(Crossfade)
        ? FMath::Clamp(Crossfade, 0.0f, 1.0f)
        : 0.0f;
    const auto SafeCoverage = [](const float Value)
    {
        return FMath::IsFinite(Value)
            ? FMath::Clamp(Value, 0.0f, 1.0f)
            : 1.0f;
    };
    const float PrimaryPassAlpha =
        SafeCoverage(PrimaryTextureAlpha) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, 1.0f - SafeCrossfade);
    const float SecondaryPassAlpha =
        SafeCoverage(SecondaryTextureAlpha) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, SafeCrossfade);
    return FMath::Clamp(
        SecondaryPassAlpha + PrimaryPassAlpha * (1.0f - SecondaryPassAlpha),
        0.0f,
        1.0f);
}

FLinearColor FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverColor(
    const FLinearColor& PrimarySourceColor,
    const FLinearColor& SecondarySourceColor,
    const float MaterialAlpha,
    const float Crossfade,
    const float PrimaryTextureAlpha,
    const float SecondaryTextureAlpha)
{
    // RF.i64 0x005D0C1A..0x005D0D15 proves texture-mode-1 source RGB and
    // alpha; 0x005D8698..0x005D8951 proves type-1 packet flags 5 exclude
    // vertex alpha. Normalize the ordered premultiplied result because UE's
    // translucent material input expects straight color plus one opacity.
    const float SafeCrossfade = FMath::IsFinite(Crossfade)
        ? FMath::Clamp(Crossfade, 0.0f, 1.0f)
        : 0.0f;
    const auto SafeUnit = [](const float Value, const float Fallback)
    {
        return FMath::IsFinite(Value)
            ? FMath::Clamp(Value, 0.0f, 1.0f)
            : Fallback;
    };
    const float PrimaryPassAlpha =
        SafeUnit(PrimaryTextureAlpha, 1.0f) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, 1.0f - SafeCrossfade);
    const float SecondaryPassAlpha =
        SafeUnit(SecondaryTextureAlpha, 1.0f) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, SafeCrossfade);
    const float CompositeAlpha =
        SecondaryPassAlpha + PrimaryPassAlpha * (1.0f - SecondaryPassAlpha);
    if (CompositeAlpha <= UE_SMALL_NUMBER)
    {
        return FLinearColor::Transparent;
    }

    const FLinearColor SafePrimary(
        SafeUnit(PrimarySourceColor.R, 0.0f),
        SafeUnit(PrimarySourceColor.G, 0.0f),
        SafeUnit(PrimarySourceColor.B, 0.0f),
        1.0f);
    const FLinearColor SafeSecondary(
        SafeUnit(SecondarySourceColor.R, 0.0f),
        SafeUnit(SecondarySourceColor.G, 0.0f),
        SafeUnit(SecondarySourceColor.B, 0.0f),
        1.0f);
    const FLinearColor Premultiplied =
        SafeSecondary * SecondaryPassAlpha +
        SafePrimary * (PrimaryPassAlpha * (1.0f - SecondaryPassAlpha));
    return FLinearColor(
        Premultiplied.R / CompositeAlpha,
        Premultiplied.G / CompositeAlpha,
        Premultiplied.B / CompositeAlpha,
        CompositeAlpha);
}

FLinearColor FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1AdditiveContribution(
    const FLinearColor& PrimarySourceColor,
    const FLinearColor& SecondarySourceColor,
    const float MaterialAlpha,
    const float Crossfade,
    const float PrimaryTextureAlpha,
    const float SecondaryTextureAlpha)
{
    // RF.i64 material flag +8 selects the packed state built at
    // 0x0062DFC3..0x0062DFD4. It submits slot 0 then slot 1 with
    // SRCALPHA/ONE, independently rounded renderer alpha bytes, and packet
    // flags 5. Premultiply both contributions here and return unit opacity so
    // Unreal's single additive draw produces D + S0*A0 + S1*A1.
    const float SafeCrossfade = FMath::IsFinite(Crossfade)
        ? FMath::Clamp(Crossfade, 0.0f, 1.0f)
        : 0.0f;
    const auto SafeUnit = [](const float Value, const float Fallback)
    {
        return FMath::IsFinite(Value)
            ? FMath::Clamp(Value, 0.0f, 1.0f)
            : Fallback;
    };
    const float PrimaryPassAlpha =
        SafeUnit(PrimaryTextureAlpha, 1.0f) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, 1.0f - SafeCrossfade);
    const float SecondaryPassAlpha =
        SafeUnit(SecondaryTextureAlpha, 1.0f) *
        QuantizeOriginalMaterialPassAlpha(MaterialAlpha, SafeCrossfade);
    const FLinearColor SafePrimary(
        SafeUnit(PrimarySourceColor.R, 0.0f),
        SafeUnit(PrimarySourceColor.G, 0.0f),
        SafeUnit(PrimarySourceColor.B, 0.0f),
        1.0f);
    const FLinearColor SafeSecondary(
        SafeUnit(SecondarySourceColor.R, 0.0f),
        SafeUnit(SecondarySourceColor.G, 0.0f),
        SafeUnit(SecondarySourceColor.B, 0.0f),
        1.0f);
    const FLinearColor Contribution =
        SafePrimary * PrimaryPassAlpha +
        SafeSecondary * SecondaryPassAlpha;
    return FLinearColor(Contribution.R, Contribution.G, Contribution.B, 1.0f);
}

bool FRedFactionGraphicsPipelineProfile::TryComputeOriginalReflectionUv(
    const FVector& VertexPosition,
    const FVector& UnitVertexNormal,
    const FVector& ViewPosition,
    FVector2D& OutUv)
{
    OutUv = FVector2D::ZeroVector;
    if (VertexPosition.ContainsNaN() ||
        UnitVertexNormal.ContainsNaN() ||
        ViewPosition.ContainsNaN() ||
        !UnitVertexNormal.IsNormalized())
    {
        return false;
    }

    const FVector ViewVector = (ViewPosition - VertexPosition).GetSafeNormal();
    if (ViewVector.IsNearlyZero())
    {
        return false;
    }

    const FVector ReflectionVector = (
        2.0 * UnitVertexNormal * FVector::DotProduct(UnitVertexNormal, ViewVector) -
        ViewVector).GetSafeNormal();
    if (ReflectionVector.IsNearlyZero())
    {
        return false;
    }

    OutUv.X = 0.5 * (
        FMath::Atan2(ReflectionVector.Z, ReflectionVector.X) / UE_PI + 1.0);
    OutUv.Y = 0.5 * (1.0 - ReflectionVector.Y);
    return !OutUv.ContainsNaN();
}

bool FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
    const float CameraDepthCentimeters,
    const float FogStartCentimeters,
    const float FogEndCentimeters,
    float& OutFogFactor)
{
    OutFogFactor = 0.0f;
    if (!FMath::IsFinite(CameraDepthCentimeters) ||
        !FMath::IsFinite(FogStartCentimeters) ||
        !FMath::IsFinite(FogEndCentimeters) ||
        FogStartCentimeters < 0.0f ||
        FogEndCentimeters <= FogStartCentimeters)
    {
        return false;
    }

    OutFogFactor = FMath::Clamp(
        (CameraDepthCentimeters - FogStartCentimeters) /
            (FogEndCentimeters - FogStartCentimeters),
        0.0f,
        1.0f);
    return true;
}

bool FRedFactionGraphicsPipelineProfile::TryBuildSourceProjectedShadowTraceSegment(
    const FVector& SourceEntityRoot,
    const float SourceRadiusCentimeters,
    FVector& OutTraceStart,
    FVector& OutTraceEnd) const
{
    OutTraceStart = SourceEntityRoot;
    OutTraceEnd = SourceEntityRoot;
    if (!bUseSourceProjectedCharacterShadows ||
        SourceEntityRoot.ContainsNaN() ||
        !FMath::IsFinite(SourceRadiusCentimeters) ||
        SourceRadiusCentimeters <= 0.0f ||
        !FMath::IsFinite(SourceProjectedShadowUpwardExtentRadii) ||
        SourceProjectedShadowUpwardExtentRadii < 0.0f ||
        !FMath::IsFinite(SourceProjectedShadowDownwardExtentRadii) ||
        SourceProjectedShadowDownwardExtentRadii <= 0.0f)
    {
        return false;
    }

    OutTraceStart = SourceEntityRoot +
        FVector::UpVector * SourceRadiusCentimeters * SourceProjectedShadowUpwardExtentRadii;
    OutTraceEnd = SourceEntityRoot -
        FVector::UpVector * SourceRadiusCentimeters * SourceProjectedShadowDownwardExtentRadii;
    return true;
}

URedFactionGraphicsPipelineSettings::URedFactionGraphicsPipelineSettings()
{
    DefaultGraphicsPipeline = ERedFactionGraphicsPipeline::Unreal;
    OriginalGamma = 1.0f;
}

FName URedFactionGraphicsPipelineSettings::GetCategoryName() const
{
    return TEXT("Game");
}

namespace
{
    bool GRedFactionOriginalPBR = false;
    bool GRedFactionUnrealPBR = true;
    bool GRedFactionDismemberment = true;
}

bool URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled()
{
    return GRedFactionDismemberment;
}

void URedFactionGraphicsPipelineSubsystem::SetDismembermentEnabled(const bool bEnabled)
{
    GRedFactionDismemberment = bEnabled;
}

bool URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(
    const ERedFactionGraphicsPipeline Pipeline)
{
    return Pipeline == ERedFactionGraphicsPipeline::Original
        ? GRedFactionOriginalPBR
        : GRedFactionUnrealPBR;
}

void URedFactionGraphicsPipelineSubsystem::SetPBREnabled(const bool bEnabled)
{
    bool& bCurrent = GraphicsPipeline == ERedFactionGraphicsPipeline::Original
        ? GRedFactionOriginalPBR
        : GRedFactionUnrealPBR;
    if (bCurrent == bEnabled)
    {
        return;
    }
    bCurrent = bEnabled;
    UE_LOG(
        LogRedFactionGraphicsPipeline,
        Log,
        TEXT("PBR materials %s for the %s graphics pipeline."),
        bEnabled ? TEXT("on") : TEXT("off"),
        *DescribeGraphicsPipeline(GraphicsPipeline));
    ApplyRedFactionWeaponMetalToggle();
    PBRChanged.Broadcast();
}

// Compares or switches off the reconstructed materials while a level is open.
static TAutoConsoleVariable<int32> CVarLegacyPBREnable(TEXT("r.LegacyPBR.Enable"), 1,
    TEXT("1 uses the library named by -LegacyPBRLibrary for the surfaces it covers, 0 the usual materials."),
    FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
    {
        for (const FWorldContext& Context : GEngine ? GEngine->GetWorldContexts() : TIndirectArray<FWorldContext>())
            if (auto* Subsystem = Context.OwningGameInstance
                    ? Context.OwningGameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
                Subsystem->OnPBRChanged().Broadcast();
    }));

namespace RedFactionFrameRate
{
    TAutoConsoleVariable<float> UnrealFrameRate(TEXT("RF.UnrealFrameRate"), 60.0f,
        TEXT("Frames per second the Unreal look adjusts its resolution for. 0 always renders in full."),
        FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
        {
            for (const FWorldContext& Context : GEngine ? GEngine->GetWorldContexts() : TIndirectArray<FWorldContext>())
            {
                if (const auto* Subsystem = Context.OwningGameInstance
                        ? Context.OwningGameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
                {
                    URedFactionGraphicsPipelineSubsystem::ApplyFrameRateTarget(Subsystem->GetGraphicsPipeline());
                }
            }
        }));

    TAutoConsoleVariable<int32> UnrealPictureLines(TEXT("RF.UnrealPictureLines"), 900,
        TEXT("Height in pixels of the largest 3D picture the Unreal look builds, for a 16:9 screen. Menus and the HUD always use every pixel of the screen. 0 builds the 3D picture for the whole screen."));

    const TCHAR* const PictureName = TEXT("r.SecondaryScreenPercentage.GameViewport");

    // A Retina screen has four times the pixels of a 900-line window. Building
    // the 3D picture for all of them halves the frame rate on an M3 Pro.
    void FitPicture(const FIntPoint Screen)
    {
        IConsoleVariable* Picture = IConsoleManager::Get().FindConsoleVariable(PictureName);
        if (!Picture)
        {
            return;
        }
        const float Percentage = URedFactionGraphicsPipelineSubsystem::ResolvePicturePercentage(
            Screen, UnrealPictureLines.GetValueOnGameThread());
        if (Percentage >= 100.0f)
        {
            Picture->Unset(ECVF_SetByCode);
        }
        else
        {
            Picture->Set(Percentage, ECVF_SetByCode);
        }
    }

    void FitPictureToGame()
    {
        if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
        {
            FitPicture(GEngine->GameViewport->Viewport->GetSizeXY());
        }
    }

    // Only bound while the Unreal look runs at a frame rate target.
    FDelegateHandle ResizeHandle;

    // A value typed into the console keeps precedence over these.
    struct FSetting { const TCHAR* Name; float Value; };
    const FSetting Settings[] =
    {
        {TEXT("r.DynamicRes.OperationMode"), 2.0f},
        {TEXT("r.DynamicRes.MinScreenPercentage"), 50.0f},
        // These look the same as the Cine tier's values, and the time saved goes
        // into a higher resolution: on an M3 Pro 58 to 60 percent instead of 50.
        {TEXT("r.TSR.History.ScreenPercentage"), 100.0f},
        {TEXT("r.TSR.History.UpdateQuality"), 2.0f},
        {TEXT("r.TSR.RejectionAntiAliasingQuality"), 1.0f},
        {TEXT("r.TSR.Resurrection"), 0.0f},
        {TEXT("r.SSR.Quality"), 2.0f},
        {TEXT("r.SSGI.Quality"), 2.0f},
    };
    const TCHAR* const BudgetName = TEXT("r.DynamicRes.FrameTimeBudget");

    // In the headset: everything twice, in 13 ms. What costs most and shows
    // least on a small panel close to the eye goes first.
    const FSetting HeadsetSettings[] =
    {
        {TEXT("t.MaxFPS"), 75.0f},
        {TEXT("r.VSync"), 0.0f},
        {TEXT("r.TSR.History.ScreenPercentage"), 100.0f},
        {TEXT("r.TSR.History.UpdateQuality"), 1.0f},
        {TEXT("r.TSR.RejectionAntiAliasingQuality"), 0.0f},
        {TEXT("r.TSR.Resurrection"), 0.0f},
        {TEXT("r.SSR.Quality"), 0.0f},
        // The engine keeps one screen-space light picture for both eyes.
        {TEXT("r.SSGI.Quality"), 0.0f},
        // All lamps without a shadow in one pass: the same picture, 6 ms less.
        {TEXT("r.UseClusteredDeferredShading_ToBeRemoved"), 1.0f},
        {TEXT("r.TranslucencyLightingVolume.Dim"), 32.0f},
        {TEXT("r.Shadow.Virtual.NonNanite.IncludeInCoarsePages"), 0.0f},
        {TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"), 1.0f},
    };
    const FSetting HeadsetSaving[][4] =
    {
        {{TEXT("r.VolumetricFog"), 0.0f}, {TEXT("r.BloomQuality"), 2.0f}, {TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"), 2.0f}, {TEXT("r.DistanceFieldAO"), 0.0f}},
        // Ray traced shadows stay: the shadow maps that would take their place
        // are drawn anew for every lamp and cost twice as much.
        {{TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice"), 1.0f}, {TEXT("r.VolumetricCloud.ShadowMap"), 0.0f}, {TEXT("r.AntiAliasingMethod"), 2.0f}, {TEXT("r.AmbientOcclusionLevels"), 0.0f}},
    };
    bool bHeadset = false;
    int32 HeadsetLevel = 0;
}

int32 URedFactionGraphicsPipelineSubsystem::GetHeadsetSaving() { return RedFactionFrameRate::HeadsetLevel; }
bool URedFactionGraphicsPipelineSubsystem::IsHeadsetInUse() { return RedFactionFrameRate::bHeadset; }

void URedFactionGraphicsPipelineSubsystem::SetHeadsetInUse(const bool bInUse, const int32 Saving)
{
    using namespace RedFactionFrameRate;
    if (bHeadset != bInUse)
    {
        // The engine writes its notes for developers across both eyes.
        static bool bMessages = true;
        if (bInUse) bMessages = GAreScreenMessagesEnabled;
        GAreScreenMessagesEnabled = bInUse ? false : bMessages;
    }
    bHeadset = bInUse;
    HeadsetLevel = bInUse ? FMath::Clamp(Saving, 0, static_cast<int32>(UE_ARRAY_COUNT(HeadsetSaving))) : 0;
    ERedFactionGraphicsPipeline Pipeline = ERedFactionGraphicsPipeline::Original;
    for (const FWorldContext& Context : GEngine ? GEngine->GetWorldContexts() : TIndirectArray<FWorldContext>())
        if (const auto* Subsystem = Context.OwningGameInstance
                ? Context.OwningGameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>() : nullptr)
            Pipeline = Subsystem->GetGraphicsPipeline();
    ApplyFrameRateTarget(Pipeline);
}

void URedFactionGraphicsPipelineSubsystem::ClearFrameRateTarget()
{
    IConsoleManager& Console = IConsoleManager::Get();
    for (const RedFactionFrameRate::FSetting& Setting : RedFactionFrameRate::Settings)
    {
        if (IConsoleVariable* Variable = Console.FindConsoleVariable(Setting.Name)) Variable->Unset(ECVF_SetByCode);
    }
    const auto Forget = [&Console](const RedFactionFrameRate::FSetting& Setting)
    {
        if (IConsoleVariable* Variable = Console.FindConsoleVariable(Setting.Name)) Variable->Unset(ECVF_SetByCode);
    };
    for (const auto& Setting : RedFactionFrameRate::HeadsetSettings) Forget(Setting);
    for (const auto& Level : RedFactionFrameRate::HeadsetSaving) for (const auto& Setting : Level) Forget(Setting);
    if (IConsoleVariable* Budget = Console.FindConsoleVariable(RedFactionFrameRate::BudgetName)) Budget->Unset(ECVF_SetByCode);
    if (IConsoleVariable* Picture = Console.FindConsoleVariable(RedFactionFrameRate::PictureName)) Picture->Unset(ECVF_SetByCode);
    FViewport::ViewportResizedEvent.Remove(RedFactionFrameRate::ResizeHandle);
    RedFactionFrameRate::ResizeHandle.Reset();
    RedFactionFrameRate::UnrealPictureLines->SetOnChangedCallback(FConsoleVariableDelegate());
}

float URedFactionGraphicsPipelineSubsystem::ResolvePicturePercentage(const FIntPoint Screen, const int32 Lines)
{
    if (Lines <= 0 || Screen.X <= 0 || Screen.Y <= 0)
    {
        return 100.0f;
    }
    const double Allowed = FMath::Square(static_cast<double>(FMath::Max(Lines, 360))) * 16.0 / 9.0;
    const double Percentage = 100.0 * FMath::Sqrt(Allowed / (static_cast<double>(Screen.X) * Screen.Y));
    return static_cast<float>(FMath::Clamp(Percentage, 25.0, 100.0));
}

void URedFactionGraphicsPipelineSubsystem::ApplyFrameRateTarget(const ERedFactionGraphicsPipeline Pipeline)
{
    ClearFrameRateTarget();
    if (RedFactionFrameRate::bHeadset)
    {
        // The headset's own governor sizes the picture.
        const auto Use = [](const RedFactionFrameRate::FSetting& Setting)
        {
            if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Setting.Name)) Variable->Set(Setting.Value, ECVF_SetByCode);
        };
        for (const auto& Setting : RedFactionFrameRate::HeadsetSettings) Use(Setting);
        for (int32 Level = 0; Level < RedFactionFrameRate::HeadsetLevel; ++Level)
            for (const auto& Setting : RedFactionFrameRate::HeadsetSaving[Level]) Use(Setting);
        return;
    }
    const float FrameRate = RedFactionFrameRate::UnrealFrameRate.GetValueOnGameThread();
    if (Pipeline != ERedFactionGraphicsPipeline::Unreal || !FMath::IsFinite(FrameRate) || FrameRate <= 0.0f)
    {
        return;
    }
    IConsoleManager& Console = IConsoleManager::Get();
    for (const RedFactionFrameRate::FSetting& Setting : RedFactionFrameRate::Settings)
    {
        if (IConsoleVariable* Variable = Console.FindConsoleVariable(Setting.Name)) Variable->Set(Setting.Value, ECVF_SetByCode);
    }
    if (IConsoleVariable* Budget = Console.FindConsoleVariable(RedFactionFrameRate::BudgetName))
        Budget->Set(1000.0f / FMath::Clamp(FrameRate, 20.0f, 240.0f), ECVF_SetByCode);
    RedFactionFrameRate::ResizeHandle = FViewport::ViewportResizedEvent.AddLambda([](FViewport* Viewport, uint32)
    {
        if (GEngine && GEngine->GameViewport && Viewport && Viewport == GEngine->GameViewport->Viewport)
        {
            RedFactionFrameRate::FitPicture(Viewport->GetSizeXY());
        }
    });
    RedFactionFrameRate::UnrealPictureLines->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda(
        [](IConsoleVariable*) { RedFactionFrameRate::FitPictureToGame(); }));
    RedFactionFrameRate::FitPictureToGame();
}

void URedFactionGraphicsPipelineSubsystem::Deinitialize()
{
    ClearFrameRateTarget();
    Super::Deinitialize();
}

void URedFactionGraphicsPipelineSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    GRedFactionOriginalPBR = false;
    GRedFactionUnrealPBR = true;
    FRedFactionSky::ResetFromCommandLine();
    FRedFactionUnrealAudio::ResetFromCommandLine();
    FRedFactionMuzzleBlast::ResetFromCommandLine();
    FString CommandLineDismemberment;
    FParse::Value(FCommandLine::Get(), TEXT("RFDismemberment="), CommandLineDismemberment);
    GRedFactionDismemberment = !CommandLineDismemberment.Equals(TEXT("Off"), ESearchCase::IgnoreCase);
    FString CommandLinePBR;
    if (FParse::Value(FCommandLine::Get(), TEXT("RFPBR="), CommandLinePBR))
    {
        if (CommandLinePBR.Equals(TEXT("On"), ESearchCase::IgnoreCase) ||
            CommandLinePBR.Equals(TEXT("Off"), ESearchCase::IgnoreCase))
        {
            GRedFactionOriginalPBR = GRedFactionUnrealPBR =
                CommandLinePBR.Equals(TEXT("On"), ESearchCase::IgnoreCase);
        }
        else
        {
            UE_LOG(
                LogRedFactionGraphicsPipeline,
                Warning,
                TEXT("Ignoring unknown -RFPBR value '%s'; expected On or Off."),
                *CommandLinePBR);
        }
    }

    if (const URedFactionGraphicsPipelineSettings* Settings =
            GetDefault<URedFactionGraphicsPipelineSettings>())
    {
        GraphicsPipeline = Settings->DefaultGraphicsPipeline;
        OriginalGamma = FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(
            Settings->OriginalGamma);
    }

    float CommandLineGamma = 0.0f;
    if (FParse::Value(FCommandLine::Get(), TEXT("RFOriginalGamma="), CommandLineGamma))
    {
        OriginalGamma = FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(
            CommandLineGamma);
    }

    FString CommandLinePipeline;
    if (FParse::Value(
            FCommandLine::Get(),
            TEXT("RFGraphicsPipeline="),
            CommandLinePipeline))
    {
        CommandLinePipeline.TrimStartAndEndInline();
        if (CommandLinePipeline.Equals(TEXT("Original"), ESearchCase::IgnoreCase))
        {
            GraphicsPipeline = ERedFactionGraphicsPipeline::Original;
        }
        else if (CommandLinePipeline.Equals(TEXT("Unreal"), ESearchCase::IgnoreCase))
        {
            GraphicsPipeline = ERedFactionGraphicsPipeline::Unreal;
        }
        else
        {
            UE_LOG(
                LogRedFactionGraphicsPipeline,
                Warning,
                TEXT("Ignoring unknown -RFGraphicsPipeline value '%s'; expected Original or Unreal."),
                *CommandLinePipeline);
        }
    }

    UE_LOG(
        LogRedFactionGraphicsPipeline,
        Log,
        TEXT("Initialized Red Faction graphics pipeline: %s (Original gamma %.2f)."),
        *DescribeGraphicsPipeline(GraphicsPipeline),
        OriginalGamma);
    ApplyFrameRateTarget(GraphicsPipeline);
    if (GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal)
    {
        UE_LOG(LogRedFactionGraphicsPipeline, Log, TEXT("Unreal imported-world lighting capability: %s."),
            FRedFactionModernLightingPolicy::ForRuntime(true).Describe());
    }
}

void URedFactionGraphicsPipelineSubsystem::SetOriginalGamma(const float NewGamma)
{
    const float ClampedGamma = FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(NewGamma);
    if (FMath::IsNearlyEqual(OriginalGamma, ClampedGamma))
    {
        return;
    }

    OriginalGamma = ClampedGamma;
    UE_LOG(
        LogRedFactionGraphicsPipeline,
        Log,
        TEXT("Selected Red Faction Original gamma: %.2f."),
        OriginalGamma);
    OriginalGammaChanged.Broadcast(OriginalGamma);
}

void URedFactionGraphicsPipelineSubsystem::SetGraphicsPipeline(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    if (GraphicsPipeline == NewPipeline)
    {
        return;
    }

    GraphicsPipeline = NewPipeline;
    UE_LOG(
        LogRedFactionGraphicsPipeline,
        Log,
        TEXT("Selected Red Faction graphics pipeline: %s."),
        *DescribeGraphicsPipeline(GraphicsPipeline));
    ApplyFrameRateTarget(GraphicsPipeline);
    if (GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal)
    {
        UE_LOG(LogRedFactionGraphicsPipeline, Log, TEXT("Unreal imported-world lighting capability: %s."),
            FRedFactionModernLightingPolicy::ForRuntime(true).Describe());
    }
    GraphicsPipelineChanged.Broadcast(GraphicsPipeline);
}

ERedFactionGraphicsPipeline URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (const URedFactionGraphicsPipelineSubsystem* Subsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()
            : nullptr)
    {
        return Subsystem->GetGraphicsPipeline();
    }

    if (const URedFactionGraphicsPipelineSettings* Settings =
            GetDefault<URedFactionGraphicsPipelineSettings>())
    {
        return Settings->DefaultGraphicsPipeline;
    }

    return ERedFactionGraphicsPipeline::Unreal;
}

float URedFactionGraphicsPipelineSubsystem::ResolveOriginalGamma(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (const URedFactionGraphicsPipelineSubsystem* Subsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()
            : nullptr)
    {
        return Subsystem->GetOriginalGamma();
    }

    if (const URedFactionGraphicsPipelineSettings* Settings =
            GetDefault<URedFactionGraphicsPipelineSettings>())
    {
        return FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(
            Settings->OriginalGamma);
    }

    return 1.0f;
}

FString URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
    const ERedFactionGraphicsPipeline Pipeline)
{
    return Pipeline == ERedFactionGraphicsPipeline::Original
        ? TEXT("Original")
        : TEXT("Unreal");
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionFrameRateTargetTest,
    "UnrealRed.Graphics.FrameRateTarget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionFrameRateTargetTest::RunTest(const FString& Parameters)
{
    IConsoleManager& Console = IConsoleManager::Get();
    IConsoleVariable* Mode = Console.FindConsoleVariable(TEXT("r.DynamicRes.OperationMode"));
    IConsoleVariable* Budget = Console.FindConsoleVariable(TEXT("r.DynamicRes.FrameTimeBudget"));
    IConsoleVariable* Rate = Console.FindConsoleVariable(TEXT("RF.UnrealFrameRate"));
    if (!TestTrue(TEXT("The resolution controls exist"), Mode && Budget && Rate)) return false;
    URedFactionGraphicsPipelineSubsystem::ClearFrameRateTarget();
    const int32 FullMode = Mode->GetInt();
    const float FullBudget = Budget->GetFloat();
    const FString OldRate = Rate->GetString();
    TestNotEqual(TEXT("Nothing adjusts the resolution by itself"), FullMode, 2);
    using FGraphics = URedFactionGraphicsPipelineSubsystem;
    TestEqual(TEXT("A 900-line window keeps every pixel"), FGraphics::ResolvePicturePercentage({1600, 900}, 900), 100.0f);
    TestEqual(TEXT("A small window keeps every pixel"), FGraphics::ResolvePicturePercentage({640, 480}, 900), 100.0f);
    TestEqual(TEXT("A screen twice as fine builds the same picture"), FGraphics::ResolvePicturePercentage({3200, 1800}, 900), 50.0f, 0.01f);
    TestEqual(TEXT("The limit can be turned off"), FGraphics::ResolvePicturePercentage({3200, 1800}, 0), 100.0f);
    TestEqual(TEXT("A window without a size is left alone"), FGraphics::ResolvePicturePercentage({0, 0}, 900), 100.0f);
    TestEqual(TEXT("The Unreal look aims for 60 frames per second"), Rate->GetFloat(), 60.0f);

    UGameInstance* Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UWorld* World = Instance->GetWorld();
    if (auto* Subsystem = Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
    {
        Subsystem->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
        TestEqual(TEXT("Original renders in full"), Mode->GetInt(), FullMode);
        TestEqual(TEXT("Original leaves the budget alone"), Budget->GetFloat(), FullBudget);
        Subsystem->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
        TestEqual(TEXT("Unreal adjusts its resolution"), Mode->GetInt(), 2);
        TestEqual(TEXT("Unreal has one sixtieth of a second"), Budget->GetFloat(), 1000.0f / 60.0f, 0.01f);
        Rate->Set(30.0f, ECVF_SetByConsole);
        TestEqual(TEXT("Another frame rate applies at once"), Budget->GetFloat(), 1000.0f / 30.0f, 0.01f);
        Rate->Set(0.0f, ECVF_SetByConsole);
        TestEqual(TEXT("No frame rate means full resolution"), Mode->GetInt(), FullMode);
        Rate->Set(*OldRate, ECVF_SetByConsole);
        TestEqual(TEXT("The frame rate can be turned on again"), Mode->GetInt(), 2);
    }
    else
    {
        AddError(TEXT("The game instance has no graphics pipeline."));
    }
    Instance->Shutdown();
    if (World)
    {
        World->DestroyWorld(true);
        GEngine->DestroyWorldContext(World);
    }
    TestEqual(TEXT("Leaving the game restores full resolution"), Mode->GetInt(), FullMode);
    TestEqual(TEXT("Leaving the game restores the budget"), Budget->GetFloat(), FullBudget);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionModernLightingCapabilitiesTest,
    "UnrealRed.Graphics.ModernLightingCapabilities",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionModernLightingCapabilitiesTest::RunTest(const FString& Parameters)
{
    // Every missing prerequisite must fall back, including inline-only RT devices.
    for (uint32 Mask = 0; Mask < 128; ++Mask)
    {
        FRedFactionModernLightingCapabilities Capabilities;
        Capabilities.bSupportsLumen = (Mask & 1) != 0;
        Capabilities.bRayTracingEnabled = (Mask & 2) != 0;
        Capabilities.bLumenHardwareTracingEnabled = (Mask & 4) != 0;
        Capabilities.bRayGenerationSupported = (Mask & 8) != 0;
        Capabilities.bProceduralMeshesIncluded = (Mask & 16) != 0;
        Capabilities.bHardwareGiPassEnabled = (Mask & 32) != 0;
        Capabilities.bHardwareReflectionPassEnabled = (Mask & 64) != 0;
        const bool bHardwareAvailable = Mask == 127;
        const FRedFactionModernLightingPolicy Enabled = FRedFactionModernLightingPolicy::Resolve(true, Capabilities);
        const FRedFactionModernLightingPolicy Disabled = FRedFactionModernLightingPolicy::Resolve(false, Capabilities);
        TestEqual(FString::Printf(TEXT("Capability mask %u GI"), Mask), Enabled.GlobalIllumination,
            bHardwareAvailable ? EDynamicGlobalIlluminationMethod::Lumen : EDynamicGlobalIlluminationMethod::ScreenSpace);
        TestEqual(FString::Printf(TEXT("Capability mask %u reflections"), Mask), Enabled.Reflections,
            bHardwareAvailable ? EReflectionMethod::Lumen : EReflectionMethod::ScreenSpace);
        FPostProcessSettings Settings;
        // Seed the opposite state to catch stale hit-lighting overrides on transitions.
        Settings.bOverride_LumenRayLightingMode = !bHardwareAvailable;
        Settings.LumenRayLightingMode = ELumenRayLightingModeOverride::SurfaceCache;
        Enabled.ApplyTo(Settings);
        TestEqual(TEXT("Actual postprocess GI matches selected backend"), Settings.DynamicGlobalIlluminationMethod.GetValue(), Enabled.GlobalIllumination);
        TestEqual(TEXT("Actual postprocess reflection backend"), Settings.ReflectionMethod.GetValue(), Enabled.Reflections);
        TestEqual(TEXT("Hit-lighting override follows full hardware support"), bool(Settings.bOverride_LumenRayLightingMode), bHardwareAvailable);
        TestEqual(TEXT("Procedural surfaces shade primary GI and reflection hits"), Settings.LumenRayLightingMode,
            bHardwareAvailable ? ELumenRayLightingModeOverride::HitLighting : ELumenRayLightingModeOverride::Default);
        Disabled.ApplyTo(Settings);
        TestEqual(TEXT("Disabled GI is respected on every device"), Settings.DynamicGlobalIlluminationMethod.GetValue(), EDynamicGlobalIlluminationMethod::None);
        TestEqual(TEXT("Disabled modern GI retains SSR"), Settings.ReflectionMethod.GetValue(), EReflectionMethod::ScreenSpace);
        TestFalse(TEXT("Disabling clears previous hit-lighting override"), Settings.bOverride_LumenRayLightingMode);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionDecodedLightAttenuationTest,
    "UnrealRed.Lighting.DecodedAttenuationCurves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionDecodedLightAttenuationTest::RunTest(const FString& Parameters)
{
    constexpr float Range = 100.0f;
    constexpr float HalfDistance = 50.0f;
    const auto TestDecodedCurve = [this, Range](
        const TCHAR* Label,
        const ERedFactionNonWorldLightAttenuationCurve Curve,
        const float Distance,
        const float Expected)
    {
        float Actual = 0.0f;
        const bool bDecoded = FRedFactionLevelLight::TryEvaluateNonWorldAttenuation(
            Curve,
            Distance,
            Range,
            Actual);
        TestTrue(FString::Printf(TEXT("%s is a decoded curve"), Label), bDecoded);
        TestTrue(
            FString::Printf(TEXT("%s matches RF.exe"), Label),
            FMath::IsNearlyEqual(Actual, Expected, 0.0001f));
    };
    TestDecodedCurve(TEXT("Selector 0 linear remaining range"), ERedFactionNonWorldLightAttenuationCurve::Linear, HalfDistance, 0.5f);
    TestDecodedCurve(TEXT("Selector 1 squared remaining range"), ERedFactionNonWorldLightAttenuationCurve::Squared, HalfDistance, 0.25f);
    TestDecodedCurve(TEXT("Selector 2 cosine range"), ERedFactionNonWorldLightAttenuationCurve::Cosine, HalfDistance, 0.70710678f);
    TestDecodedCurve(TEXT("Selector 3 square-root remaining range"), ERedFactionNonWorldLightAttenuationCurve::SquareRoot, HalfDistance, 0.70710678f);
    TestDecodedCurve(TEXT("Cosine curve at authored range"), ERedFactionNonWorldLightAttenuationCurve::Cosine, Range, 0.0f);
    TestEqual(
        TEXT("Out-of-range selectors remain explicitly unknown"),
        FRedFactionLevelLight::DecodeNonWorldAttenuationCurve(4),
        ERedFactionNonWorldLightAttenuationCurve::Unknown);
    TestEqual(
        TEXT("Negative selectors remain explicitly unknown"),
        FRedFactionLevelLight::DecodeNonWorldAttenuationCurve(-1),
        ERedFactionNonWorldLightAttenuationCurve::Unknown);
    float InvalidAttenuation = 1.0f;
    TestFalse(
        TEXT("Unknown selectors cannot silently become black-light policy"),
        FRedFactionLevelLight::TryEvaluateNonWorldAttenuation(
            ERedFactionNonWorldLightAttenuationCurve::Unknown,
            HalfDistance,
            Range,
            InvalidAttenuation));

    struct FCompatibilityCurveFit
    {
        ERedFactionNonWorldLightAttenuationCurve Curve;
        float MaximumAllowedError;
    };
    const FCompatibilityCurveFit CompatibilityCurveFits[] = {
        {ERedFactionNonWorldLightAttenuationCurve::Linear, 0.111f},
        {ERedFactionNonWorldLightAttenuationCurve::Squared, 0.129f},
        {ERedFactionNonWorldLightAttenuationCurve::Cosine, 0.011f},
        {ERedFactionNonWorldLightAttenuationCurve::SquareRoot, 0.089f}};
    for (const FCompatibilityCurveFit& CurveFit : CompatibilityCurveFits)
    {
        const float FittedExponent =
            FRedFactionLevelLight::ResolveUnrealCompatibilityFalloffExponent(
                CurveFit.Curve);
        float MaximumFittedError = 0.0f;
        float MaximumLegacyError = 0.0f;
        for (int32 SampleIndex = 0; SampleIndex <= 256; ++SampleIndex)
        {
            const float NormalizedDistance = static_cast<float>(SampleIndex) / 256.0f;
            float RetailAttenuation = 0.0f;
            TestTrue(
                TEXT("Every fitted compatibility sample has a decoded RF reference"),
                FRedFactionLevelLight::TryEvaluateNonWorldAttenuation(
                    CurveFit.Curve,
                    NormalizedDistance,
                    1.0f,
                    RetailAttenuation));
            const float UnrealRadialMask = 1.0f - FMath::Square(NormalizedDistance);
            const float FittedAttenuation = FMath::Pow(UnrealRadialMask, FittedExponent);
            MaximumFittedError = FMath::Max(
                MaximumFittedError,
                FMath::Abs(FittedAttenuation - RetailAttenuation));
            MaximumLegacyError = FMath::Max(
                MaximumLegacyError,
                FMath::Abs(UnrealRadialMask - RetailAttenuation));
        }
        TestTrue(
            TEXT("The decoded selector fit remains within its verified maximum-error bound"),
            MaximumFittedError <= CurveFit.MaximumAllowedError);
        TestTrue(
            TEXT("The decoded selector fit improves on the former exponent-1 compatibility light"),
            MaximumFittedError < MaximumLegacyError);
    }
    TestTrue(
        TEXT("Unknown attenuation keeps the prior exponent-1 compatibility fallback"),
        FMath::IsNearlyEqual(
            FRedFactionLevelLight::ResolveUnrealCompatibilityFalloffExponent(
                ERedFactionNonWorldLightAttenuationCurve::Unknown),
            1.0f));

    FRedFactionLevelLight SpotLight;
    SpotLight.bSpotLight = true;
    SpotLight.SpotNonWorldDistanceScaleParameter = 0.5f;
    float EffectiveDistance = 0.0f;
    TestTrue(
        TEXT("Spot slot 3 applies the decoded (1 - parameter) distance scale"),
        SpotLight.TryGetEffectiveNonWorldDistanceSourceUnits(80.0f, EffectiveDistance) &&
            FMath::IsNearlyEqual(EffectiveDistance, 40.0f));
    SpotLight.SpotNonWorldDistanceScaleParameter = 1.0f;
    TestTrue(
        TEXT("Spot slot 3 value 1 collapses non-world radial distance to zero"),
        SpotLight.TryGetEffectiveNonWorldDistanceSourceUnits(80.0f, EffectiveDistance) &&
            FMath::IsNearlyZero(EffectiveDistance));
    SpotLight.SpotNonWorldDistanceScaleParameter = 1.1f;
    TestTrue(
        TEXT("Out-of-range spot slot 3 values keep the raw decoded formula instead of being clamped"),
        SpotLight.TryGetEffectiveNonWorldDistanceSourceUnits(80.0f, EffectiveDistance) &&
            FMath::IsNearlyEqual(EffectiveDistance, -8.0f, 0.001f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalLinearFogMathTest,
    "UnrealRed.Graphics.OriginalLinearFogMath",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalLinearFogMathTest::RunTest(const FString& Parameters)
{
    float FogFactor = -1.0f;
    TestTrue(
        TEXT("A positive RF fog interval is usable"),
        FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
            1000.0f,
            1000.0f,
            5000.0f,
            FogFactor));
    TestTrue(TEXT("Fog starts with source color fully visible"), FMath::IsNearlyZero(FogFactor));

    TestTrue(
        TEXT("The midpoint of RF linear fog is one half"),
        FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
            3000.0f,
            1000.0f,
            5000.0f,
            FogFactor));
    TestTrue(TEXT("RF fog midpoint evaluates exactly"), FMath::IsNearlyEqual(FogFactor, 0.5f));

    TestTrue(
        TEXT("A zero fog start is valid in the decoded front end"),
        FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
            5000.0f,
            0.0f,
            5000.0f,
            FogFactor));
    TestTrue(TEXT("Fog reaches source fog color at the end plane"), FMath::IsNearlyEqual(FogFactor, 1.0f));

    TestTrue(
        TEXT("Fog clamps beyond the end plane"),
        FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
            9000.0f,
            1000.0f,
            5000.0f,
            FogFactor));
    TestTrue(TEXT("Fog remains fully applied beyond the end plane"), FMath::IsNearlyEqual(FogFactor, 1.0f));

    TestFalse(
        TEXT("A degenerate interval accepted by RF state storage is not divided by zero"),
        FRedFactionGraphicsPipelineProfile::TryEvaluateOriginalLinearFogFactor(
            1000.0f,
            1000.0f,
            1000.0f,
            FogFactor));
    TestTrue(TEXT("An unusable fog interval leaves a deterministic zero factor"), FMath::IsNearlyZero(FogFactor));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalGammaRampMathTest,
    "UnrealRed.Graphics.OriginalGammaRampMath",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalGammaRampMathTest::RunTest(const FString& Parameters)
{
    TestTrue(
        TEXT("RF gamma clamps to the retail lower bound"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(0.1f),
            0.7f));
    TestTrue(
        TEXT("RF gamma clamps to the retail upper bound"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::ClampOriginalGamma(4.0f),
            2.2f));
    TestEqual(
        TEXT("Neutral RF gamma preserves an 8-bit midpoint"),
        FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(128, 1.0f),
        static_cast<uint8>(128));
    TestEqual(
        TEXT("Retail gamma 2.2 uses pow(input, 1/gamma) and truncates to a byte"),
        FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(128, 2.2f),
        static_cast<uint8>(186));
    TestEqual(
        TEXT("Retail gamma 0.7 uses the same decoded LUT equation"),
        FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(128, 0.7f),
        static_cast<uint8>(95));
    TestEqual(
        TEXT("RF gamma keeps black at the ramp origin"),
        FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(0, 2.2f),
        static_cast<uint8>(0));
    TestEqual(
        TEXT("RF gamma keeps white at the ramp endpoint"),
        FRedFactionGraphicsPipelineProfile::EvaluateOriginalGammaRampByte(255, 0.7f),
        static_cast<uint8>(255));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGraphicsPipelineProfileTest,
    "UnrealRed.Graphics.PipelineProfiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGraphicsPipelineProfileTest::RunTest(const FString& Parameters)
{
    const FRedFactionGraphicsPipelineProfile Original =
        FRedFactionGraphicsPipelineProfile::ForPipeline(ERedFactionGraphicsPipeline::Original);
    const FRedFactionGraphicsPipelineProfile Unreal =
        FRedFactionGraphicsPipelineProfile::ForPipeline(ERedFactionGraphicsPipeline::Unreal);

#if PLATFORM_MAC
    const auto TestDisabledMacLightingCVar = [this](const TCHAR* Name)
    {
        const IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(Name);
        TestNotNull(FString::Printf(TEXT("Mac lighting CVar %s exists"), Name), ConsoleVariable);
        if (ConsoleVariable)
        {
            TestEqual(
                FString::Printf(TEXT("Mac lighting CVar %s is disabled by the active device profile"), Name),
                ConsoleVariable->GetInt(),
                0);
        }
    };
    TestDisabledMacLightingCVar(TEXT("r.MegaLights.Allowed"));
    TestDisabledMacLightingCVar(TEXT("r.MegaLights.EnableForProject"));
    TestDisabledMacLightingCVar(TEXT("r.MegaLights.HardwareRayTracing"));
    TestDisabledMacLightingCVar(TEXT("r.MegaLights.HardwareRayTracing.Inline"));
    TestDisabledMacLightingCVar(TEXT("r.MegaLights.DefaultShadowMethod"));

    const IConsoleVariable* SsrTemporal =
        IConsoleManager::Get().FindConsoleVariable(TEXT("r.SSR.Temporal"));
    TestNotNull(
        TEXT("Mac temporal screen-space reflection CVar exists"),
        SsrTemporal);
    if (SsrTemporal)
    {
        TestEqual(
            TEXT("The Mac device profile stabilizes Unreal screen-space reflections over time"),
            SsrTemporal->GetInt(),
            1);
    }

    int32 HighScreenSpaceGiQuality = 0;
    int32 CineScreenSpaceGiQuality = 0;
    TestTrue(
        TEXT("High effects scalability owns an explicit Unreal screen-space GI quality"),
        GConfig && GConfig->GetInt(
            TEXT("EffectsQuality@3"),
            TEXT("r.SSGI.Quality"),
            HighScreenSpaceGiQuality,
            GScalabilityIni));
    TestTrue(
        TEXT("Cine effects scalability owns an explicit Unreal screen-space GI quality"),
        GConfig && GConfig->GetInt(
            TEXT("EffectsQuality@Cine"),
            TEXT("r.SSGI.Quality"),
            CineScreenSpaceGiQuality,
            GScalabilityIni));
    TestEqual(
        TEXT("High Unreal screen-space GI selects UE's 32-ray quality permutation"),
        HighScreenSpaceGiQuality,
        4);
    TestEqual(
        TEXT("Cine Unreal screen-space GI retains UE's 32-ray quality permutation"),
        CineScreenSpaceGiQuality,
        4);

    struct FVolumetricFogScalabilityPolicy
    {
        int32 GridPixelSize = 0;
        int32 GridSizeZ = 0;
        int32 HistoryMissSupersampleCount = 0;
        int32 TemporalReprojection = 0;
        int32 Jitter = 0;
        float HistoryWeight = 0.0f;
        float LightSoftFading = 0.0f;
    };
    const auto ReadVolumetricFogPolicy = [this](
        const TCHAR* Section,
        FVolumetricFogScalabilityPolicy& OutPolicy)
    {
        const bool bReadAllValues = GConfig &&
            GConfig->GetInt(
                Section,
                TEXT("r.VolumetricFog.GridPixelSize"),
                OutPolicy.GridPixelSize,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.VolumetricFog.GridSizeZ"),
                OutPolicy.GridSizeZ,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.VolumetricFog.HistoryMissSupersampleCount"),
                OutPolicy.HistoryMissSupersampleCount,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.VolumetricFog.TemporalReprojection"),
                OutPolicy.TemporalReprojection,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.VolumetricFog.Jitter"),
                OutPolicy.Jitter,
                GScalabilityIni) &&
            GConfig->GetFloat(
                Section,
                TEXT("r.VolumetricFog.HistoryWeight"),
                OutPolicy.HistoryWeight,
                GScalabilityIni) &&
            GConfig->GetFloat(
                Section,
                TEXT("r.VolumetricFog.LightSoftFading"),
                OutPolicy.LightSoftFading,
                GScalabilityIni);
        TestTrue(
            FString::Printf(
                TEXT("%s owns a complete Unreal volumetric-fog quality policy"),
                Section),
            bReadAllValues);
        return bReadAllValues;
    };
    FVolumetricFogScalabilityPolicy HighVolumetricFog;
    FVolumetricFogScalabilityPolicy CineVolumetricFog;
    ReadVolumetricFogPolicy(
        TEXT("ShadowQuality@3"),
        HighVolumetricFog);
    ReadVolumetricFogPolicy(
        TEXT("ShadowQuality@Cine"),
        CineVolumetricFog);
    TestTrue(
        TEXT("High Unreal fog uses a coarser froxel grid than Cine"),
        HighVolumetricFog.GridPixelSize == 12 &&
            HighVolumetricFog.GridSizeZ == 96);
    TestEqual(
        TEXT("High Unreal fog bounds camera-cut recovery sampling"),
        HighVolumetricFog.HistoryMissSupersampleCount,
        4);
    TestTrue(
        TEXT("High Unreal fog retains jittered temporal supersampling with a responsive history weight"),
        HighVolumetricFog.TemporalReprojection == 1 &&
            HighVolumetricFog.Jitter == 1 &&
            FMath::IsNearlyEqual(
                HighVolumetricFog.HistoryWeight,
                0.85f));
    TestTrue(
        TEXT("High Unreal spot-light shafts soften their transition across one froxel"),
        FMath::IsNearlyEqual(
            HighVolumetricFog.LightSoftFading,
            1.0f));
    TestTrue(
        TEXT("Cine Unreal fog uses the 8-pixel by 128-slice froxel grid"),
        CineVolumetricFog.GridPixelSize == 8 &&
            CineVolumetricFog.GridSizeZ == 128);
    TestTrue(
        TEXT("Cine Unreal fog bounds history recovery and keeps the stable soft-edge policy"),
        CineVolumetricFog.HistoryMissSupersampleCount == 4 &&
            CineVolumetricFog.TemporalReprojection == 1 &&
            CineVolumetricFog.Jitter == 1 &&
            FMath::IsNearlyEqual(
                CineVolumetricFog.HistoryWeight,
                0.85f) &&
            FMath::IsNearlyEqual(
                CineVolumetricFog.LightSoftFading,
                1.0f));

    bool bMacTargetRayTracingEnabled = true;
    TestTrue(
        TEXT("The Mac target owns an explicit ray-tracing build policy"),
        GConfig && GConfig->GetBool(
            TEXT("/Script/MacTargetPlatform.MacTargetSettings"),
            TEXT("bEnableRayTracing"),
            bMacTargetRayTracingEnabled,
            GEngineIni));
    TestTrue(
        TEXT("The Mac target compiles Metal ray-tracing support for M3-class hardware lighting"),
        bMacTargetRayTracingEnabled);
#endif

    struct FGtaoScalabilityPolicy
    {
        int32 Method = 0;
        int32 UseNormals = 0;
        int32 Downsample = 0;
        int32 NumAngles = 0;
        int32 SpatialFilter = 0;
        int32 TemporalFilter = 0;
        int32 Upsample = 0;
        int32 FilterWidth = 0;
    };
    const auto ReadGtaoPolicy = [this](
        const TCHAR* Section,
        FGtaoScalabilityPolicy& OutPolicy)
    {
        const bool bReadAllValues = GConfig &&
            GConfig->GetInt(
                Section,
                TEXT("r.AmbientOcclusion.Method"),
                OutPolicy.Method,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.UseNormals"),
                OutPolicy.UseNormals,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.Downsample"),
                OutPolicy.Downsample,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.NumAngles"),
                OutPolicy.NumAngles,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.SpatialFilter"),
                OutPolicy.SpatialFilter,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.TemporalFilter"),
                OutPolicy.TemporalFilter,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.Upsample"),
                OutPolicy.Upsample,
                GScalabilityIni) &&
            GConfig->GetInt(
                Section,
                TEXT("r.GTAO.FilterWidth"),
                OutPolicy.FilterWidth,
                GScalabilityIni);
        TestTrue(
            FString::Printf(
                TEXT("%s owns a complete Unreal GTAO quality policy"),
                Section),
            bReadAllValues);
        return bReadAllValues;
    };
    FGtaoScalabilityPolicy HighGtao;
    FGtaoScalabilityPolicy CineGtao;
    ReadGtaoPolicy(TEXT("PostProcessQuality@3"), HighGtao);
    ReadGtaoPolicy(TEXT("PostProcessQuality@Cine"), CineGtao);
    TestTrue(
        TEXT("High Unreal AO selects full-resolution normal-aware GTAO"),
        HighGtao.Method == 1 &&
            HighGtao.UseNormals == 1 &&
            HighGtao.Downsample == 0);
    TestTrue(
        TEXT("High Unreal GTAO doubles UE's default angular coverage"),
        HighGtao.NumAngles == 4);
    TestTrue(
        TEXT("High Unreal GTAO retains spatial, temporal, and depth-aware filtering"),
        HighGtao.SpatialFilter == 1 &&
            HighGtao.TemporalFilter == 1 &&
            HighGtao.Upsample == 1 &&
            HighGtao.FilterWidth == 5);
    TestTrue(
        TEXT("Cine Unreal AO keeps the full-resolution normal-aware filter policy"),
        CineGtao.Method == 1 &&
            CineGtao.UseNormals == 1 &&
            CineGtao.Downsample == 0 &&
            CineGtao.SpatialFilter == 1 &&
            CineGtao.TemporalFilter == 1 &&
            CineGtao.Upsample == 1 &&
            CineGtao.FilterWidth == 5);
    TestEqual(
        TEXT("Cine Unreal GTAO raises angular coverage above UE's stock Cine value"),
        CineGtao.NumAngles,
        6);

    TestTrue(TEXT("Original preserves baked RF lightmaps as emissive shading"), Original.bUseSourceLightmapsAsEmissive);
    TestTrue(TEXT("Original adds decoded runtime lights over baked source shading"), Original.bAddDynamicLightingOverSourceLightmaps);
    TestTrue(TEXT("Original uses the decoded runtime-light detail stage"), Original.bUseSourceDynamicLightDetail);
    TestFalse(TEXT("Original does not opt into Lumen"), Original.bUseLumen);
    TestTrue(TEXT("Original uses decoded linear camera-depth fog"), Original.bUseOriginalLinearDistanceFog);
    TestTrue(TEXT("Original uses the decoded display gamma ramp"), Original.bUseOriginalGammaRamp);
    TestFalse(TEXT("Original does not cast UE dynamic mesh shadows"), Original.bCastDynamicMeshShadows);
    TestTrue(TEXT("Original uses the decoded RF projected character shadow"), Original.bUseSourceProjectedCharacterShadows);
    TestFalse(TEXT("Original does not use inverse-square runtime-light falloff"), Original.bUseInverseSquaredRuntimeLightFalloff);
    TestTrue(TEXT("Original preserves the decoded upward projection extent"),
        FMath::IsNearlyEqual(Original.SourceProjectedShadowUpwardExtentRadii, 3.0f));
    TestTrue(TEXT("Original preserves the decoded downward projection extent"),
        FMath::IsNearlyEqual(Original.SourceProjectedShadowDownwardExtentRadii, 2.5f));
    TestTrue(TEXT("Original preserves the decoded projected-shadow fade start"),
        FMath::IsNearlyEqual(Original.SourceProjectedShadowFadeStartDistanceCentimeters, 750.0f));
    TestTrue(TEXT("Original preserves the decoded projected-shadow cull distance"),
        FMath::IsNearlyEqual(Original.SourceProjectedShadowFadeEndDistanceCentimeters, 1300.0f));
    FVector OriginalShadowTraceStart = FVector::ZeroVector;
    FVector OriginalShadowTraceEnd = FVector::ZeroVector;
    TestTrue(
        TEXT("Original admits a valid decoded source-root projection interval"),
        Original.TryBuildSourceProjectedShadowTraceSegment(
            FVector(100.0f, 200.0f, 300.0f),
            42.0f,
            OriginalShadowTraceStart,
            OriginalShadowTraceEnd));
    TestTrue(
        TEXT("Original begins the receiver search three radii above the source root"),
        OriginalShadowTraceStart.Equals(FVector(100.0f, 200.0f, 426.0f), KINDA_SMALL_NUMBER));
    TestTrue(
        TEXT("Original ends the receiver search two and one-half radii below the source root"),
        OriginalShadowTraceEnd.Equals(FVector(100.0f, 200.0f, 195.0f), KINDA_SMALL_NUMBER));
    FVector UnrealShadowTraceStart = FVector::ZeroVector;
    FVector UnrealShadowTraceEnd = FVector::ZeroVector;
    TestFalse(
        TEXT("Unreal does not build the Original projected-shadow receiver interval"),
        Unreal.TryBuildSourceProjectedShadowTraceSegment(
            FVector(100.0f, 200.0f, 300.0f),
            42.0f,
            UnrealShadowTraceStart,
            UnrealShadowTraceEnd));
    TestTrue(TEXT("Original preserves the decoded runtime-light detail UV scale"),
        FMath::IsNearlyEqual(Original.SourceDynamicLightDetailUvScale, 4.0f));
    TestTrue(TEXT("Original preserves the decoded MODULATE2X detail scale"),
        FMath::IsNearlyEqual(Original.SourceDynamicLightDetailModulationScale, 2.0f));
    TestTrue(TEXT("Original preserves the decoded runtime-light detail mip bias"),
        FMath::IsNearlyEqual(Original.SourceDynamicLightDetailMipBias, -1.5f));
    TestTrue(TEXT("Unreal uses a modern material response"), Unreal.bUseModernMaterialResponse);
    TestTrue(
        TEXT("Unreal raises validated PBR surface response by exactly twenty percent"),
        FMath::IsNearlyEqual(Unreal.ModernPBRResponseStrength, 1.20f));
    TestTrue(
        TEXT("Original leaves the decoded non-PBR material response neutral"),
        FMath::IsNearlyEqual(Original.ModernPBRResponseStrength, 1.0f));
    TestFalse(TEXT("Unreal does not emit full-strength source lightmaps"), Unreal.bAddDynamicLightingOverSourceLightmaps);
    TestFalse(TEXT("Unreal does not apply the RF fixed-function detail stage"), Unreal.bUseSourceDynamicLightDetail);
    TestTrue(TEXT("Unreal opts into Lumen"), Unreal.bUseLumen);
    TestFalse(TEXT("Unreal does not layer the RF linear fog post process"), Unreal.bUseOriginalLinearDistanceFog);
    TestFalse(TEXT("Unreal does not layer the RF display gamma ramp"), Unreal.bUseOriginalGammaRamp);
    TestTrue(TEXT("Unreal casts dynamic mesh shadows"), Unreal.bCastDynamicMeshShadows);
    TestFalse(TEXT("Unreal does not layer the RF projected shadow over dynamic shadows"), Unreal.bUseSourceProjectedCharacterShadows);
    TestTrue(TEXT("Unreal uses physically based inverse-square runtime-light falloff"), Unreal.bUseInverseSquaredRuntimeLightFalloff);
    TestFalse(TEXT("Original compatibility lights do not alter decoded translucent presentation"), Original.bAffectTranslucentRuntimeLighting);
    TestTrue(TEXT("Unreal runtime lights illuminate glass and translucent effects"), Unreal.bAffectTranslucentRuntimeLighting);
    TestTrue(TEXT("Unreal primary runtime lights retain neutral material bounce"), FMath::IsNearlyEqual(Unreal.RuntimeLightIndirectIntensity, 1.0f));
    TestTrue(TEXT("Unreal budget fill lights retain restrained indirect energy"), Unreal.RuntimeFillLightIndirectIntensity > 0.0f && Unreal.RuntimeFillLightIndirectIntensity < Unreal.RuntimeLightIndirectIntensity);
    TestTrue(TEXT("Unreal shadowed sources retain visible volumetric shafts"), Unreal.RuntimeLightVolumetricScatteringIntensity > 0.0f);
    TestTrue(TEXT("Unreal budget fill lights use restrained volumetric scattering"), Unreal.RuntimeFillLightVolumetricScatteringIntensity > 0.0f && Unreal.RuntimeFillLightVolumetricScatteringIntensity < Unreal.RuntimeLightVolumetricScatteringIntensity);
    TestTrue(TEXT("Original compatibility lights do not add invented indirect energy"), FMath::IsNearlyZero(Original.RuntimeLightIndirectIntensity) && FMath::IsNearlyZero(Original.RuntimeFillLightIndirectIntensity));
    TestTrue(TEXT("Unreal mathematical point emitters receive bounded fixture geometry"), Unreal.RuntimeLightSourceRadiusFraction > 0.0f && Unreal.RuntimeLightMinimumSourceRadiusCentimeters > 0.0f && Unreal.RuntimeLightMaximumSourceRadiusCentimeters > Unreal.RuntimeLightMinimumSourceRadiusCentimeters);
    TestTrue(TEXT("Unreal soft-source radius remains subordinate to physical source radius"), Unreal.RuntimeLightSoftSourceRadiusFraction > 0.0f && Unreal.RuntimeLightSoftSourceRadiusFraction < 1.0f);
    TestTrue(TEXT("Original retains authored source geometry without Unreal derivation"), FMath::IsNearlyZero(Original.RuntimeLightSourceRadiusFraction));
    TestTrue(TEXT("Unreal local lights fade before their draw-distance boundary"), Unreal.RuntimeLightDistanceFadeFraction > 0.0f && Unreal.RuntimeLightDistanceFadeFraction < 0.5f);
    TestTrue(TEXT("Unreal local-light fades remain explicitly bounded"), Unreal.RuntimeLightMinimumDistanceFadeCentimeters > 0.0f && Unreal.RuntimeLightMaximumDistanceFadeCentimeters > Unreal.RuntimeLightMinimumDistanceFadeCentimeters);
    TestTrue(TEXT("Original compatibility lights retain hard decoded presentation boundaries"), FMath::IsNearlyZero(Original.RuntimeLightDistanceFadeFraction));
    TestTrue(TEXT("Unreal sealed interiors retain bounded directional fallback"), Unreal.ModernEnvironmentInteriorDirectionalScale > 0.0f && Unreal.ModernEnvironmentInteriorDirectionalScale < 1.0f);
    TestTrue(TEXT("Unreal sealed interiors retain bounded skylight fallback"), Unreal.ModernEnvironmentInteriorSkyScale > Unreal.ModernEnvironmentInteriorDirectionalScale && Unreal.ModernEnvironmentInteriorSkyScale < 1.0f);
    TestTrue(TEXT("Unreal sky exposure falls across linked-room depth"), Unreal.ModernEnvironmentAdjacentSkyExposure > Unreal.ModernEnvironmentSecondarySkyExposure && Unreal.ModernEnvironmentAdjacentSkyExposure < 1.0f);
    TestTrue(TEXT("Unreal room lighting uses a finite temporal transition"), Unreal.ModernEnvironmentTransitionSpeed > 0.0f && Unreal.ModernEnvironmentTransitionSpeed <= 6.0f);
    TestTrue(TEXT("Original does not interpolate decoded room lighting"), FMath::IsNearlyZero(Original.ModernEnvironmentTransitionSpeed));
    TestTrue(TEXT("Unreal AO retains contact depth without spanning a typical GeoMod aperture"), Unreal.ModernAmbientOcclusionIntensity > 0.0f && Unreal.ModernAmbientOcclusionIntensity < 0.85f && Unreal.ModernAmbientOcclusionRadiusCentimeters > 0.0f && Unreal.ModernAmbientOcclusionRadiusCentimeters < 100.0f);
    TestTrue(TEXT("Unreal AO selects UE's highest post-process shader quality tier"), FMath::IsNearlyEqual(Unreal.ModernAmbientOcclusionQuality, 100.0f));
    TestTrue(TEXT("Unreal local exposure does not crush cavity entrances"), Unreal.ModernLocalExposureShadowContrastScale > 0.0f && Unreal.ModernLocalExposureShadowContrastScale < 0.85f);
    TestTrue(TEXT("Original does not inherit Unreal screen-space aperture compensation"), FMath::IsNearlyZero(Original.ModernAmbientOcclusionIntensity) && FMath::IsNearlyZero(Original.ModernAmbientOcclusionRadiusCentimeters) && FMath::IsNearlyZero(Original.ModernAmbientOcclusionQuality));
    TestTrue(TEXT("Unreal synthetic sun uses finite physical source angles"), Unreal.ModernDirectionalSourceAngleDegrees > 0.0f && Unreal.ModernDirectionalSoftSourceAngleDegrees > 0.0f);
    TestFalse(TEXT("Original does not add an invented persistent cavity fill light"), Original.bUseUnrealGeoCavityFillLight);
    TestTrue(TEXT("Unreal adds a bounded impact source for material bounce inside procedural cavities"), Unreal.bUseUnrealGeoCavityFillLight);
    TestFalse(TEXT("Original does not add Unreal aperture transport lighting"), Original.bUseUnrealGeoApertureTransportLight);
    TestTrue(TEXT("Unreal supplies view-independent aperture transport for procedural cavities"), Unreal.bUseUnrealGeoApertureTransportLight);
    TestTrue(TEXT("Original retains RF generated-surface vertex occlusion"), FMath::IsNearlyEqual(Original.UnrealGeoInteriorVertexColorStrength, 1.0f));
    TestTrue(TEXT("Unreal leaves generated-surface occlusion to dynamic lighting and GI"), FMath::IsNearlyZero(Unreal.UnrealGeoInteriorVertexColorStrength));
    TestTrue(TEXT("Unreal cavity lighting preserves physically neutral indirect bounce energy"), FMath::IsNearlyEqual(Unreal.UnrealGeoCavityLightIndirectIntensity, 1.0f));
    TestTrue(TEXT("Unreal cavity fill remains partially stable under auto exposure"), Unreal.UnrealGeoCavityLightInverseExposureBlend > 0.0f && Unreal.UnrealGeoCavityLightInverseExposureBlend < 1.0f);
    TestTrue(TEXT("Unreal deep-tunnel relay retains less energy than the aperture source"), Unreal.UnrealGeoTunnelBounceLightIntensityScale > 0.0f && Unreal.UnrealGeoTunnelBounceLightIntensityScale < 0.5f);
    TestTrue(TEXT("Unreal deep-tunnel relay contributes restrained secondary bounce"), Unreal.UnrealGeoTunnelBounceLightIndirectIntensity > 0.0f && Unreal.UnrealGeoTunnelBounceLightIndirectIntensity < Unreal.UnrealGeoCavityLightIndirectIntensity);
    TestTrue(TEXT("Original does not add Unreal deep-tunnel bounce energy"), FMath::IsNearlyZero(Original.UnrealGeoTunnelBounceLightIntensityScale) && FMath::IsNearlyZero(Original.UnrealGeoTunnelBounceLightIndirectIntensity));
    TestTrue(TEXT("Original generated surfaces retain their established material visibility floor"), FMath::IsNearlyEqual(Original.UnrealGeoInteriorEmissiveStrength, 0.22f));
    TestTrue(TEXT("Unreal generated surfaces retain a restrained non-fullbright visibility floor"), Unreal.UnrealGeoInteriorEmissiveStrength > 0.0f && Unreal.UnrealGeoInteriorEmissiveStrength < Original.UnrealGeoInteriorEmissiveStrength);
    TestTrue(TEXT("Unreal retains a restrained baked-lightmap visibility floor while modern lighting converges"),
        Unreal.ModernLightmapEmissiveFloorStrength > 0.0f &&
        Unreal.ModernLightmapEmissiveFloorStrength < 0.5f);
    TestTrue(TEXT("Original does not use the modern baked-lightmap visibility floor"),
        FMath::IsNearlyZero(Original.ModernLightmapEmissiveFloorStrength));
    TestTrue(TEXT("The profiles select different lightmap material behavior"),
        Original.LightmapVertexColorStrength > Unreal.LightmapVertexColorStrength);
    TestTrue(TEXT("The profiles select different texture filtering"),
        Original.bUseTextureGroupFiltering != Unreal.bUseTextureGroupFiltering);

    FVector2D OriginalReflectionUv = FVector2D::ZeroVector;
    const float InvSqrtTwo = FMath::InvSqrt(2.0f);
    TestTrue(
        TEXT("A finite unit-normal vertex admits RF's decoded reflection-UV equation"),
        FRedFactionGraphicsPipelineProfile::TryComputeOriginalReflectionUv(
            FVector::ZeroVector,
            FVector(InvSqrtTwo, 0.0f, InvSqrtTwo),
            FVector(100.0f, 0.0f, 0.0f),
            OriginalReflectionUv));
    TestTrue(
        TEXT("RF's decoded spherical reflection longitude maps +Z to U=0.75"),
        FMath::IsNearlyEqual(OriginalReflectionUv.X, 0.75, KINDA_SMALL_NUMBER));
    TestTrue(
        TEXT("RF's decoded spherical reflection latitude maps zero Y to V=0.5"),
        FMath::IsNearlyEqual(OriginalReflectionUv.Y, 0.5, KINDA_SMALL_NUMBER));
    TestFalse(
        TEXT("The safe UE evaluator rejects a non-unit source normal"),
        FRedFactionGraphicsPipelineProfile::TryComputeOriginalReflectionUv(
            FVector::ZeroVector,
            FVector(1.0f, 0.0f, 1.0f),
            FVector(100.0f, 0.0f, 0.0f),
            OriginalReflectionUv));

    FColor SelfIlluminationColor = FColor::Transparent;
    TestTrue(
        TEXT("A finite self-illumination value admits RF's decoded RGB8 floor"),
        FRedFactionGraphicsPipelineProfile::TryApplyOriginalSelfIlluminationFloor(
            FColor(200, 20, 127, 73),
            0.5f,
            SelfIlluminationColor));
    TestEqual(
        TEXT("RF self illumination preserves a lit channel already above the rounded floor"),
        SelfIlluminationColor.R,
        static_cast<uint8>(200));
    TestEqual(
        TEXT("RF self illumination raises a dark channel to round(255*0.5)=128"),
        SelfIlluminationColor.G,
        static_cast<uint8>(128));
    TestEqual(
        TEXT("RF self illumination raises the adjacent byte below the floor"),
        SelfIlluminationColor.B,
        static_cast<uint8>(128));
    TestEqual(
        TEXT("RF self illumination leaves alpha ownership unchanged"),
        SelfIlluminationColor.A,
        static_cast<uint8>(73));
    TestFalse(
        TEXT("The safe UE evaluator rejects a non-finite self-illumination value"),
        FRedFactionGraphicsPipelineProfile::TryApplyOriginalSelfIlluminationFloor(
            FColor::Black,
            std::numeric_limits<float>::quiet_NaN(),
            SelfIlluminationColor));

    const FColor Type2TintedColor =
        FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType2Tint(
            FColor(201, 129, 17, 73),
            FColor(128, 64, 255, 2));
    TestEqual(
        TEXT("RF material type 2 truncates the post-lighting red tint product"),
        Type2TintedColor.R,
        static_cast<uint8>(100));
    TestEqual(
        TEXT("RF material type 2 truncates the post-lighting green tint product"),
        Type2TintedColor.G,
        static_cast<uint8>(32));
    TestEqual(
        TEXT("RF material type 2 preserves a full-strength blue tint product"),
        Type2TintedColor.B,
        static_cast<uint8>(17));
    TestEqual(
        TEXT("RF material type 2 leaves common material-alpha ownership unchanged"),
        Type2TintedColor.A,
        static_cast<uint8>(73));
    const FColor Type2TintedSelfIllumination =
        FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType2Tint(
            FColor(200, 128, 128, 73),
            FColor(128, 64, 255));
    TestEqual(
        TEXT("RF applies type-2 tint after the self-illumination RGB8 floor"),
        Type2TintedSelfIllumination,
        FColor(100, 32, 128, 73));

    const FColor Type1SlotZeroColor =
        FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType1VertexWeight(
            FColor(201, 129, 17, 73),
            0.75f);
    const FColor Type1SlotOneColor =
        FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType1VertexWeight(
            FColor(201, 129, 17, 73),
            0.25f);
    TestEqual(
        TEXT("RF type-1 slot zero truncates RGB8 by one minus crossfade"),
        Type1SlotZeroColor,
        FColor(150, 96, 12, 73));
    TestEqual(
        TEXT("RF type-1 slot one truncates RGB8 by crossfade"),
        Type1SlotOneColor,
        FColor(50, 32, 4, 73));
    TestEqual(
        TEXT("Independent type-1 byte truncation preserves the decoded red quantization loss"),
        static_cast<int32>(Type1SlotZeroColor.R) + Type1SlotOneColor.R,
        200);
    TestEqual(
        TEXT("A non-finite type-1 weight produces zero RGB and preserves alpha ownership"),
        FRedFactionGraphicsPipelineProfile::ApplyOriginalMaterialType1VertexWeight(
            FColor(201, 129, 17, 73),
            std::numeric_limits<float>::quiet_NaN()),
        FColor(0, 0, 0, 73));

    TestTrue(
        TEXT("RF rounds a half-strength common material alpha to byte 128"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::QuantizeOriginalMaterialPassAlpha(
                0.5f),
            128.0f / 255.0f,
            UE_SMALL_NUMBER));
    TestTrue(
        TEXT("RF independently rounds a weighted type-1 pass alpha"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::QuantizeOriginalMaterialPassAlpha(
                0.5f,
                0.25f),
            32.0f / 255.0f,
            UE_SMALL_NUMBER));
    TestTrue(
        TEXT("The safe material-alpha evaluator retains opaque fallback for non-finite alpha"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::QuantizeOriginalMaterialPassAlpha(
                std::numeric_limits<float>::quiet_NaN()),
            1.0f));
    TestTrue(
        TEXT("RF type-1 opacity composes independently rounded slot passes in submission order"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverOpacity(
                0.5f,
                0.25f),
            0.4547174164f,
            0.000001f));
    TestTrue(
        TEXT("RF type-1 source-over coverage includes each texture alpha but excludes vertex alpha"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverOpacity(
                0.5f,
                0.25f,
                0.5f,
                0.25f),
            0.2137024221f,
            0.000001f));
    TestTrue(
        TEXT("A non-finite type-1 crossfade safely selects the primary RF pass"),
        FMath::IsNearlyEqual(
            FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverOpacity(
                0.5f,
                std::numeric_limits<float>::quiet_NaN()),
            128.0f / 255.0f,
            UE_SMALL_NUMBER));
    const FLinearColor Type1SourceOverColor =
        FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverColor(
            FLinearColor(0.2f, 0.4f, 0.6f, 1.0f),
            FLinearColor(0.8f, 0.3f, 0.1f, 1.0f),
            0.5f,
            0.25f);
    TestTrue(
        TEXT("RF type-1 ordered premultiplied passes normalize to UE straight color and opacity"),
        Type1SourceOverColor.Equals(
            FLinearColor(
                0.3655844156f,
                0.3724025974f,
                0.4620129870f,
                0.4547174164f),
            0.000001f));
    TestTrue(
        TEXT("Zero RF type-1 pass coverage produces a finite transparent color"),
        FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1SourceOverColor(
            FLinearColor::Red,
            FLinearColor::Blue,
            0.0f,
            0.5f).Equals(FLinearColor::Transparent));
    const FLinearColor Type1AdditiveContribution =
        FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1AdditiveContribution(
            FLinearColor(0.2f, 0.4f, 0.6f, 1.0f),
            FLinearColor(0.8f, 0.3f, 0.1f, 1.0f),
            0.5f,
            0.25f);
    TestTrue(
        TEXT("RF type-1 additive passes collapse to independently premultiplied RGB at unit UE opacity"),
        Type1AdditiveContribution.Equals(
            FLinearColor(
                0.1756862745f,
                0.1882352941f,
                0.2384313725f,
                1.0f),
            0.000001f));
    TestTrue(
        TEXT("RF type-1 additive composition includes each texture alpha and excludes vertex alpha"),
        FRedFactionGraphicsPipelineProfile::ComposeOriginalMaterialType1AdditiveContribution(
            FLinearColor(0.2f, 0.4f, 0.6f, 0.0f),
            FLinearColor(0.8f, 0.3f, 0.1f, 0.0f),
            0.5f,
            0.25f,
            0.5f,
            0.25f).Equals(
                FLinearColor(
                    0.0627450980f,
                    0.0847058824f,
                    0.1160784314f,
                    1.0f),
                0.000001f));

    static const TCHAR* BlendNames[] = {TEXT("Opaque"), TEXT("Masked"), TEXT("Translucent")};
    static const TCHAR* ShadingNames[] = {TEXT("Unlit"), TEXT("BakedDynamic"), TEXT("Lit")};
    static const TCHAR* SidedNames[] = {TEXT("OneSided"), TEXT("TwoSided")};
    for (const TCHAR* BlendName : BlendNames)
    {
        for (const TCHAR* ShadingName : ShadingNames)
        {
            for (const TCHAR* SidedName : SidedNames)
            {
                const FString AssetName = FString::Printf(
                    TEXT("M_RFPreview_%s_%s_%s"),
                    BlendName,
                    ShadingName,
                    SidedName);
                const FString ObjectPath = FString::Printf(
                    TEXT("/Game/RedFaction/Materials/%s.%s"),
                    *AssetName,
                    *AssetName);
                UMaterialInterface* PreviewMaterial = LoadObject<UMaterialInterface>(nullptr, *ObjectPath);
                TestNotNull(
                    *FString::Printf(TEXT("Cooked preview template %s is loadable"), *AssetName),
                    PreviewMaterial);
                if (PreviewMaterial)
                {
                    TArray<FMaterialParameterInfo> ScalarParameterInfo;
                    TArray<FGuid> ScalarParameterIds;
                    PreviewMaterial->GetAllScalarParameterInfo(ScalarParameterInfo, ScalarParameterIds);
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the decoded reflection amount"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSourceReflectionStrength");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the Original vertex-reflection UV selector"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewUseRetailReflectionUv");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the retail type-1 texture weight"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewTextureCrossfade");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the Original per-vertex RGB8 type-1 weight selector"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewUseRetailType1VertexByteWeights");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the Original type-1 additive composition selector"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewUseRetailType1AdditiveComposition");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the untextured material-type-2 selector"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewRuntimeMaterialType2");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the Original RGB8 type-2 tint selector"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewUseRetailType2ByteTint");
                        }));
                    if (FCString::Strcmp(BlendName, TEXT("Opaque")) != 0)
                    {
                        TestTrue(
                            *FString::Printf(TEXT("Alpha-capable preview template %s exposes the common material alpha"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewMaterialAlpha");
                            }));
                        TestTrue(
                            *FString::Printf(TEXT("Alpha-capable preview template %s exposes the Original material-alpha byte selector"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewUseRetailMaterialAlphaByte");
                            }));
                        TestTrue(
                            *FString::Printf(TEXT("Alpha-capable preview template %s exposes type-2 retail alpha ownership"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewUseRetailType2AlphaOwnership");
                            }));
                        TestTrue(
                            *FString::Printf(TEXT("Alpha-capable preview template %s exposes type-0 retail alpha ownership"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewUseRetailType0AlphaOwnership");
                            }));
                        TestTrue(
                            *FString::Printf(TEXT("Alpha-capable preview template %s exposes ordered type-1 source-over color and coverage"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewUseRetailType1SourceOverComposition");
                            }));
                    }
                    if (FCString::Strcmp(ShadingName, TEXT("Unlit")) != 0)
                    {
                        TestTrue(
                            *FString::Printf(TEXT("Lit preview template %s exposes the Original RGB8 self-illumination selector"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewUseRetailSelfIlluminationFloor");
                            }));
                    }
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes per-texel source-lightmap strength"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSourceLightmapStrength");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes source-lightmap modulation scale"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSourceLightmapModulationScale");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes vertex-lightmap fallback modulation scale"), *AssetName),
                        ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewVertexLightmapModulationScale");
                        }));
                    float SourceLightmapModulationScale = 0.0f;
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s serializes RF's decoded one-times lightmap default"), *AssetName),
                        PreviewMaterial->GetScalarParameterValue(
                            FHashedMaterialParameterInfo(
                                TEXT("PreviewSourceLightmapModulationScale")),
                            SourceLightmapModulationScale) &&
                            FMath::IsNearlyEqual(
                                SourceLightmapModulationScale,
                                1.0f));
                    float VertexLightmapModulationScale = 0.0f;
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s serializes a neutral vertex-lightmap fallback default"), *AssetName),
                        PreviewMaterial->GetScalarParameterValue(
                            FHashedMaterialParameterInfo(
                                TEXT("PreviewVertexLightmapModulationScale")),
                            VertexLightmapModulationScale) &&
                            FMath::IsNearlyEqual(
                                VertexLightmapModulationScale,
                                1.0f));
                    if (FCString::Strcmp(ShadingName, TEXT("Unlit")) != 0)
                    {
                        TestTrue(
                            *FString::Printf(TEXT("Lit preview template %s exposes decoded self illumination"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewSourceSelfIlluminationStrength");
                            }));
                    }
                    if (FCString::Strcmp(ShadingName, TEXT("Lit")) == 0)
                    {
                        TestTrue(
                            *FString::Printf(TEXT("Modern lit template %s exposes the baked visibility floor"), *AssetName),
                            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                            {
                                return ParameterInfo.Name == TEXT("PreviewBakedLightmapEmissiveStrength");
                            }));
                    }

                    TArray<FMaterialParameterInfo> VectorParameterInfo;
                    TArray<FGuid> VectorParameterIds;
                    PreviewMaterial->GetAllVectorParameterInfo(
                        VectorParameterInfo,
                        VectorParameterIds);
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the decoded material-type-2 RGB tint"), *AssetName),
                        VectorParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewRuntimeMaterialTint");
                        }));

                    TArray<FMaterialParameterInfo> TextureParameterInfo;
                    TArray<FGuid> TextureParameterIds;
                    PreviewMaterial->GetAllTextureParameterInfo(TextureParameterInfo, TextureParameterIds);
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes decoded reflection-map identity"), *AssetName),
                        TextureParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSourceReflectionTexture");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the retail type-1 second texture slot"), *AssetName),
                        TextureParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSecondaryTexture");
                        }));
                    TestTrue(
                        *FString::Printf(TEXT("Preview template %s exposes the per-texel source lightmap"), *AssetName),
                        TextureParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
                        {
                            return ParameterInfo.Name == TEXT("PreviewSourceLightmapTexture");
                        }));
                }
            }
        }
    }

    UTexture2D* LinearWhiteTexture = LoadObject<UTexture2D>(
        nullptr,
        TEXT("/Game/RedFaction/Materials/T_RFLinearWhite.T_RFLinearWhite"));
    TestNotNull(TEXT("Cooked linear-mask default texture is loadable"), LinearWhiteTexture);
    if (LinearWhiteTexture)
    {
        TestFalse(TEXT("The detail-mask default texture bypasses sRGB decoding"), LinearWhiteTexture->SRGB);
        TestEqual(
            TEXT("The shared linear default uses the material graph's mask sampler class"),
            LinearWhiteTexture->CompressionSettings,
            TC_Masks);
    }

    UMaterialInterface* OriginalLinearFogMaterial = LoadObject<UMaterialInterface>(
        nullptr,
        TEXT("/Game/RedFaction/Materials/M_RFOriginalLinearFog.M_RFOriginalLinearFog"));
    TestNotNull(TEXT("Cooked RF Original linear-fog material is loadable"), OriginalLinearFogMaterial);
    if (OriginalLinearFogMaterial)
    {
        const UMaterial* BaseMaterial = OriginalLinearFogMaterial->GetMaterial();
        TestNotNull(TEXT("RF Original linear fog has a base material"), BaseMaterial);
        if (BaseMaterial)
        {
            TestEqual(TEXT("RF Original fog is a post-process material"), BaseMaterial->MaterialDomain, MD_PostProcess);
            TestEqual(
                TEXT("RF Original fog runs on linear scene color before tone mapping"),
                BaseMaterial->BlendableLocation,
                TEnumAsByte<EBlendableLocation>(BL_SceneColorAfterDOF));
        }

        TArray<FMaterialParameterInfo> ScalarParameterInfo;
        TArray<FGuid> ScalarParameterIds;
        OriginalLinearFogMaterial->GetAllScalarParameterInfo(ScalarParameterInfo, ScalarParameterIds);
        TestTrue(
            TEXT("RF Original fog exposes the decoded start distance"),
            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
            {
                return ParameterInfo.Name == TEXT("OriginalFogStartDistance");
            }));
        TestTrue(
            TEXT("RF Original fog exposes the decoded end distance"),
            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
            {
                return ParameterInfo.Name == TEXT("OriginalFogEndDistance");
            }));

        TArray<FMaterialParameterInfo> VectorParameterInfo;
        TArray<FGuid> VectorParameterIds;
        OriginalLinearFogMaterial->GetAllVectorParameterInfo(VectorParameterInfo, VectorParameterIds);
        TestTrue(
            TEXT("RF Original fog exposes the decoded packed fog color"),
            VectorParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
            {
                return ParameterInfo.Name == TEXT("OriginalFogColor");
            }));
    }

    UMaterialInterface* OriginalGammaRampMaterial = LoadObject<UMaterialInterface>(
        nullptr,
        TEXT("/Game/RedFaction/Materials/M_RFOriginalGammaRamp.M_RFOriginalGammaRamp"));
    TestNotNull(TEXT("Cooked RF Original gamma-ramp material is loadable"), OriginalGammaRampMaterial);
    if (OriginalGammaRampMaterial)
    {
        const UMaterial* BaseMaterial = OriginalGammaRampMaterial->GetMaterial();
        TestNotNull(TEXT("RF Original gamma ramp has a base material"), BaseMaterial);
        if (BaseMaterial)
        {
            TestEqual(TEXT("RF Original gamma ramp is a post-process material"), BaseMaterial->MaterialDomain, MD_PostProcess);
            TestEqual(
                TEXT("RF Original gamma ramp runs after tone mapping"),
                BaseMaterial->BlendableLocation,
                TEnumAsByte<EBlendableLocation>(BL_SceneColorAfterTonemapping));
        }

        TArray<FMaterialParameterInfo> ScalarParameterInfo;
        TArray<FGuid> ScalarParameterIds;
        OriginalGammaRampMaterial->GetAllScalarParameterInfo(
            ScalarParameterInfo,
            ScalarParameterIds);
        TestTrue(
            TEXT("RF Original gamma ramp exposes the decoded global gamma"),
            ScalarParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParameterInfo)
            {
                return ParameterInfo.Name == TEXT("OriginalGamma");
            }));
    }

    return true;
}
#endif
