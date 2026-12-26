#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/Scene.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionGraphicsPipeline.generated.h"

UENUM(BlueprintType)
enum class ERedFactionGraphicsPipeline : uint8
{
    Original UMETA(DisplayName="Original"),
    Unreal UMETA(DisplayName="Unreal")
};

struct UNREALRED_API FRedFactionGraphicsPipelineProfile
{
    bool bUseSourceLightmapsAsEmissive = false;
    bool bAddDynamicLightingOverSourceLightmaps = false;
    bool bUseSourceDynamicLightDetail = false;
    bool bUseModernMaterialResponse = true;
    bool bUseLumen = true;
    bool bUseSkyAtmosphere = true;
    bool bUseVolumetricFog = true;
    bool bUseOriginalLinearDistanceFog = false;
    bool bUseOriginalGammaRamp = false;
    bool bUseRealTimeSkyCapture = true;
    bool bCastDynamicMeshShadows = true;
    bool bUseSourceProjectedCharacterShadows = false;
    bool bUseInverseSquaredRuntimeLightFalloff = true;
    bool bAffectTranslucentRuntimeLighting = true;
    bool bUseTextureGroupFiltering = true;
    bool bUseUnrealGeoCavityFillLight = true;
    bool bUseUnrealGeoApertureTransportLight = true;
    float ModernPBRResponseStrength = 1.20f;
    float LightmapVertexColorStrength = 0.25f;
    float UnrealGeoInteriorVertexColorStrength = 0.0f;
    // Share of the baked lighting Unreal keeps on top of its live lights, so
    // rooms lit mostly by their lightmaps (dm02) do not turn dim.
    float ModernLightmapEmissiveFloorStrength = 0.40f;
    float UnrealGeoInteriorEmissiveStrength = 0.09f;
    float UnrealGeoDebrisEmissiveStrength = 0.08f;
    float UnrealGeoCavityLightIndirectIntensity = 1.0f;
    float UnrealGeoCavityLightInverseExposureBlend = 0.25f;
    float UnrealGeoTunnelBounceLightIntensityScale = 0.28f;
    float UnrealGeoTunnelBounceLightIndirectIntensity = 0.65f;
    float RuntimeLightIndirectIntensity = 1.0f;
    float RuntimeFillLightIndirectIntensity = 0.15f;
    float RuntimeLightVolumetricScatteringIntensity = 0.42f;
    float RuntimeFillLightVolumetricScatteringIntensity = 0.08f;
    float RuntimeLightSourceRadiusFraction = 0.03f;
    float RuntimeLightMinimumSourceRadiusCentimeters = 12.0f;
    float RuntimeLightMaximumSourceRadiusCentimeters = 40.0f;
    float RuntimeLightSoftSourceRadiusFraction = 0.95f;
    // A light source closer to a wall than this burns a white spot into it.
    float RuntimeLightWallClearanceCentimeters = 100.0f;
    float RuntimeWallLightIntensityScale = 0.35f;
    float RuntimeLightFullPowerReachCentimeters = 250.0f;
    // A light ends where it would add less than this. Many outdoor lights are
    // faint but reach 30 m, and each costs time on every pixel it covers.
    float RuntimeLightInvisibleIlluminance = 0.0005f;
    // Lamps are no bare points, so floors show a sheen instead of white dots.
    float RuntimeLightSpecularScale = 0.06f;
    // Brightness of painted lamps on screen; one is the painted colour.
    float LampGlowStrength = 1.15f;
    float RuntimeLightDistanceFadeFraction = 0.18f;
    float RuntimeLightMinimumDistanceFadeCentimeters = 350.0f;
    float RuntimeLightMaximumDistanceFadeCentimeters = 1200.0f;
    float ModernEnvironmentInteriorDirectionalScale = 0.22f;
    float ModernEnvironmentInteriorSkyScale = 0.35f;
    float ModernEnvironmentAdjacentSkyExposure = 0.72f;
    float ModernEnvironmentSecondarySkyExposure = 0.35f;
    float ModernEnvironmentTransitionSpeed = 3.0f;
    float ModernAmbientOcclusionIntensity = 0.72f;
    float ModernAmbientOcclusionRadiusCentimeters = 58.0f;
    float ModernAmbientOcclusionQuality = 100.0f;
    float ModernLocalExposureShadowContrastScale = 0.72f;
    float ModernDirectionalSourceAngleDegrees = 0.5357f;
    float ModernDirectionalSoftSourceAngleDegrees = 0.75f;
    float SourceProjectedShadowUpwardExtentRadii = 0.0f;
    float SourceProjectedShadowDownwardExtentRadii = 0.0f;
    float SourceProjectedShadowFadeStartDistanceCentimeters = 0.0f;
    float SourceProjectedShadowFadeEndDistanceCentimeters = 0.0f;
    float SourceDynamicLightDetailUvScale = 1.0f;
    float SourceDynamicLightDetailModulationScale = 1.0f;
    float SourceDynamicLightDetailMipBias = 0.0f;

