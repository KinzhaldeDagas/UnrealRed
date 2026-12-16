#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionClutterDebrisActor.generated.h"

class UPhysicalMaterial;
class UPrimitiveComponent;

/**
 * Local, short-lived type-3 presentation for one authored clutter debris
 * submesh. Durable clutter life/state remains authority-owned by the source
 * imported-mesh actor; every visible peer simulates these pieces locally.
 */
UCLASS()
class UNREALRED_API ARedFactionClutterDebrisActor : public ARedFactionImportedMeshActor
{
    GENERATED_BODY()

public:
    ARedFactionClutterDebrisActor();

    // RF casing launch state; collision/settling uses the shared Chaos debris adapter.
    static ARedFactionClutterDebrisActor* SpawnWeaponShell(
        AActor* SourceActor,
        const FRedFactionMeshAsset& ShellMesh,
        const FTransform& EjectTransform,
        const FVector& LinearVelocity,
        const FVector& AngularVelocityDegrees,
        float LifetimeSeconds,
        const FString& SoundSetName);

    // Shared cosmetic physical debris for shell casings and reload magazines.
    // RF constructor mass is independent of authored visual mesh scale.
    static ARedFactionClutterDebrisActor* SpawnWeaponEjecta(
        AActor* SourceActor,
        const FRedFactionMeshAsset& Mesh,
        const FTransform& EjectTransform,
        const FVector& LinearVelocity,
        const FVector& AngularVelocityDegrees,
        float LifetimeSeconds,
        float MassKilograms,
        const FString& SoundSetName);

    static int32 SpawnDecodedPieces(
        AActor* SourceActor,
        const FRedFactionMeshAsset& SourceMeshAsset,
        float DebrisVelocityRfUnits,
        int64 SourceClutterUid,
        const FString& InDebrisSoundSetName,
        const FString& SourceMaterialName,
        float MaximumLifetimeSeconds = 4.0f);

    bool ConfigureDebrisPiece(
        const FRedFactionMeshAsset& SourceMeshAsset,
        int32 SourceSubmeshIndex,
        const FVector& InitialLinearVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LifetimeSeconds,
        const FString& InDebrisSoundSetName,
        const FString& SourceMaterialName,
        FString& OutError);

    virtual void RefreshGraphicsPipelineVisual() override;
    virtual void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline) override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UFUNCTION()
    void HandleDebrisHit(
        UPrimitiveComponent* HitComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComponent,
        FVector NormalImpulse,
        const FHitResult& Hit);

    void PresentBounceSound(const FVector& WorldLocation);
    void ApplyDecodedBounceMaterial();

    UPROPERTY(Transient)
    FRedFactionMeshAsset DecodedPieceMeshAsset;

    UPROPERTY(Transient)
    TArray<FRedFactionMeshSection> DecodedPieceVisualSections;
    TArray<FVector> CollisionConvexCorners;
    FVector PendingLinearVelocity = FVector::ZeroVector;
    FVector PendingAngularVelocityDegrees = FVector::ZeroVector;
    FString DebrisSoundSetName;
    float PendingLifetimeSeconds = 0.4f;
    float CurrentRestitution = 0.5f;
    float CurrentFriction = 0.5f;
    float PhysicalDensityGramsPerCubicCentimeter = 2.5f;
    double NextBounceSoundTimeSeconds = 0.0;
    bool bPendingSleepingAfterWorldReentry = false;
    bool bWeaponEjecta = false;
    float WeaponEjectaMassKilograms = 0.1f;

    UPROPERTY(Transient)
    TObjectPtr<UPhysicalMaterial> BouncePhysicalMaterial;
};
