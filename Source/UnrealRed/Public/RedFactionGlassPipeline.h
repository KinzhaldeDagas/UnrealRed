#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionGlassPipeline.generated.h"

UENUM(BlueprintType)
enum class ERedFactionGlassPipeline : uint8
{
    Original UMETA(DisplayName="Original Glass"),
    Unreal UMETA(DisplayName="Unreal Glass")
};

inline ERedFactionGlassPipeline ResolveRedFactionGlassPipeline(
    const ERedFactionGlassPipeline Pipeline)
{
    return Pipeline == ERedFactionGlassPipeline::Unreal
        ? ERedFactionGlassPipeline::Unreal
        : ERedFactionGlassPipeline::Original;
}

struct UNREALRED_API FRedFactionGlassPipelineProfile
{
    bool bUseDecodedParticleMotion = true;
    bool bUseChaosRigidBodies = false;
    bool bPreserveSourceTexture = false;
    int32 ShardsPerOriginalBurst = 16;
    int32 MaximumActiveShards = 384;
    int32 MaximumShardBuckets = 64;
    int32 MaximumChaosShardsPerBreak = 192;
    int32 MaximumOriginalGridVerticesPerAxis = 16;
    int32 MinimumOriginalCollisionCount = 3;
    int32 MaximumOriginalCollisionCount = 5;
    int32 MaximumOriginalRadialCollisionCount = 4;
    float ShardLifetimeSeconds = 3.0f;
    float ShardSizeCentimeters = 20.0f;
    float MinimumLaunchSpeedCentimeters = 100.0f;
    float MaximumLaunchSpeedCentimeters = 500.0f;
    float OriginalGridDivisionsPerMeter = 4.0f;
    float OriginalGridJitterFraction = 0.45f;
    float OriginalDirectionalActivationRadiusCentimeters = 50.0f;
    float OriginalDirectionalMinimumLaunchSpeedCentimeters = 100.0f;
    float OriginalDirectionalMaximumLaunchSpeedCentimeters = 800.0f;
    float OriginalPaneRadialLaunchSpeedCentimeters = 400.0f;
    float OriginalRadialReactivationSpeedCentimeters = 1000.0f;
    float OriginalDirectionalDelayMinimumSeconds = 0.1f;
    float OriginalDirectionalDelayMaximumSeconds = 0.5f;
    float OriginalDirectionalDelaySecondsPerCentimeter = 0.002f;
    float OriginalLaunchConeMinimumDot = 0.97f;
    float OriginalBounceConeMinimumDot = 0.98f;
    float OriginalBounceResponseMinimum = 0.1f;
    float OriginalBounceResponseMaximum = 0.4f;
    float OriginalMinimumAngularSpeedDegrees = 180.0f;
    float OriginalMaximumAngularSpeedDegrees = 360.0f;
    float OriginalLiquidMotionScale = 0.2f;
    float OriginalDropMinimumImpactSpeedCentimeters = 200.0f;
    float OriginalDropMaximumImpactSpeedCentimeters = 1000.0f;
    int32 OriginalDropMinimumImpactCount = 6;
    int32 OriginalDropFullDensityImpactCount = 192;
    float OriginalDropBaseVolume = 0.5f;
    float OriginalDropImpactVolumeScale = 0.5f;
    float OriginalDropMaximumCooldownSeconds = 0.2f;
    float PaneThicknessCentimeters = 1.5f;
    float UnrealTargetShardAreaSquareCentimeters = 625.0f;
    float UnrealSurfaceRoughness = 0.08f;
    float UnrealSurfaceSpecular = 0.5f;
    float UnrealIndexOfRefraction = 1.52f;
    float Elasticity = 0.5f;
    float Friction = 0.2f;
    float DensityKilogramsPerCubicMeter = 750.0f;

    static FRedFactionGlassPipelineProfile ForPipeline(
        ERedFactionGlassPipeline Pipeline);
};

USTRUCT(BlueprintType)
struct FRedFactionGlassBreakRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 Sequence = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    ERedFactionGlassPipeline Pipeline = ERedFactionGlassPipeline::Original;

    // Glass records are interleaved at this UnrealGeo prefix during replay so
    // later topology hashes see the same already-broken panes as the live run.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 UnrealGeoOperationCountAtBreak = 0;

    // Replicated presentation age only. It is intentionally not SaveGame data,
    // so loading a durable topology ledger never replays stale shard bursts.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Glass")
    double ServerWorldTimeSecondsAtBreak = -1.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 SourceSectionIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 SourceRoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 SourceRoomId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 SourceFaceIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    FString TextureName;

    // Stable geometry fallback for old imported sections without RFL face ids.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    TArray<int64> TriangleHashes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    FVector WorldImpactPoint = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    FVector WorldImpactNormal = FVector::UpVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    FVector WorldImpulseDirection = FVector::ForwardVector;

    // RF's directional hit and radial face-break entry points launch pane
    // cells differently. Persist the entry-path distinction for replay.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    bool bUseDirectionalShardLaunch = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    float ImpulseStrength = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 RemovedTriangleCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int32 TopologySchemaVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int64 TopologyGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Glass")
    int64 TopologyHash = 0;
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Red Faction Glass"))
class UNREALRED_API URedFactionGlassPipelineSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    URedFactionGlassPipelineSettings();

    virtual FName GetCategoryName() const override;

    UPROPERTY(EditAnywhere, Config, Category="Glass")
    ERedFactionGlassPipeline DefaultGlassPipeline;
};

DECLARE_MULTICAST_DELEGATE_OneParam(
    FRedFactionGlassPipelineChanged,
    ERedFactionGlassPipeline);

UCLASS()
class UNREALRED_API URedFactionGlassPipelineSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Glass")
    void SetGlassPipeline(ERedFactionGlassPipeline NewPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Glass")
    ERedFactionGlassPipeline GetGlassPipeline() const
    {
        return GlassPipeline;
    }

    static ERedFactionGlassPipeline ResolveGlassPipeline(
        const UObject* WorldContextObject);
    static FString DescribeGlassPipeline(ERedFactionGlassPipeline Pipeline);

    FRedFactionGlassPipelineChanged& OnGlassPipelineChanged()
    {
        return GlassPipelineChanged;
    }

private:
    UPROPERTY(Transient)
    ERedFactionGlassPipeline GlassPipeline = ERedFactionGlassPipeline::Original;

    FRedFactionGlassPipelineChanged GlassPipelineChanged;
};

UNREALRED_API bool IsRedFactionGlassTextureName(const FString& TextureName);