    static FRedFactionGraphicsPipelineProfile ForPipeline(ERedFactionGraphicsPipeline Pipeline);
    static bool TryEvaluateOriginalLinearFogFactor(
        float CameraDepthCentimeters,
        float FogStartCentimeters,
        float FogEndCentimeters,
        float& OutFogFactor);
    static float ClampOriginalGamma(float Gamma);
    static uint8 EvaluateOriginalGammaRampByte(uint8 InputValue, float Gamma);
    static bool TryApplyOriginalSelfIlluminationFloor(
        const FColor& LitColor,
        float SelfIllumination,
        FColor& OutColor);
    static FColor ApplyOriginalMaterialType2Tint(
        const FColor& LitColor,
        const FColor& MaterialTint);
    static FColor ApplyOriginalMaterialType1VertexWeight(
        const FColor& LitColor,
        float SlotWeight);
    static float QuantizeOriginalMaterialPassAlpha(
        float MaterialAlpha,
        float PassWeight = 1.0f);
    static float ComposeOriginalMaterialType1SourceOverOpacity(
        float MaterialAlpha,
        float Crossfade,
        float PrimaryTextureAlpha = 1.0f,
        float SecondaryTextureAlpha = 1.0f);
    static FLinearColor ComposeOriginalMaterialType1SourceOverColor(
        const FLinearColor& PrimarySourceColor,
        const FLinearColor& SecondarySourceColor,
        float MaterialAlpha,
        float Crossfade,
        float PrimaryTextureAlpha = 1.0f,
        float SecondaryTextureAlpha = 1.0f);
    static FLinearColor ComposeOriginalMaterialType1AdditiveContribution(
        const FLinearColor& PrimarySourceColor,
        const FLinearColor& SecondarySourceColor,
        float MaterialAlpha,
        float Crossfade,
        float PrimaryTextureAlpha = 1.0f,
        float SecondaryTextureAlpha = 1.0f);
    static bool TryComputeOriginalReflectionUv(
        const FVector& VertexPosition,
        const FVector& UnitVertexNormal,
        const FVector& ViewPosition,
        FVector2D& OutUv);
    bool TryBuildSourceProjectedShadowTraceSegment(
        const FVector& SourceEntityRoot,
        float SourceRadiusCentimeters,
        FVector& OutTraceStart,
        FVector& OutTraceEnd) const;
};

// Imported procedural meshes have neither distance fields nor Lumen cards.
// Their off-screen lighting requires hardware tracing with full hit shading.
struct UNREALRED_API FRedFactionModernLightingCapabilities
{
    bool bSupportsLumen = false;
    bool bRayTracingEnabled = false;
    bool bLumenHardwareTracingEnabled = false;
    bool bRayGenerationSupported = false;
    bool bProceduralMeshesIncluded = false;
    bool bHardwareGiPassEnabled = false;
    bool bHardwareReflectionPassEnabled = false;

    static FRedFactionModernLightingCapabilities CaptureRuntime();
};

struct UNREALRED_API FRedFactionModernLightingPolicy
{
    EDynamicGlobalIlluminationMethod::Type GlobalIllumination = EDynamicGlobalIlluminationMethod::None;
    EReflectionMethod::Type Reflections = EReflectionMethod::ScreenSpace;
    bool bUseHitLighting = false;

