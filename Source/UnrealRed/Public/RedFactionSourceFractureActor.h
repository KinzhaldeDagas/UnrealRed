#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionAssetDestructionPipeline.h"
#include "RedFactionSourceFractureActor.generated.h"

class UPhysicalMaterial;
class UProceduralMeshComponent;
enum class ERedFactionGraphicsPipeline : uint8;

UCLASS()
class UNREALRED_API ARedFactionSourceFractureActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionSourceFractureActor();

    bool ConfigurePiece(
        const FRedFactionSourceFracturePieceState& InState,
        const FTransform& SourceTransform,
        FString& OutError);
    bool CapturePieceState(FRedFactionSourceFracturePieceState& OutState) const;
    bool CanApplyAuthenticatedRuntimeState(
        const FRedFactionSourceFracturePieceState& InState) const;
    void ApplyAuthenticatedRuntimeState(
        const FRedFactionSourceFracturePieceState& InState,
        const FTransform& SourceTransform);
    void SetPiecePaused(bool bPaused);
    void RefreshGraphicsPipelineVisual();
    void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline);

    int32 GetPieceId() const
    {
        return PieceState.PieceId;
    }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo Assets")
    TObjectPtr<UProceduralMeshComponent> PieceMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo Assets")
    FRedFactionSourceFracturePieceState PieceState;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionSourceFractureActorMemoryReleaseTest;
#endif

    bool BuildPieceGeometry(FString& OutError);
    void CapturePieceRuntimeFields(
        FRedFactionSourceFracturePieceState& InOutState) const;
    void ApplyPieceMotion();
    void ApplyRfPhysicsMaterial();
    void ReleaseRuntimeMemory();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);

    FTransform ImmutableSourceTransform = FTransform::Identity;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FVector PausedLinearVelocity = FVector::ZeroVector;
    FVector PausedAngularVelocityDegrees = FVector::ZeroVector;
    bool bPieceConfigured = false;
    bool bPiecePaused = false;
    bool bWasSleepingBeforePause = false;
    bool bPendingWorldReentryRestore = false;

    UPROPERTY(Transient)
    TObjectPtr<UPhysicalMaterial> RfPhysicsMaterial;
};
