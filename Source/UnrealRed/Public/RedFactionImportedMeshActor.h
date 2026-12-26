#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionAssetDestructionPipeline.h"
#include "RedFactionImportTypes.h"
#include "RedFactionImportedMeshActor.generated.h"

class ARedFactionImportedLevelActor;
class ARedFactionSourceFractureActor;
class UProceduralMeshComponent;
class USphereComponent;
enum class ERedFactionGraphicsPipeline : uint8;

UCLASS()
class UNREALRED_API ARedFactionImportedMeshActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionImportedMeshActor();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import")
    bool ImportNow(FString& OutError);

    bool BuildFromDecodedMeshAsset(
        const FRedFactionMeshAsset& MeshAsset,
        FString& OutError,
        TArray<FRedFactionMeshSection>* OutVisualSections = nullptr);

    bool ConfigureDecodedClutter(
        int32 InSourceClutterIndex,
        int64 InSourceClutterUid,
        const FRedFactionClutterClassDefinition& Definition,
        const FRedFactionClutterClassDefinition* CorpseDefinition,
        float InCurrentLife,
        bool bInDestroyed,
        const FString& InActiveVisualMeshFilename,
        int32 InActiveSkinIndex,
        FString& OutError);

    void SetMissionDamageProtected(bool bProtected) { bClutterInvulnerable = bProtected; SetCanBeDamaged(!bCombatDestroyed && !bProtected); }
    bool IsMissionDamageProtected() const { return bClutterInvulnerable; }
    // Breaks the original way when its model cannot be cut into pieces.
    virtual bool BreaksWithoutPieces() const { return false; }
    // Falls down dead instead of breaking or vanishing.
    virtual bool LeavesBody() const { return false; }
    // Some parts of a creature are softer than others.
    virtual float GetHitFactor(const FString& DamageTypeName, const FVector& WorldPoint) const { return 1.0f; }
    virtual void HandleHurt(float Damage, AActor* DamageSource) {}
    // An entity of the level that is damaged and removed like clutter.
    virtual bool IsLevelEntity() const { return false; }
    void ClearMissionDamageProtection() { SetMissionDamageProtected(MaximumClutterLife < 0.0f); }
    void SetMissionInactive(bool bInactive);
    bool IsMissionInactive() const { return bMissionInactive; }
    virtual void SetActorHiddenInGame(bool bNewHidden) override;

    bool ApplyDecodedWeaponDamage(
        float Damage,
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FVector& WorldImpactPoint,
        FString& OutError);

    bool ApplyReplicatedClutterState(
        float InCurrentLife,
        bool bInDestroyed,
        const FString& InActiveVisualMeshFilename,
        int32 InActiveSkinIndex,
        ERedFactionAssetDestructionPipeline InAssetPipeline,
        const FRedFactionSourceFractureState& InSourceFractureState,
        bool bPresentDestruction,
        FString& OutError);

    bool CaptureSourceFractureState(
        FRedFactionSourceFractureState& OutState) const;
    void SetSourceFracturePaused(bool bPaused);
    void UpdateDecodedClutterDeath();
    void PresentReplicatedClutterExplosion();

    bool IsDecodedClutterDamageCandidate() const
    {
        return SourceClutterIndex != INDEX_NONE &&
            !bMissionInactive &&
            !bCombatDestroyed &&
            !bClutterDestructionPending &&
            !bClutterInvulnerable;
    }

    bool IsDirectionalDeathClearanceObstacle() const
    {
        return SourceClutterIndex != INDEX_NONE &&
            !bMissionInactive &&
            bCurrentClutterObjectCollision;
    }

    float GetDirectionalDeathClearanceRadius() const;

    float GetRetailCollisionRadius() const;

    int32 GetSourceClutterIndex() const
    {
        return SourceClutterIndex;
    }

    float GetCurrentClutterLife() const { return CurrentClutterLife; }
    bool IsClutterDestroyed() const { return bCombatDestroyed; }

    int64 GetSourceClutterUid() const
    {
        return SourceClutterUid;
    }

    const TArray<FRedFactionMeshSection>& GetDecodedVisualSections() const { return DecodedVisualSections; }

    const FString& GetDecodedMaterialName() const
    {
        return ClutterMaterialName;
    }

    int64 GetSourceGeometryHash() const
    {
        return SourceGeometryHash;
    }

    ERedFactionAssetDestructionPipeline GetCommittedAssetDestructionPipeline() const
    {
        return CommittedAssetDestructionPipeline;
    }

    int32 GetActiveClutterSkinIndex() const
    {
        return ActiveClutterSkinIndex;
    }

    int32 GetDecodedClutterSkinCount() const
    {
        return ClutterSkins.Num();
    }

    bool ToggleDecodedClutterSkin(FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    // Null restores the source vertex colours.
    void ApplyNonWorldLighting(const class ARedFactionImportedLevelActor* OriginalLighting);
    virtual void RefreshGraphicsPipelineVisual();

    virtual void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

private:
    bool bMissionInactive = false;
    bool bRequestedActorHidden = false;
    bool bRequestedWeaponCollision = false;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionImportedMeshRuntimeMemoryReleaseTest;
    friend class FRedFactionUnrealGeoAssetDeathRouteTest;
    friend class FRedFactionMissionWhenDeadTargetsTest;
    friend class FRedFactionMissionProtectionTest;
#endif

    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    void ReleaseRuntimeMemory();

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    TObjectPtr<UProceduralMeshComponent> ProceduralMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    TArray<TObjectPtr<USphereComponent>> CollisionSphereComponents;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    FString VirtualMeshFileName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    int32 LodIndex;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bCreateCollision;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bPreferDecodedCollisionSpheres;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bImportOnBeginPlay;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    int32 SourceClutterIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    int64 SourceClutterUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    FString SourceClutterClassName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    FString ClutterMaterialName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    float CurrentClutterLife = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    float MaximumClutterLife = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    bool bClutterInvulnerable = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    bool bCombatDestroyed = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo Assets")
    int64 SourceGeometryHash = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo Assets")
    ERedFactionAssetDestructionPipeline CommittedAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo Assets")
    FRedFactionSourceFractureState SourceFractureState;

private:
    bool EnterDecodedClutterDestroyedState(
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FVector& WorldImpactPoint,
        bool bPresentDestruction,
        FString& OutError);
    bool EnterUnrealGeoAssetDestroyedState(
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FVector& WorldImpactPoint,
        bool bPresentDestruction,
        FString& OutError);
    bool PrepareSourceFractureSnapshot(
        const FRedFactionMeshAsset& MeshAsset,
        FString& OutError);
    bool SpawnSourceFractureActors(
        const FRedFactionSourceFractureState& FractureState,
        FString& OutError);
    void ClearSourceFractureActors();
    bool BeginDecodedClutterDestruction(
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FVector& WorldImpactPoint,
        bool bPresentDestruction,
        FString& OutError);
    void CompletePendingDecodedClutterDestruction();
protected:
    void ConfigureCurrentCollision(bool bEnableWeaponCollision);
private:
    void PresentDecodedClutterDestruction(
        AActor* DamageSource,
        const FVector& WorldImpactPoint,
        bool bReplicatedExplosion = false);
    void ScheduleDecodedClutterDeathEffects(bool bPresentDestruction);
    void PresentDecodedClutterDebris();
    void ClearDecodedClutterVisual();
    bool IsUsingDecodedDebrisVisual(const FString& VisualMeshFilename) const;
    bool ApplyDecodedClutterSkinIndex(int32 SkinIndex, FString& OutError);

    FDelegateHandle GraphicsPipelineChangedHandle;
    bool bPendingWorldReentryGraphicsRefresh = false;
    UPROPERTY(Transient)
    TArray<FRedFactionMeshSection> DecodedVisualSections;
    TMap<FString, float> ClutterDamageTypeFactors;
    TArray<FRedFactionClutterSkinDefinition> ClutterSkins;
    TArray<FRedFactionMeshSection> SourceFractureSections;
    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionSourceFractureActor>> SpawnedSourceFractureActors;
    FString OriginalClutterMeshFilename;
    FString CorpseClutterClassName;
    FString CorpseClutterMeshFilename;
    FString DebrisClutterMeshFilename;
    FString DebrisSoundSetName;
    FString ExplodeAnimationName;
    FString PendingClutterDamageTypeName;
    int32 ActiveClutterSkinIndex = INDEX_NONE;
    FVector ExplodeOffsetSourceUnits = FVector::ZeroVector;
    float AuthoredClutterObjectRadius = -1.0f;
    float CorpseClutterObjectRadius = -1.0f;
    float DecodedMeshCollisionRadius = 0.0f;
    float ExplodeAnimationRadius = 1.0f;
    float ExplodeDamage = 1.0f;
    float DebrisVelocity = 8.0f;
    bool bOriginalClutterCollision = false;
    bool bOriginalClutterObjectCollision = false;
    bool bCorpseClutterCollision = false;
    bool bCorpseClutterObjectCollision = false;
    bool bCurrentClutterObjectCollision = false;
    bool bClutterShatters = false;
    bool bClutterDestructionPending = false;
    bool bClutterDebrisPresented = false;
    bool bGlassShatterPresented = false;
    bool bClutterDeathEffectUpdatesPending = false;
    bool bPresentPendingClutterDeathEffects = false;
    int64 ClutterDeathEffectDeadline = -1;
    int64 ClutterDeathEffectGeneration = -1;
};
