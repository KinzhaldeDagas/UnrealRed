#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionWeaponImpactDecalActor.generated.h"

class APawn;
class ARedFactionImportedLevelActor;
class UProceduralMeshComponent;
enum class ERedFactionGraphicsPipeline : uint8;

UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionWeaponImpactDecalActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionWeaponImpactDecalActor();

    void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline);

    static void RefreshOwnedImpactDecalGraphicsPipeline(
        ARedFactionImportedLevelActor* LevelActor,
        ERedFactionGraphicsPipeline GraphicsPipeline);

    bool ConfigureImpactDecal(
        const FString& BitmapName,
        const FVector& SizeCentimeters,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        FString& OutError);

    static bool SpawnImpactDecal(
        UObject* WorldContextObject,
        AActor* Owner,
        APawn* Instigator,
        ARedFactionImportedLevelActor* SupportingLevelActor,
        const FVector& ImpactLocation,
        const FString& SurfaceTextureName,
        bool bRicochet,
        const FString& ScorchBitmapName,
        const FVector& ScorchSizeCentimeters,
        const FString& GlassBitmapName,
        const FVector& GlassSizeCentimeters,
        const FString& RicochetBitmapName,
        const FVector& RicochetSizeCentimeters,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        FString& OutError);

    static int32 DestroyOwnedDecalsInsideCutters(
        ARedFactionImportedLevelActor* LevelActor,
        const TArray<FVector>& WorldCutterOrigins,
        float CutterRadiusCentimeters);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> DecalMeshComponent;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionImpactDecalRuntimeMemoryReleaseTest;
#endif

    void ReleaseRuntimeMemory();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    void ScheduleSupportingSurfaceValidation();
    void ValidateSupportingSurface();

    FString ConfiguredBitmapName;
    FVector ConfiguredSizeCentimeters = FVector::ZeroVector;
    FVector ConfiguredSurfaceNormal = FVector::UpVector;
    FVector ConfiguredForwardDirection = FVector::ForwardVector;
    FVector ConfiguredImpactLocation = FVector::ZeroVector;
    TWeakObjectPtr<ARedFactionImportedLevelActor> SupportingLevelActor;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FTimerHandle SupportingSurfaceValidationTimerHandle;
    int32 SupportingSurfaceValidationAttemptsRemaining = 0;
    int32 SupportingSurfaceValidationMissCount = 0;
    bool bDecalConfigured = false;
};
