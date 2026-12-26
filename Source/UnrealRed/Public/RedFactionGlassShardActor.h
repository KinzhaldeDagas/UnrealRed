#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionImportTypes.h"
#include "RedFactionGlassShardActor.generated.h"

class ARedFactionImportedLevelActor;
class UPhysicalMaterial;
class UPrimitiveComponent;
class UProceduralMeshComponent;
enum class ERedFactionGraphicsPipeline : uint8;

struct FRedFactionGlassTriangle
{
    FVector WorldPositions[3] = {
        FVector::ZeroVector,
        FVector::ZeroVector,
        FVector::ZeroVector};
    FVector2D UV0[3] = {
        FVector2D::ZeroVector,
        FVector2D::ZeroVector,
        FVector2D::ZeroVector};
    FLinearColor VertexColors[3] = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    FString TextureName;
};

struct FRedFactionOriginalGlassFragment
{
    FVector WorldPositions[4] = {
        FVector::ZeroVector,
        FVector::ZeroVector,
        FVector::ZeroVector,
        FVector::ZeroVector};
    FVector2D UV0[4] = {
        FVector2D::ZeroVector,
        FVector2D::ZeroVector,
        FVector2D::ZeroVector,
        FVector2D::ZeroVector};
    FLinearColor VertexColors[4] = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    int32 VertexCount = 4;
};

UCLASS()
class UNREALRED_API ARedFactionGlassShardActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionGlassShardActor();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline);

    static void RefreshOwnedShardGraphicsPipeline(
        ARedFactionImportedLevelActor* LevelActor,
        ERedFactionGraphicsPipeline GraphicsPipeline);

    static int32 SpawnOriginalBurst(
        UObject* WorldContextObject,
        ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldImpactPoint,
        const FVector& WorldImpactNormal,
        const FVector& WorldImpulseDirection,
        int32 BucketId,
        int32 RandomSeed);

    static int32 SpawnOriginalPaneFragments(
        UObject* WorldContextObject,
        ARedFactionImportedLevelActor* LevelActor,
        const TArray<FRedFactionGlassTriangle>& SourceTriangles,
        const FVector& WorldImpactPoint,
        const FVector& WorldImpulseDirection,
        bool bUseDirectionalLaunch,
        int32 BucketId,
        int32 RandomSeed);

    static int32 SpawnUnrealFragments(
        UObject* WorldContextObject,
        ARedFactionImportedLevelActor* LevelActor,
        const TArray<FRedFactionGlassTriangle>& SourceTriangles,
        const FVector& WorldImpactPoint,
        const FVector& WorldImpulseDirection,
        float ImpulseStrength,
        int32 BucketId,
        int32 RandomSeed);

    static int32 SpawnUnrealMeshFragments(
        UObject* WorldContextObject,
        ARedFactionImportedLevelActor* LevelActor,
        const FRedFactionMeshAsset& MeshAsset,
        const FTransform& SourceTransform,
        const FVector& WorldImpactPoint,
        const FVector& WorldImpulseDirection,
        float ImpulseStrength,
        int32 BucketId,
        int32 RandomSeed);

    // One piece of a cracked pane (RedFactionGlassPhysics.h).
    static ARedFactionGlassShardActor* SpawnPiece(
        ARedFactionImportedLevelActor* LevelActor,
        const FRedFactionGlassShape& Shape,
        const FRedFactionGlassPiece& Piece,
        float ThicknessCentimeters,
        const FVector& InitialVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LifetimeSeconds,
        int32 BucketId,
        int32 Generation);
    const FRedFactionGlassShape& GetPieceShape() const { return PieceShape; }
    const FRedFactionGlassPiece& GetPiece() const { return Piece; }
    int32 GetPieceGeneration() const { return PieceGeneration; }
    const FRedFactionMeshSection& GetShardSection() const { return ShardVisualSection; }
    const FRedFactionMeshSection& GetEdgeSection() const { return EdgeSection; }

    static void DestroyOwnedShards(
        ARedFactionImportedLevelActor* LevelActor);

    static int32 DestroyOwnedShardsInsideCutters(
        ARedFactionImportedLevelActor* LevelActor,
        const TArray<FVector>& WorldCutterOrigins,
        float CutterRadiusCentimeters);

    static int32 ReactivateOriginalShardsForRadialDamage(
        ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldOrigin,
        float RadiusCentimeters,
        int32 RandomSeed,
        int32 MaximumBreakSequenceExclusive);

    static bool HasRestingOriginalPaneShardContact(
        UWorld* World,
        const FVector& WorldPosition,
        float ContactRadiusCentimeters);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Glass")
    TObjectPtr<UProceduralMeshComponent> ShardMeshComponent;

    int32 GetBucketId() const
    {
        return BucketId;
    }

    bool UsesBoundedGlassRegistry() const
    {
        return bUsesBoundedGlassRegistry;
    }

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UFUNCTION()
    void HandleChaosShardHit(
        UPrimitiveComponent* HitComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComponent,
        FVector NormalImpulse,
        const FHitResult& Hit);

    bool ConfigureOriginalShard(
        float ShardSizeCentimeters,
        const FVector& InitialVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LifetimeSeconds,
        FString& OutError);
    bool ConfigureOriginalPaneShard(
        const FRedFactionOriginalGlassFragment& Fragment,
        const FVector& InitialVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LaunchDelaySeconds,
        int32 CollisionCount,
        int32 MotionRandomSeed,
        FString& OutError);
    bool ConfigureChaosShard(
        const FRedFactionGlassTriangle& Triangle,
        float ThicknessCentimeters,
        const FVector& InitialVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LifetimeSeconds,
        FString& OutError);
    void StartChaosBody(
        const TArray<FVector>& CollisionConvex,
        float AreaSquareCentimeters,
        float ThicknessCentimeters,
        const FVector& InitialVelocity,
        const FVector& InitialAngularVelocityDegrees,
        float LifetimeSeconds);
    bool BuildShardVisual(
        const FRedFactionMeshSection& Section,
        FString& OutError);
    void ApplyChaosPhysicalMaterial();
    void PresentUnrealGlassImpact(
        const FVector& WorldLocation,
        float ImpactSpeedCentimeters);
    void ApplyOriginalPaneContactDamage();
    void HandleGraphicsPipelineChanged(
        ERedFactionGraphicsPipeline NewPipeline);