    static FRedFactionModernLightingPolicy Resolve(
        bool bEnabled, const FRedFactionModernLightingCapabilities& Capabilities);
    static FRedFactionModernLightingPolicy ForRuntime(bool bEnabled);
    void ApplyTo(FPostProcessSettings& Settings) const;
    const TCHAR* Describe() const;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Red Faction Graphics"))
class UNREALRED_API URedFactionGraphicsPipelineSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    URedFactionGraphicsPipelineSettings();

    virtual FName GetCategoryName() const override;

    UPROPERTY(EditAnywhere, Config, Category="Graphics")
    ERedFactionGraphicsPipeline DefaultGraphicsPipeline;

    UPROPERTY(EditAnywhere, Config, Category="Graphics", meta=(ClampMin="0.7", ClampMax="2.2"))
    float OriginalGamma;
};

DECLARE_MULTICAST_DELEGATE_OneParam(
    FRedFactionGraphicsPipelineChanged,
    ERedFactionGraphicsPipeline);
DECLARE_MULTICAST_DELEGATE_OneParam(FRedFactionOriginalGammaChanged, float);
DECLARE_MULTICAST_DELEGATE(FRedFactionPBRChanged);

UCLASS()
class UNREALRED_API URedFactionGraphicsPipelineSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetGraphicsPipeline(ERedFactionGraphicsPipeline NewPipeline);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetOriginalGamma(float NewGamma);

    /**
     * PBR materials On/Off for the current pipeline. Each pipeline remembers
     * its own choice: Unreal starts On, Original starts Off (2001 look).
     * -RFPBR=On|Off sets both at startup.
     */
    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetPBREnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    bool IsPBREnabled() const
    {
        return IsPBREnabledFor(GraphicsPipeline);
    }

    /** Material resolution has no world context, so the choice is process-wide. */
    static bool IsPBREnabledFor(ERedFactionGraphicsPipeline Pipeline);

    /**
     * Hard hits and blasts take limbs off, in the Unreal look only. On at
     * first; -RFDismemberment=On|Off sets it at startup.
     */
    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetDismembermentEnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    static bool IsDismembermentEnabled();

    FRedFactionPBRChanged& OnPBRChanged()
    {
        return PBRChanged;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    ERedFactionGraphicsPipeline GetGraphicsPipeline() const
    {
        return GraphicsPipeline;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    float GetOriginalGamma() const
    {
        return OriginalGamma;
    }

    static ERedFactionGraphicsPipeline ResolveGraphicsPipeline(const UObject* WorldContextObject);
    static float ResolveOriginalGamma(const UObject* WorldContextObject);
    static FString DescribeGraphicsPipeline(ERedFactionGraphicsPipeline Pipeline);

    FRedFactionGraphicsPipelineChanged& OnGraphicsPipelineChanged()
    {
        return GraphicsPipelineChanged;
    }

    FRedFactionOriginalGammaChanged& OnOriginalGammaChanged()
    {
        return OriginalGammaChanged;
    }

    /**
     * The Unreal look adjusts its rendering resolution to hold
     * RF.UnrealFrameRate (60 by default). Original always renders in full.
     */
    static void ApplyFrameRateTarget(ERedFactionGraphicsPipeline Pipeline);
    static void ClearFrameRateTarget();
    // In the headset both looks hold its 75 pictures a second. Saving (0 to 2)
    // takes the costly effects back when a smaller picture is not enough.
    static void SetHeadsetInUse(bool bInUse, int32 Saving);
    static bool IsHeadsetInUse();
    static int32 GetHeadsetSaving();
    // Share of the screen's width and height the 3D picture is built at.
    static float ResolvePicturePercentage(FIntPoint Screen, int32 Lines);

private:
    UPROPERTY(Transient)
    ERedFactionGraphicsPipeline GraphicsPipeline = ERedFactionGraphicsPipeline::Unreal;

    UPROPERTY(Transient)
    float OriginalGamma = 1.0f;

    FRedFactionGraphicsPipelineChanged GraphicsPipelineChanged;
    FRedFactionOriginalGammaChanged OriginalGammaChanged;
    FRedFactionPBRChanged PBRChanged;
};
