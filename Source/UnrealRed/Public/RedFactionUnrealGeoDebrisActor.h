#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "RedFactionMaterialPhysics.h"
#include "RedFactionUnrealGeoDebrisGeometry.h"
#include "RedFactionUnrealGeoPipeline.h"
#include "RedFactionUnrealGeoDebrisActor.generated.h"

class UProceduralMeshComponent;
class UPhysicalMaterial;
class UPrimitiveComponent;
class FLifetimeProperty;
enum class ERedFactionGraphicsPipeline : uint8;

USTRUCT()
struct FUnrealGeoRemovedFragment
{
    GENERATED_BODY()

    // The clipping path captures an open piece of the receiving surface only
    // to locate RF impact presentation. This is not detached-solid geometry.
    TArray<FVector> LocalVertices;
    FVector LocalNormal = FVector::ZeroVector;
    FString TextureName;
    // The same clipped boundary evidence feeds presentation and RF mode-3
    // generated-face classification. Preserve its pre-cut world identity so a
    // later operation can distinguish original RFL faces from an older cutter
    // surface without reinterpreting either one as detached debris.
    int32 SourceSectionIndex = INDEX_NONE;
    int32 SourceFaceIndex = INDEX_NONE;
    int32 SourceRoomIndex = INDEX_NONE;
    int32 SourceRoomId = INDEX_NONE;
    ERedFactionSurfaceProvenance Provenance =
        ERedFactionSurfaceProvenance::OriginalWorld;
    EUnrealGeoDestructionPipeline Pipeline =
        EUnrealGeoDestructionPipeline::Unspecified;
    int32 SourceOperationSequence = INDEX_NONE;
};

UENUM(BlueprintType)
enum class EUnrealGeoDebrisGeometryKind : uint8
{
    // Serialized compatibility value for debris created before geometry kinds
    // were separated. It is never accepted as authoritative persistent debris.
    LegacySynthetic,
    // RF's bounded, short-lived eight-vertex impact presentation chunk.
    RfImpactChunk,
    // Validated exact post-CSG connected solid payload.
    DetachedClosedSolid,
};

USTRUCT(BlueprintType)
struct FUnrealGeoDebrisState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 DebrisId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 OperationSequence = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    EUnrealGeoDestructionPipeline Pipeline = EUnrealGeoDestructionPipeline::Unspecified;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    EUnrealGeoDebrisGeometryKind GeometryKind = EUnrealGeoDebrisGeometryKind::LegacySynthetic;

    // RF.exe uses a fixed ten-entry id table. Validated detached GeoMod solids
    // are always Rock id 1; transient impact chunks remain independently typed.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    ERedFactionMaterialId PhysicsMaterialId = ERedFactionMaterialId::Default;

    // RF decays the body's restitution scalar by 0.8 after ordinary impacts.
    // Persist the mutable value independently of the immutable material id.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float CurrentRestitution = 0.5f;

    // Persistent debris is reserved for geometry proven to be a detached,
    // closed component of the destructible solid. Legacy planar source shards
    // deserialize false and are discarded by the persistence migration.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bRepresentsDetachedClosedSolid = false;

    // True only when Unreal pipeline support analysis detached this exact
    // post-CSG component for persistent Chaos simulation.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bStructuralCollapse = false;

    // Positive deterministic hash of the exact local mesh payload. It remains
    // zero for transient impact chunks and is verified before persistent spawn.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int64 GeometryHash = 0;

    // Actual post-CSG polygons grouped by RF texture/material. This payload is
    // the rendered mesh; it is never interpreted as a model-swap reference.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FUnrealGeoDebrisMeshSection> MeshSections;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector WorldLocation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FRotator WorldRotation = FRotator::ZeroRotator;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector HalfExtent = FVector(12.0);

    // RF impact chunks use size = random^3 * 0.2 + 0.05 RF units. Stored in
    // centimeters after applying the importer's exact 100 cm/RF-unit scale.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float RfImpactChunkSize = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float TransientLifetimeSeconds = 0.0f;

    // Legacy compatibility payload. Production RF impact chunks do not extrude
    // this polygon; persistence migration discards these old planar slabs.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FVector> SourcePolygon;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float SourceThickness = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector LinearVelocity = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector AngularVelocityDegrees = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FString TextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float MassKg = 5.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 TextureWidth = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 TextureHeight = 0;

    // Serialized compatibility payload from the pre-decode projection path.
    // RF impact chunks use TextureWidth/TextureHeight and numerator 32.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float TextureWorldScale = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bSleeping = false;
};

UCLASS()
class UNREALRED_API ARedFactionUnrealGeoDebrisActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionUnrealGeoDebrisActor();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool ConfigureShard(const FUnrealGeoDebrisState& InState, FString& OutError);
    FUnrealGeoDebrisState CaptureShardState() const;
    bool CaptureShardRuntimeState(FUnrealGeoDebrisState& InOutState) const;
    void SetShardPaused(bool bPaused);
    void RefreshGraphicsPipelineVisual();
    void RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline GraphicsPipeline);

    int32 GetDebrisId() const
    {
        return DebrisState.DebrisId;
    }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    TObjectPtr<UProceduralMeshComponent> DebrisMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_DebrisState, Category="Red Faction|UnrealGeo")
    FUnrealGeoDebrisState DebrisState;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionUnrealGeoDebrisRuntimeMemoryReleaseTest;
#endif

    UFUNCTION()
    void OnRep_DebrisState();

    UFUNCTION()
    void HandleDebrisHit(
        UPrimitiveComponent* HitComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComponent,
        FVector NormalImpulse,
        const FHitResult& Hit);

    void ReleaseRuntimeMemory();
    bool BuildShardGeometry(FString& OutError);
    void CaptureShardRuntimeFields(FUnrealGeoDebrisState& InOutState) const;
    void ApplyShardMotion();
    void ApplyRfPhysicsMaterial();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);

    FDelegateHandle GraphicsPipelineChangedHandle;
    bool bShardConfigured = false;
    bool bShardPaused = false;
    bool bWasSleepingBeforePause = false;
    bool bPendingWorldReentryRestore = false;
    FVector PausedLinearVelocity = FVector::ZeroVector;
    FVector PausedAngularVelocityDegrees = FVector::ZeroVector;

    UPROPERTY(Transient)
    TObjectPtr<UPhysicalMaterial> RfPhysicsMaterial;
};