public:
    static void PlayOriginalGlassFoley(
        UWorld* World,
        const FString& SoundSetName,
        const FVector& WorldLocation,
        float VolumeMultiplier = 1.0f);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionGlassShardGraphicsPipelineTransitionTest;
#endif

    void SetShardPaused(bool bPaused);

    UPROPERTY(Transient)
    TObjectPtr<UPhysicalMaterial> GlassPhysicalMaterial;

    FRedFactionMeshSection ShardVisualSection;
    TWeakObjectPtr<ARedFactionImportedLevelActor> OwningLevelActor;
    FDelegateHandle GraphicsPipelineChangedHandle;
    ERedFactionGlassPipeline Pipeline = ERedFactionGlassPipeline::Original;
    FVector ManualVelocity = FVector::ZeroVector;
    FVector ManualAngularVelocityDegrees = FVector::ZeroVector;
    FVector PausedLinearVelocity = FVector::ZeroVector;
    FVector PausedAngularVelocityDegrees = FVector::ZeroVector;
    float RemainingLifetimeSeconds = 0.0f;
    float CurrentElasticity = 0.5f;
    float CurrentFriction = 0.2f;
    float OriginalContactRadiusCentimeters = 0.0f;
    float RemainingLaunchDelaySeconds = 0.0f;
    double SpawnWorldTimeSeconds = 0.0;
    int32 BucketId = INDEX_NONE;
    int32 SourceBreakSequence = INDEX_NONE;
    int32 RemainingCollisionCount = 0;
    FRandomStream ManualMotionRandomStream;
    bool bShardConfigured = false;
    bool bShardPaused = false;
    bool bWasSleepingBeforePause = false;
    bool bUseRetailPanePhysics = false;
    bool bShardAtRest = false;
    bool bOriginalContactDamageConsumed = false;
    bool bUsesBoundedGlassRegistry = false;
    FRedFactionGlassShape PieceShape;
    FRedFactionGlassPiece Piece;
    FRedFactionMeshSection EdgeSection;
    int32 PieceGeneration = INDEX_NONE; // Only pieces of a cracked pane have one.
};
