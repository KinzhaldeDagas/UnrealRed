#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionAssetDestructionPipeline.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportTypes.h"
#include "RedFactionUnHideRuntime.h"
#include "RedFactionTriggerInsideTime.h"
#include "RedFactionTriggerUse.h"
#include "RedFactionAirlockRuntime.h"
#include "RedFactionRuntimeGeometry.h"
#include "RedFactionUnrealGeoDebrisActor.h"
#include "RedFactionUnrealGeoTopology.h"
#include "RedFactionShadowReceiverState.h"
#include "RedFactionHUDMessageState.h"
#include "RedFactionClutterExplosionClock.h"
#include "RedFactionImportedLevelActor.generated.h"

struct FRedFactionMoverEffect;
struct FRedFactionNativeConstructorRoomReceipt;
struct FRedFactionNativeGeometryWorldContactInput;
struct FRedFactionNativeGeometryWorldContactResult;
struct FRedFactionNativeMovingSolidBirthCohort;
struct FRedFactionNativeGeometryScene;
struct FRedFactionNativeGeometryShapeSweepInput;
struct FRedFactionNativeGeometryShapeSweepResult;
enum class ERedFactionNativeGeometrySweepStatus : uint8;
enum class ERedFactionNativePushRegionStatus : uint8;
struct FRedFactionMoverOccupancyState;
class ARedFactionSkyActor;
enum class ERedFactionSkyKind : uint8;
class ARedFactionMovingGeometryActor;
class FRedFactionBouncedLight;
namespace RedFactionBouncedLight { struct FLamp; struct FLevelShape; }
class FRedFactionOriginalAINavigationScene;
class UProceduralMeshComponent;
class UArrowComponent;
class UAudioComponent;
class UBoxComponent;
class UActorComponent;
class UPrimitiveComponent;
class USceneComponent;
class USpotLightComponent;
class UMaterialInstanceDynamic;
class USoundWaveProcedural;
class ARedFactionBrowserCharacter;
class ARedFactionWeaponPickupActor;
class ARedFactionVfxItemActor;
struct FRedFactionNativeMissionImportLease;
struct FRedFactionDroppedWeaponPickup;
class ARedFactionImportedMeshActor;
class AActor;
class ACharacter;
class ANavMeshBoundsVolume;
class APostProcessVolume;
class ASkyAtmosphere;
class FLifetimeProperty;
class FUnrealGeoMixedPipelineReplayTest;
class FRedFactionDm01UnrealGeoRegionalCutTest;
class FRedFactionGeoRegionVisualizationTest;
class FRedFactionRetailUnrealGeoLiveCutTest;
class FRedFactionOriginalTransientWorldLightRegistryTest;
class FRedFactionUnrealPbrWholeMeshReconciliationTest;

// Derived from committed removed boundary fragments, rebuilt during replay.
// Presentation evidence only; never part of the saved/network cutter schema.
struct FUnrealGeoApertureOpening
{
    FVector WorldCenter = FVector::ZeroVector;
    FVector WorldInwardDirection = FVector::ZeroVector;
    float Radius = 0;
    int32 Sequence = INDEX_NONE;
};

// Conservative directional checkpoint used while the complete decoded RF
// split/classify/action-table BRep is brought online. Each interval represents
// one verified run of current world solid along the cutter axis.
struct FUnrealGeoMode3SolidInterval
{
    FPlane EntryPlane = FPlane(FVector::ZeroVector, FVector::ForwardVector);
    FPlane ExitPlane = FPlane(FVector::ZeroVector, FVector::ForwardVector);
    double EntryAxisDistance = 0.0;
    double ExitAxisDistance = 0.0;
    bool bHasExit = false;
};

enum class ERedFactionSceneInteractionKind : uint8
{
    Door,
    Ladder,
    MissionTrigger,
    SwitchTarget
};

struct FRedFactionSceneInteractionRuntime
{
    ERedFactionSceneInteractionKind Kind = ERedFactionSceneInteractionKind::Door;
    int32 VolumeIndex = INDEX_NONE;
    int32 SourceTriggerIndex = INDEX_NONE;
    int32 SourceClutterIndex = INDEX_NONE;
    int64 SourceUid = 0;
    FString SourceName;
    TArray<int32> LinkedIds;
    int32 UseClutterIndex = INDEX_NONE;
    TArray<int32> LinkedClutterIndices;
    bool bNpcActivates = false;
    bool bOpen = false;
    float LastUseTimeSeconds = -1000.0f;

    // UE overlap delegates can report more than one body/component for an actor.
    // Count them to retain contact candidates until every component has left.
    // Activation cadence and InsideTime are shared trigger state, not entry latches.
    TMap<TWeakObjectPtr<AActor>, int32> MissionTriggerOverlapCounts;
};

// Standalone handoff for the decoded Load_Level event. The raw flag is kept
// opaque until RF.exe's two carryover branches are decoded far enough to map
// them without guessing.
struct FRedFactionImportedLevelTransitionRequest
{
    int64 SourceEventUid = 0;
    FString AuthoredLevelToken;
    FString LogicalLevelFileName;
    FVector SourceEventPosition = FVector::ZeroVector;
    int32 RawBooleanParameter0 = 0;
};

// Presentation-only view of RF's fixed world-target registry. The level actor
// owns source identity and trigger admission; the HUD owns projection and the
// staggered visibility cache.
struct FRedFactionRetailHUDTargetSnapshot
{
    TWeakObjectPtr<AActor> TargetActor;
    int32 RegistryIndex = INDEX_NONE;
    int64 ClutterUid = 0;
    int64 TriggerUid = 0;
    bool bActivationEligible = true;
    bool bRedDeadlineActive = false;
};

struct FRedFactionRetailHUDTargetBinding
{
    TWeakObjectPtr<ARedFactionImportedMeshActor> TargetActor;
    int32 SourceClutterIndex = INDEX_NONE;
    int32 SourceTriggerIndex = INDEX_NONE;
};

// Presentation-only state for easing Unreal environment changes as the view
// crosses decoded RF room boundaries. It never alters authored room/light data
// and is discarded whenever Original owns the environment.
struct FRedFactionModernEnvironmentPresentationState
{
    float DirectionalIntensity = 0.0f;
    float SkyIntensity = 0.0f;
    FLinearColor SkyColor = FLinearColor::Black;
    float DirectionalIndirectIntensity = 1.0f;
    float SkyIndirectIntensity = 1.0f;
    float IndirectLightingIntensity = 1.0f;
    float ExposureBias = 0.0f;
    float SkylightLeaking = 0.0f;
    FLinearColor SkylightLeakingTint = FLinearColor::Black;
};

// Runtime-only projected receiver packet. Positions and normals are expressed
// in world space so callers can choose their own transient component transform.
struct FRedFactionOriginalProjectedShadowReceiverMesh
{
    TArray<FVector> Positions;
    TArray<int32> Indices;
    TArray<FVector> Normals;
    TArray<FVector2D> UV0;
    TArray<FLinearColor> VertexColors;
    int32 TotalPolygonCount = 0;
    int32 BroadPhaseTestedPolygonCount = 0;
    int32 BroadPhaseCandidatePolygonCount = 0;
    int32 VisitedPolygonCount = 0;
    int32 ClippedPolygonCount = 0;
    int32 RejectedPortalCount = 0;
    int32 RejectedFaceFlagCount = 0;
    int32 RejectedOversizedPolygonCount = 0;
    bool bUsedSpatialIndex = false;
    int32 RegisteredMovingSolidCount = 0;
    int32 MatchedMovingSolidCount = 0;
    int32 ClippedMovingPolygonCount = 0;

    void Reset()
    {
        *this = FRedFactionOriginalProjectedShadowReceiverMesh();
    }
};

// Captured presentation inputs for the existing category-1 projectile registry.
// Keep scaled float RGB: converting these channels through FColor loses energy.
struct FRedFactionOriginalNonWorldPointLight
{
    FVector WorldPosition;
    float RangeSourceUnits;
    FLinearColor ScaledRgb;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeLightState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    int64 LightUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    bool bEnabled = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    float CurrentIntensityMultiplier = 1.0f;

    // Retail byte +0x90: true selects the slot-6 endpoint and its slot-7/8
    // interval pair; false selects slot 9 and the slot-10/11 pair.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    bool bChangingIntensityUsesSlot6State = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    float ChangingIntensityIntervalSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    float ChangingIntensityElapsedSeconds = 0.0f;

    // The shared RF CRT stream exists, but changing-light draw hookup and
    // cross-consumer call order remain unported. This compatibility sequence
    // preserves the current transport adapter's phase across presentation changes.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Lighting")
    int32 ChangingIntensityRandomSequence = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeClutterState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    int64 ClutterUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    float CurrentLife = -1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    FString ActiveVisualMeshFilename;

    // Retail clutter object +0x2BC. -1 means no authored skin was selected.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    int32 ActiveSkinIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Combat")
    bool bDestroyed = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    ERedFactionAssetDestructionPipeline AssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo Assets")
    FRedFactionSourceFractureState SourceFractureState;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimePickupState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    int64 ItemUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    int32 ItemIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    bool bActive = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    bool bRespawnPending = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    bool bRespawnTimerPaused = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    float RespawnRemainingSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    double StateServerWorldTimeSeconds = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    int64 StateRevision = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    int32 WeaponsStayConsumerCount = 0;
};

// Pickup state is wrapped with the level generation so an array delivered
// during RFL replacement can never be interpreted against another item table.
USTRUCT(BlueprintType)
struct FRedFactionRuntimePickupStatePayload
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Items")
    TArray<FRedFactionRuntimePickupState> States;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeTriggerState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int32 TriggerIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int64 TriggerUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int32 ActivationCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    bool bExhausted = false;

    // RF trigger +0x2B0 bit 0x10; independently enabled by mission forwarding.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    bool bForwardDisabled = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    float CooldownRemainingSeconds = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    float ResetRemainingSeconds = 0.0f;

    // A zero-second reset is still armed and expires in the lifecycle update.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    bool bResetArmed = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    double StateServerWorldTimeSeconds = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int64 StateRevision = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeTriggerStatePayload
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Triggers")
    TArray<FRedFactionRuntimeTriggerState> States;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeSwitchState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int64 EventUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int32 CurrentState = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int32 ActivationCount = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeAmbientState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int64 SoundUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    bool bEnabled = true;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimePushRegionState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int32 RegionIndex = INDEX_NONE;

    // Preserve the serialized uint32 identity, including its high bit and UID 0.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int64 RegionUid = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    bool bEnabled = true;
};

// UID-keyed mission owner state is independent of presentation arrays. The
// generation prevents a late payload from being interpreted against another RFL.
USTRUCT()
struct FRedFactionMissionMusicState
{
    GENERATED_BODY()

    UPROPERTY() int64 LevelGeneration = 0;
    UPROPERTY() int32 EventIndex = INDEX_NONE;
    // Counts the music events of the level, so that the same track can repeat.
    UPROPERTY() int32 Revision = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRuntimeMissionStatePayload
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int64 LevelGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    int64 StateRevision = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    TArray<FRedFactionRuntimeSwitchState> SwitchStates;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    TArray<FRedFactionRuntimeAmbientState> AmbientStates;

    // Retain source order and duplicate UIDs; native UID lookup changes only
    // the first matching record, while containment visits every record.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|Mission")
    TArray<FRedFactionRuntimePushRegionState> PushRegionStates;
};

// Authoritative identity for the imported procedural world. Keep this limited
// to inputs that alter the baseline mesh/collision topology or deterministic
// UnrealGeo replay; marker and presentation preferences remain local.
USTRUCT(BlueprintType)
struct FRedFactionImportedLevelDescriptor
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    FString LogicalLevelFileName;

    // The server stamps the exact selected-install RFL payload. A client with
    // a same-named map from another install/mod must fail closed.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int64 ContentByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int64 ContentHash = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int32 RoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bIncludeTransparent = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bIncludeSkyRooms = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bCreateCollision = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bEnableUnrealGeo = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bEnableGeomod = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int32 MaxUnrealGeoOperations = 128;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bUnlimitedUnrealGeoOperations = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    bool bPartitionLargeUnrealGeoSections = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    float UnrealGeoChunkSize = 1600.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int32 UnrealGeoMaxTrianglesPerChunk = 512;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int32 UnrealGeoTunnelSides = 12;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    float UnrealGeoTextureWorldScale = 32.0f;

    // Zero means that no successful authoritative import has been published.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    int64 Generation = 0;
};

UENUM(BlueprintType)
enum class EUnrealGeoOperationKind : uint8
{
    Sphere,
    Crater,
    Tunnel
};

UENUM(BlueprintType)
enum class EUnrealGeoTunnelStopReason : uint8
{
    NotTunnel,
    Breakthrough,
    DepthLimit,
    ValidationFailure,
    DuplicateAdmission,
    OperationBudget,
    DisconnectedComposition,
};

UENUM(BlueprintType)
enum class EUnrealGeoApplyDisposition : uint8
{
    Rejected,
    Applied,
    AdmittedNoIntersection,
    DuplicateSuppressed,
    LevelBudgetSuppressed,
};

UENUM(BlueprintType)
enum class EUnrealGeoCutFailureStage : uint8
{
    None,
    RequestAdmission,
    Authority,
    Configuration,
    RequestValidation,
    CutterConstruction,
    SectionSubtraction,
    DuplicateAdmission,
    Mode3Classification,
    InteriorConstruction,
    TopologyBuild,
    GeneratedSeamValidation,
    RetainedBoundaryValidation,
    TopologyDeltaValidation,
    RenderCollisionCommit,
};

USTRUCT(BlueprintType)
struct FUnrealGeoCutDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bCommitted = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    EUnrealGeoCutFailureStage FailureStage = EUnrealGeoCutFailureStage::None;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 AttemptSequence = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 OperationCountBefore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 OperationCountAfter = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfOperationUnitCountBefore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfOperationUnitCountAfter = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RequestedRfOperationUnitCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 PersistedRfOperationUnitCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 FirstUnscheduledChildIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int64 TopologyGenerationBefore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int64 TopologyGenerationAfter = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int64 TopologyHashBefore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int64 TopologyHashAfter = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RemovedTriangleCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RemovedFragmentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 DirtySectionCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 DirtyCellCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bUsedMode3MultiPlaneRegion = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bUsedMode3FragmentBRep = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Mode3RetainedHalfSpaceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Mode3BRepPolygonCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Mode3BRepSplitPlaneCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 Mode3SolidIntervalCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 TopologyComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 CurrentOperationComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 ClosedCurrentOperationComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 OutwardClosedCurrentOperationComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfEligibleTerrainComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfAcceptedDetachedComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfRejectedShellComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 RfLargestTerrainPolygonCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 StructuralCollapseCandidateCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 AuthenticatedDetachedSolidCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 AuthenticatedStructuralCollapseCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 ExtractedDetachedTriangleCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 CommittedTerrainComponentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SpawnedDetachedDebrisCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SpawnedStructuralCollapseCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SuppressedDetachedDebrisCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 SuppressedStructuralCollapseCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    FString Error;
};

inline constexpr int32 RedFactionUnrealGeoOperationSchemaVersion = 1;
inline constexpr int32 RedFactionUnrealGeoExactChildCompositionVersion = 1;

USTRUCT(BlueprintType)
struct FUnrealGeoRfChildOperationRecord
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector WorldOrigin = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 RfCutterId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 SourceRoomId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FQuat CutterOrientation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float EffectiveRadius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector CutterConstraint0 = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector CutterConstraint1 = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FString InteriorTextureName;
};

USTRUCT(BlueprintType)
struct FUnrealGeoOperationRecord
{
    GENERATED_BODY()

    // Zero identifies records authored before canonical RF child ownership.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 OperationSchemaVersion = 0;

    // Zero preserves the historical endpoint convex sweep. Version one applies
    // every exact transformed RF child cutter without bridging between centers.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 CutterCompositionSchemaVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FUnrealGeoRfChildOperationRecord> RfChildOperations;

    // New-schema admissions may be persisted even when their Boolean removes no
    // world polygon. Legacy records are always interpreted as topology mutations.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bTerrainMutated = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 Sequence = 0;

    // Unspecified is the serialized legacy value and resolves to Unreal.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    EUnrealGeoDestructionPipeline Pipeline = EUnrealGeoDestructionPipeline::Unspecified;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 PipelineSemanticsVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    EUnrealGeoOperationKind Kind = EUnrealGeoOperationKind::Sphere;

    // RF.exe stores the embedded cutter index in both runtime and saved GeoMod records.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 RfCutterId = INDEX_NONE;

    // RF.exe keys duplicate admission with the containing room id at room +0x20.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 SourceRoomId = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FQuat CutterOrientation = FQuat::Identity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FVector> WorldOrigins;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector WorldDirection = FVector::ZeroVector;

    // Unreal surface-impact craters additionally restrict subtraction and
    // lining to the authored impact half-space. Original keeps the complete RF
    // subtraction cutter; both pipelines mode-3 classify generated faces
    // against the pre-cut world boundary.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bClipCraterExteriorToImpactPlane = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float Radius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    float ImpulseStrength = 0.0f;

    // RF directional GeoRegions deform cutters with up to two world-space vectors.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector CutterConstraint0 = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FVector CutterConstraint1 = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FString InteriorTextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bOpenTunnelExit = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    EUnrealGeoTunnelStopReason TunnelStopReason = EUnrealGeoTunnelStopReason::NotTunnel;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 BreakthroughSourceFaceIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 BreakthroughRoomIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 CommittedTunnelStepCount = 0;

    // Zero identifies a legacy ledger record. New records pin the topology
    // generation and deterministic content hash committed by this operation.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int32 TopologySchemaVersion = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int64 TopologyGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    int64 TopologyHash = 0;
};

USTRUCT(BlueprintType)
struct FUnrealGeoApplyOutcome
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    EUnrealGeoApplyDisposition Disposition = EUnrealGeoApplyDisposition::Rejected;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bRetailAdmissionSucceeded = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    bool bTerrainMutated = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 PersistedRfOperationUnits = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    int32 FirstUnscheduledChildIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|UnrealGeo")
    EUnrealGeoTunnelStopReason StopReason = EUnrealGeoTunnelStopReason::NotTunnel;
};

struct FUnrealGeoCutResult
{
    int32 RemovedTriangleCount = 0;
    bool bOpenedTunnelExit = false;
    int32 BreakthroughSourceFaceIndex = INDEX_NONE;
    int32 BreakthroughRoomIndex = INDEX_NONE;
};

struct FUnrealGeoRfRegionAdmission
{
    float EffectiveRadius = 0.0f;
    int32 Hardness = 0;
    bool bIce = false;
    FVector Constraint0 = FVector::ZeroVector;
    FVector Constraint1 = FVector::ZeroVector;
};

UCLASS()
class UNREALRED_API ARedFactionImportedLevelActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionImportedLevelActor();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import")
    bool ImportNow(FString& OutError);

    UFUNCTION(BlueprintPure, Category="Red Faction|Import")
    bool IsImportedLevelReadyForNetworkGameplay() const;
    // True while imported geometry exists but its collision is still cooking.
    bool IsImportedCollisionCookPending() const;
    bool IsInsideJumpPad(const FVector& WorldPosition) const;

    // Wanted, but still being worked out.
    bool IsBouncedLightPending() const;
#if !UE_BUILD_SHIPPING
    bool SaveBouncedLight(const FString& Path) const;
    // Switches a lamp and breaks walls in view, one after the other, and logs
    // how frames and bounced light follow. Call every frame until true.
    bool CheckBouncedLightChanges(const FTransform& Eye, const FString& PictureBase);
#endif

    UFUNCTION(BlueprintPure, Category="Red Faction|Import")
    int64 GetImportedLevelGeneration() const
    {
        return AppliedImportedLevelDescriptor.Generation;
    }

    // Availability is separate from an unowned room or a valid trace miss.
    // Query-free publication gate for existing spatial-owner caches.
    bool IsImportedRuntimeGeometryPublished() const;
    /** Whether the player looks from below the surface of a liquid. */
    bool IsViewUnderLiquid() const { return bUnrealFogViewSubmerged; }
    /** How much of the painted light counts here: all of it, except under a real sky. */
    float PaintedLightShareAt(const FVector& WorldPosition) const;
    bool IsNativeMovingSolidBirthCurrent(const FRedFactionNativeMovingSolidBirthCohort& Cohort,
        FString& OutError) const;
    // Retained geometry owners must also match the original import source.
    bool IsNativeMissionImportSourceCurrent() const;
    // Snapshot only: callers still validate lifetime, source and publication.
    TSharedPtr<const FRedFactionNativeMissionImportLease> CaptureNativeMissionImportLease() const
    {
        return NativeMissionImportLease;
    }
    uint64 GetImportedRuntimeGeometryPublicationEpoch() const
    {
        return RuntimeGeometryPublicationEpoch;
    }
    bool FindImportedGeometryRoom(const FVector& WorldPoint, int32& OutRoom) const;
    bool ResolveImportedGeometryRoom(int32 PriorRoom, const FVector& PreviousWorldPoint,
        const FVector& WorldPoint, int32& OutRoom) const;
    bool TraceImportedParticleGeometry(int32& InOutRoomIndex, const FVector& WorldStart,
        const FVector& WorldEnd, bool bLiquidEligible,
        FRedFactionRuntimeGeometryHit& OutHit) const;
    bool QueryImportedAISphereClearance(const FVector& WorldStart, const FVector& WorldEnd,
        float WorldRadiusCM, bool& OutClear) const;
    //4D0220 mask1: current type9 solids then committed world, geometry only.
    bool QueryImportedNativePickupObstruction(const FVector& WorldStart, const FVector& WorldEnd,
        bool& OutObstructed, FString& OutError) const;
    //402160->4D0220mask3, geometry only. Points are raw level RF coordinates.
    bool QueryImportedNativeRoomAtWorldPoint(const FVector& Point,int32& OutRoom) const;
    // Rooms whose lamps matter to a view that sees the rooms in Seen.
    static TBitArray<> ResolveRoomsLitForView(const FRedFactionLevelGeometry& Level,
        const TBitArray<>& Seen, int32 ViewRoom, TConstArrayView<FSphere> Holes);
    // Leaves out lamps that reach none of them. Without Seen, all lamps are drawn.
    void PresentLampsForView(const TBitArray<>* Seen, int32 ViewRoom);
    bool QueryImportedOriginalAIAcquisitionGeometry(const FVector& WorldStart, const FVector& WorldEnd,
        int32& OutStartRoom, int32& OutEndRoom, bool& OutObstructed, FString& OutError) const;
    bool QueryImportedProbeGeometryRF(const FVector3f& Start, const FVector3f& End,
        uint32 Mask, bool& Blocked, FString& Error) const;
    bool QueryImportedNativeMode12CoverRF(const FVector3f& Start, const FVector3f& End,
        bool& Blocked, FString& Error) const;
    bool QueryImportedNativeAISightObstructionRF(const FVector3f& RawStart,
        const FVector3f& RawEnd, bool& OutObstructed, FString& OutError) const;
    bool CaptureNativeConstructorRoomReceipt(int32 SerializedOrdinal,
        const FRedFactionLevelEntity& SourceEntity,
        TSharedPtr<const FRedFactionNativeConstructorRoomReceipt>& OutReceipt, FString& OutError) const;
    bool IsNativeConstructorRoomReceiptCurrent(const FRedFactionNativeConstructorRoomReceipt& Receipt) const;
    ERedFactionNativeGeometrySweepStatus QueryImportedNativeShapeRF(
        const FRedFactionNativeGeometryShapeSweepInput& Input,
        FRedFactionNativeGeometryShapeSweepResult& InOutResult, FString& OutError) const;
    ERedFactionNativeGeometrySweepStatus QueryImportedNativeWorldContactsRF(
        const FRedFactionNativeGeometryWorldContactInput& Input,
        FRedFactionNativeGeometryWorldContactResult& InOutResult, FString& OutError) const;
    bool TraceImportedWeaponDropSphere(const FVector& WorldStart, const FVector& WorldEnd,
        float WorldRadiusCM, FRedFactionRuntimeGeometrySphereContact& OutContact) const;
    // Explicit host floor-state adapter for the native support-object bit.
    // Unknown/mover providers remain unavailable; this performs no UE sweep.
    bool ResolveWeaponDropSupportFromHostFloor(const UPrimitiveComponent* FloorComponent,
        bool& OutHasSupportObject) const;
    TSharedPtr<FRedFactionOriginalAINavigationScene> GetOriginalAINavigationScene(FString& OutError) const;

    // Dynamic drops belong to the current runtime level, independently of
    // authored pickup overlays and the descriptor published after import.
    bool IsCurrentDroppedWeaponPickup(const ARedFactionWeaponPickupActor* PickupActor) const;
    bool IsCurrentNativeImportedPickup(const ARedFactionWeaponPickupActor* PickupActor) const;
    bool TryReadNativeAlarm(bool& OutActive) const;
    bool TryReadNativeUndercover(bool& OutUndercover) const;
    bool TryReadNativeAIDifficulty(int32& OutDifficulty) const;
    bool TryReadNativeAIAcquisitionCadence(int32& OutMilliseconds) const;
    bool TryReadNativeAIIgnorePlayerByte(uint8& OutByte) const;
    bool TryReadNativeAISeconds(float& OutSeconds) const;
    bool TryReadNativeAISecondsTruncated(int32& OutSeconds) const;
    bool CaptureNativeAIImportedBirthLease(TSharedPtr<const FRedFactionNativeMissionImportLease>& OutLease,
        FString& OutError) const;
    bool TryReadImportedAIConstructorSecondsTruncated(
        const TSharedPtr<const FRedFactionNativeMissionImportLease>& ExpectedLease, int32& OutSeconds, FString& OutError) const;
    ARedFactionWeaponPickupActor* SpawnDecodedSelectedWeaponPickup(
        const FRedFactionDroppedWeaponPickup& Descriptor,
        ARedFactionBrowserCharacter* Dropper, FString& OutError);

    UFUNCTION(BlueprintPure, Category="Red Faction|Import")
    int64 GetImportedLevelContentByteCount() const
    {
        return ImportedLevelContentByteCount;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Import")
    int64 GetImportedLevelContentHash() const
    {
        return ImportedLevelContentHash;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Geomod")
    bool ApplyGeomodSphereDamage(const FVector& WorldOrigin, float Radius, float ImpulseStrength, FString& OutError);

    FUnrealGeoApplyOutcome ApplyGeomodSphereDamageDetailed(
        const FVector& WorldOrigin,
        float Radius,
        float ImpulseStrength,
        int32 SourceRoomId,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Geomod")
    bool ApplyGeomodTunnelDamage(const FVector& WorldOrigin, const FVector& WorldDirection, float Radius, float StepDistance, int32 MaxSteps, float ImpulseStrength, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    bool ApplyUnrealGeoTunnelDamage(const FVector& WorldOrigin, const FVector& WorldDirection, float Radius, float StepDistance, int32 MaxSteps, float ImpulseStrength, FString& OutError);

    FUnrealGeoApplyOutcome ApplyUnrealGeoTunnelDamageDetailed(
        const FVector& WorldOrigin,
        const FVector& WorldDirection,
        float Radius,
        float StepDistance,
        int32 MaxSteps,
        float ImpulseStrength,
        int32 SourceRoomId,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    bool ApplyUnrealGeoCraterDamage(const FVector& WorldOrigin, const FVector& WorldDirection, float Radius, float ImpulseStrength, FString& OutError);

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    int32 ResolveImpactSourceRoomId(const FHitResult& ImpactResult) const;

    bool ResolveGeomodImpactContext(
        const FHitResult& ImpactResult,
        int32& OutSourceRoomId,
        int32& OutSourceRoomIndex,
        FString& OutTextureName,
        bool& bOutOriginalWorldSurface) const;
    bool ResolveGeomodSpatialContext(
        const FVector& WorldPosition,
        int32& OutSourceRoomId,
        int32& OutSourceRoomIndex) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    bool ReplayUnrealGeoOperations(const TArray<FUnrealGeoOperationRecord>& Operations, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    bool RestorePersistentUnrealGeoDebris(FString& OutError);

    // Glass is removed by immutable RFL source-face identity. It never falls
    // through to a circular UnrealGeo cutter or swaps the level mesh asset.
    UFUNCTION(BlueprintCallable, Category="Red Faction|Glass")
    bool ApplyGlassImpact(
        const FHitResult& ImpactResult,
        const FVector& WorldImpulseDirection,
        float ImpulseStrength,
        FString& OutError);

    // Radius selects authored panes touched by a blast; each selected pane is
    // still removed by source-face identity rather than a spherical mesh cut.
    UFUNCTION(BlueprintCallable, Category="Red Faction|Glass")
    int32 ApplyGlassRadialDamage(
        const FVector& WorldOrigin,
        float Radius,
        float ImpulseStrength,
        int32 MaximumPaneCount,
        FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Glass")
    void SetGlassPipeline(ERedFactionGlassPipeline NewGlassPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Glass")
    ERedFactionGlassPipeline GetGlassPipeline() const
    {
        return GlassPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Assets")
    void SetAssetDestructionPipeline(
        ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Assets")
    ERedFactionAssetDestructionPipeline GetAssetDestructionPipeline() const
    {
        return AssetDestructionPipeline;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Glass")
    int32 GetGlassBreakCount() const
    {
        return GlassBreakHistory.Num();
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    int32 GetUnrealGeoOperationCount() const
    {
        return UnrealGeoOperationHistory.Num();
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    int64 GetUnrealGeoTopologyGeneration() const
    {
        return UnrealGeoTopologySnapshot.Generation;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    int64 GetUnrealGeoTopologyHash() const
    {
        return UnrealGeoTopologySnapshot.TopologyHash;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    FUnrealGeoCutDiagnostic GetLastUnrealGeoCutDiagnostic() const
    {
        return LastUnrealGeoCutDiagnostic;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    void SetUnrealGeoDestructionPipeline(EUnrealGeoDestructionPipeline NewPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    EUnrealGeoDestructionPipeline GetUnrealGeoDestructionPipeline() const
    {
        return UnrealGeoDestructionPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Lighting")
    void RefreshImportedEnvironmentLighting();

    UFUNCTION(BlueprintPure, Category="Red Faction|Lighting")
    int32 GetActiveRuntimeLightCount() const
    {
        return ActiveRuntimeLightCount;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Lighting")
    int32 GetViewRelevantRuntimeLightCount() const
    {
        return ViewRelevantRuntimeLightCount;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Lighting")
    bool SetRuntimeLightEnabledByUid(int64 LightUid, bool bEnabled);

    UFUNCTION(BlueprintPure, Category="Red Faction|Lighting")
    bool GetRuntimeLightEnabledByUid(int64 LightUid, bool& bOutEnabled) const;

    UFUNCTION(BlueprintCallable, Category="Red Faction|Audio")
    bool SetRuntimeAmbientSoundEnabledByUid(int64 SoundUid, bool bEnabled);

    UFUNCTION(BlueprintPure, Category="Red Faction|Audio")
    bool GetRuntimeAmbientSoundEnabledByUid(int64 SoundUid, bool& bOutEnabled) const;

    ERedFactionNativePushRegionStatus QueryImportedNativePushRegionFlag40RF(
        const FVector3f& PointRF, bool& OutContains, FString& OutError) const;

    //Known absence is distinct from an unavailable or retired COMMON binding.
    bool CaptureImportedCommonProtectionOverride(const ARedFactionBrowserCharacter* Character,
        bool& OutHasOverride, bool& OutProtected) const;
    //Pure metadata operations: no World/source callbacks across map references.
    bool IsImportedCommonProtectionOverrideCurrent(const ARedFactionBrowserCharacter* Character,
        bool HasOverride, bool Protected) const;
    bool RecordImportedCommonProtectionWrite(const ARedFactionBrowserCharacter* Character, bool Protected);

    bool IsRuntimePushRegionStateReady() const
    {
        return bRuntimePushRegionStatesReady && bImportedLevelReadyForNetworkGameplay &&
            !bPendingReplicatedRuntimeMissionStates &&
            (GetNetMode() != NM_Client ||
                (CanApplyReplicatedImportedLevelOverlays() &&
                    RuntimeMissionStatePayload.LevelGeneration == AppliedImportedLevelDescriptor.Generation));
    }

    // Compatibility entry point for the decoded direct-light handlers only.
    UFUNCTION(BlueprintCallable, Category="Red Faction|Lighting")
    bool ActivateImportedDirectLightingEvent(int64 EventUid);

    UFUNCTION(BlueprintPure, Category="Red Faction|Mission")
    bool HasImportedMissionEvent(int64 EventUid) const;

    // Server-authoritative forward activation for the bounded, decoded subset
    // of the imported mission-event graph.
    UFUNCTION(BlueprintCallable, Category="Red Faction|Mission")
    bool ActivateImportedMissionEvent(int64 EventUid);

    // Binds RF's stable entity identity to a live character. Mission events
    // resolve only through this registry and never infer identity by proximity.
    bool RegisterRuntimeCharacterForImportedEntity(
        int64 EntityUid,
        ARedFactionBrowserCharacter* Character,
        int64 ExpectedLevelGeneration = INDEX_NONE);
    ARedFactionBrowserCharacter* ResolveRuntimeCharacterForImportedEntity(int64 EntityUid) const;
    bool UnregisterRuntimeCharacterForImportedEntity(
        int64 EntityUid, const ARedFactionBrowserCharacter* Character,
        bool bRetireCommonObject = false);
    bool CompleteImportedEntityInitialization(int64 ExpectedLevelGeneration);
    //Host proof that every serialized RFL entity constructor row was represented.
    //A UE allocation/resource failure is not evidence of native42CB80 NULL.
    bool BeginImportedNativeEntityRosterConstruction(int32 ExpectedRows,
        uint64& OutToken, FString& OutError);
    bool CompleteImportedNativeEntityRosterConstruction(uint64 Token,
        int32 SuccessfulRows, FString& OutError);
    // A proved SP type0/native-NULL constructor is a handled source row, not a host failure.
    bool RecordImportedNativeEntityRosterRejectedOrdinal(uint64 Token,
        const FRedFactionNativeConstructorRoomReceipt& Receipt, FString& OutError);
    //Host cancellation: source unavailability must not strand an open collector.
    bool AbortImportedNativeEntityRosterConstruction(uint64 Token, FString& OutError);
    bool IsImportedNativeEntityRosterConstructionReady(FString& OutError,
        bool* OutPermanentGap = nullptr) const;

    //The represented native COMMON7Cbit2 predicate; availability differs from0.
    bool TryReadNativeEntityPendingDeletion(const ARedFactionBrowserCharacter* Character,
        bool& OutPending, FString& OutError) const;
    bool QueueImportedEntityCommonObjectRemoval(int64 EntityUid,
        const ARedFactionBrowserCharacter* Character, int64 ExpectedLevelGeneration);

    UFUNCTION(BlueprintPure, Category="Red Faction|Mission")
    bool GetActiveImportedMissionMessage(
        FString& OutText,
        FString& OutPersonaName,
        FString& OutAudioFileName) const;

    bool GetActiveImportedMissionMessageState(
        FString& OutText,
        FString& OutPersonaName,
        FString& OutAudioFileName,
        float& OutRemainingSeconds,
        float& OutTotalSeconds) const;
    bool GetOrdinaryHUDMessage(FRedFactionHUDMessageState& OutState) const;
    void ShowOrdinaryNote(const FString& Text, float Seconds);
    bool GetPersonaHUDMessage(FRedFactionHUDMessageState& OutState) const;
    bool RetirePersonaHUDMessage(uint64 Sequence, int64 LevelGeneration);
    bool AllowsPersonaHUD(bool bPersonaFlagEnabled) const;

    void BuildRetailHUDTargetSnapshot(
        const AActor* Viewer,
        TArray<FRedFactionRetailHUDTargetSnapshot>& OutTargets) const;

    bool ConsumeImportedLevelTransitionRequest(
        FRedFactionImportedLevelTransitionRequest& OutRequest);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetGraphicsPipeline(ERedFactionGraphicsPipeline NewGraphicsPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    ERedFactionGraphicsPipeline GetGraphicsPipeline() const
    {
        return GraphicsPipeline;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    bool IsUsingUnrealGraphicsPipeline() const
    {
        return GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Runtime")
    void SetImportedWorldPaused(bool bPaused);

    // Where a security camera entity looks from, in world space.
    bool ResolveImportedMonitorCamera(int64 EntityUid, FTransform& OutWorldTransform) const;
    class ARedFactionSecurityCameraActor* FindImportedSecurityCamera(int64 EntityUid) const;
    class ARedFactionVehicleActor* FindImportedVehicle(int64 EntityUid) const;
    bool OrderImportedVehicle(int64 Uid, struct FRedFactionMissionOrder&& Order);
    // Animals, robots and automatic turrets (RedFactionImportedLevelActorCreatures.cpp).
    class ARedFactionCreatureActor* FindImportedCreature(int64 EntityUid) const;
    // The height of the surface above a point in water, or false outside.
    bool FindLiquidSurface(const FVector& WorldPoint, double& OutSurface) const;
    // A way through the air or water along the navigation points of the level.
    bool FindImportedRoute(const FVector& From, const FVector& To, float Radius, TArray<FVector>& OutPoints) const;
    bool FillImportedWaypoints(const FString& ListName, const FString& Method, struct FRedFactionMissionOrder& Order) const;
    // Characters with something special in the level file
    // (RedFactionImportedLevelActorCharacters.cpp).
    static bool IsAuthoredBody(const FRedFactionLevelEntity& Entity);
    bool PlaceAuthoredBody(const FRedFactionLevelEntity& Entity);
    ARedFactionBrowserCharacter* FindPlacedBody(int64 Uid) const;
    void EquipAuthoredCharacter(const FRedFactionLevelEntity& Entity, ARedFactionBrowserCharacter& Character);
    bool StartAuthoredRoute(int64 Uid, ARedFactionBrowserCharacter& Character) const;
    class ARedFactionVehicleActor* FindUsableVehicle(const FVector& Eye, const FVector& Direction) const;
    bool BoardImportedVehicle(ARedFactionBrowserCharacter& Player, class ARedFactionVehicleActor& Vehicle);
    // Tells the level that the player wants out; the level may refuse.
    bool MayLeaveImportedVehicle();
    // The vehicle the player drove out of the last level.
    void BringImportedVehicle(ARedFactionBrowserCharacter& Player, const FString& ClassName, float Life);
    // A saved game: the vehicle the player sat in stands where it stood.
    bool bKeepsRiddenVehicle = false;
    // The monitor in reach that the player looks at, if its camera works.
    class URedFactionSecurityMonitorComponent* FindUsableSecurityMonitor(const FVector& Eye, const FVector& Direction) const;

    UFUNCTION(BlueprintPure, Category="Red Faction|Runtime")
    bool IsImportedWorldPaused() const
    {
        return bImportedWorldPaused;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Import")
    void SetMarkersHidden(bool bMarkersHidden);

    UFUNCTION(BlueprintPure, Category="Red Faction|Import")
    bool AreMarkersHidden() const
    {
        return bHideMarkers;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    void SetGeoRegionsVisible(bool bVisible);

    // For the Unreal way of destruction, which otherwise cuts anywhere. A level
    // without regions keeps to its own hardness, as in the original.
    void SetDamageKeptToGeoRegions(const bool bKept) { bDamageKeptToGeoRegions = bKept; }
    bool IsDamageKeptToGeoRegions() const { return bDamageKeptToGeoRegions; }
    bool IsImportedCutscenePlaying() const { return ImportedCutscene.IsSet(); }

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    bool AreGeoRegionsVisible() const
    {
        return bGeoRegionsVisible;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Scene")
    bool TryUseImportedSceneInteraction(AActor* InteractingActor, float MaxDistance, FText& OutStatusText);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Scene")
    void SetImportedSceneInteractionsEnabled(bool bEnabled);

    void ResetWeaponsStayForCharacter(ARedFactionBrowserCharacter* BrowserCharacter) const;
    void CommitDecodedPickupState(ARedFactionWeaponPickupActor* PickupActor);
    void CommitDecodedClutterState(ARedFactionImportedMeshActor* ClutterActor);
    void RegisterDecodedClutterExplosionClass(ARedFactionImportedMeshActor* ClutterActor);
    bool TryAdmitDecodedClutterExplosion(ARedFactionImportedMeshActor* ClutterActor);
    int64 GetClutterExplosionClockMilliseconds() const { return ClutterExplosionClock.Now(); }
    void QueueImportedClutterCommonObjectRemoval(ARedFactionImportedMeshActor* Actor, float DelaySeconds);
    FString ResolveImpactTextureName(const FHitResult& ImpactResult) const;

    /** The hit is on an invisible opening to the sky, where nothing may land. */
    bool IsSkyImpact(const FHitResult& ImpactResult) const;
    bool BuildOriginalProjectedShadowReceiverMesh(
        const FVector& SourceEntityPosition,
        const FVector& SourceEntityRoot,
        const FVector& ProjectorAxisX,
        float SourceRadiusCentimeters,
        float UpwardExtentRadii,
        float DownwardExtentRadii,
        float VertexAlpha,
        FRedFactionOriginalProjectedShadowReceiverMesh& OutMesh,
        FString& OutError) const;
    void GatherOriginalShadowReceiverStates(TArray<FRedFactionShadowReceiverState>& OutStates) const;
    AActor* GetOriginalShadowReceiverTickOwner() const;
    bool ResolveWeaponPiercingExit(
        const FVector& WorldEntryPoint,
        const FVector& WorldDirection,
        float MaximumTraversalCentimeters,
        FVector& OutWorldExitPoint,
        float& OutTraversalCentimeters) const;

    // RF.i64 rf_renderer_compute_nonworld_diffuse_rgb8 @ 0x0052A000. This is
    // the mesh caller's ambient-enabled, scale-2 RGB8 path; it is intentionally
    // separate from the projected world-polygon light overlay.
    static bool TryEvaluateOriginalNonWorldDiffuseRgb8(
        const FVector& WorldPosition,
        const FVector& WorldNormal,
        const FLinearColor& AmbientColor,
        const TArray<FRedFactionLevelLight>& Lights,
        const TArray<FRedFactionRuntimeLightState>& LightStates,
        FColor& OutColor,
        TConstArrayView<FRedFactionOriginalNonWorldPointLight> TransientPointLights = {});

    // Writes Original's per-vertex lighting into a mesh's non-world sections, or
    // puts their source colours back when no lighting level is given.
    static void ApplyNonWorldVertexColors(
        UProceduralMeshComponent* Component,
        const TArray<FRedFactionMeshSection>& Sections,
        const ARedFactionImportedLevelActor* OriginalLighting);
    bool BuildOriginalNonWorldVertexColors(
        const TArray<FVector>& WorldPositions,
        const TArray<FVector>& WorldNormals,
        const TArray<FLinearColor>& SourceVertexColors,
        float SelfIllumination,
        TArray<FLinearColor>& OutVertexColors) const;

    // RF renderer category-1 lights are tail-appended in creation order. The
    // server sequence is replicated by each producer, while the registry and
    // projected receiver mesh remain local presentation state.
    uint64 AllocateOriginalTransientWorldLightSequence();
    int32 RegisterOriginalTransientWorldPointLight(
        USceneComponent* PositionComponent,
        int64 ExpectedLevelGeneration,
        uint64 SourceSequence,
        float AttenuationRadius,
        const FLinearColor& Color,
        float Brightness);
    bool UpdateOriginalTransientWorldPointLight(
        int32 RegistrationHandle,
        USceneComponent* PositionComponent,
        int64 ExpectedLevelGeneration,
        uint64 SourceSequence,
        float AttenuationRadius,
        const FLinearColor& Color,
        float Brightness);
    void UnregisterOriginalTransientWorldPointLight(
        int32 RegistrationHandle,
        int64 ExpectedLevelGeneration);
    bool DeferOriginalTransientWorldPointLightUnregisterAfterNextProjectionFlush(
        int32 RegistrationHandle,
        int64 ExpectedLevelGeneration);

protected:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    TObjectPtr<UProceduralMeshComponent> ProceduralMeshComponent;

    UPROPERTY(Transient)
    TObjectPtr<ARedFactionMovingGeometryActor> MovingGeometryActor;

    void ClearMovingGeometry();
    bool RebuildMovingGeometry(FString& OutError, bool bDeferStartupBinding = false);
    void ConsumeImportedMoverEffect(int64 Generation, int64 MoverUid, const FRedFactionMoverEffect& Effect);

    // RF renders the first authored sky room as a camera-centered background
    // object. It remains separate from world collision and UnrealGeo topology.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Sky")
    TObjectPtr<UProceduralMeshComponent> AuthoredSkyMeshComponent;

    // Original redraws masked world polygons into a separate additive pass.
    // This component never owns collision, navigation, or destructible state.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    TObjectPtr<UProceduralMeshComponent> OriginalDynamicLightMeshComponent;

    // Moving RF category-1 lights use the same glograd projection without
    // rebuilding the source-ordered authored-light overlay every frame.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Lighting")
    TObjectPtr<UProceduralMeshComponent> OriginalTransientDynamicLightMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Import")
    FRedFactionLevelGeometry ImportedLevel;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    FString VirtualLevelFileName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    int32 RoomIndex;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bIncludeTransparent;

    // Enables the separate RF-authored sky-room renderer. Sky geometry never
    // enters the destructible resident-world mesh.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bIncludeSkyRooms;

    // ImportedLevel remains Blueprint-visible, but its decoded render/source
    // geometry and lightmap diagnostics are released after a successful import
    // by default. Enable this before ImportNow when tools need those arrays.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bRetainImportedDiagnosticGeometry;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bCreateCollision;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowPlayerStartMarker;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowRespawnMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowLightMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowEntityMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowItemMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowClutterMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bShowTriggerMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bHideMarkers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bImportOnBeginPlay;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bSpawnWeaponPickups;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    bool bWeaponsStay;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    bool bForcePlayerRespawn;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    bool bFallDamage;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bSpawnClutterActors;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_ImportedLevelDescriptor, Category="Red Faction|Import")
    FRedFactionImportedLevelDescriptor ImportedLevelDescriptor;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Import")
    bool bSpawnLevelLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Audio")
    bool bSpawnAmbientSounds;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene")
    bool bBuildImportedSceneInteractions;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene")
    bool bEnableImportedDoorTriggers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene")
    bool bEnableImportedLadderVolumes;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene", meta=(ClampMin="32.0"))
    float ImportedSceneInteractionSearchDistance;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene", meta=(ClampMin="10.0"))
    float ImportedSceneInteractionExtentPadding;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene", meta=(ClampMin="25.0"))
    float ImportedLadderClimbSpeed;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Scene", meta=(ClampMin="0.0"))
    float ImportedDoorInteractionCooldown;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0", ClampMax="4096"))
    int32 MaxRuntimeLights;

    // Unreal's explicit shadow budget, bounded by the selected light pool.
    // Original uses its decoded projected shadows instead of UE light shadows.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0", ClampMax="64"))
    int32 MaxShadowedRuntimeLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting")
    bool bApplyImportedEnvironmentLighting;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Graphics")
    ERedFactionGraphicsPipeline GraphicsPipeline;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, ReplicatedUsing=OnRep_GlassPipeline, Category="Red Faction|Glass")
    ERedFactionGlassPipeline GlassPipeline;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, ReplicatedUsing=OnRep_AssetDestructionPipeline, Category="Red Faction|Assets")
    ERedFactionAssetDestructionPipeline AssetDestructionPipeline;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.0"))
    float RuntimeLightMaxDrawDistance;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting")
    bool bUseLumenForImportedLevels;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting")
    bool bSpawnSkyAtmosphereForImportedLevels;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting")
    bool bUseVolumetricFogForImportedLevels;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting")
    bool bUseRealTimeSkyCapture;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.25", ClampMax="2.0"))
    float ImportedLumenSceneLightingQuality;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.25", ClampMax="4.0"))
    float ImportedLumenSceneDetail;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.25", ClampMax="2.0"))
    float ImportedLumenFinalGatherQuality;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.25", ClampMax="2.0"))
    float ImportedLumenReflectionQuality;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.0", ClampMax="100.0"))
    float ImportedScreenSpaceReflectionQuality;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="1.0"))
    float ImportedLumenMaxTraceDistance;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.0", ClampMax="4.0"))
    float ImportedLumenIndirectLightingIntensity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="0.0", ClampMax="1.0"))
    float ImportedLumenSkylightLeaking;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Lighting", meta=(ClampMin="-15.0", ClampMax="15.0"))
    float ImportedExposureCompensation;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Navigation")
    bool bBuildNavMeshOnImport;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Navigation", meta=(ClampMin="0.0"))
    float NavMeshBoundsPadding;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Navigation", meta=(ClampMin="100.0"))
    float NavMeshMinimumHeight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod")
    bool bEnableGeomod;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod", meta=(ClampMin="1.0"))
    float DefaultGeomodRadius;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod", meta=(ClampMin="1.0"))
    float DefaultGeomodImpulseStrength;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod", meta=(ClampMin="1.0"))
    float DefaultGeomodTunnelStepDistance;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod", meta=(ClampMin="1", ClampMax="64"))
    int32 DefaultGeomodTunnelMaxSteps;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Geomod", meta=(ClampMin="0", ClampMax="64"))
    int32 MaxGeomodDebrisPieces;

    // Applies only to fragments classified as detached closed solids. Open
    // receiving-surface clips remain transient even when this is enabled.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo")
    bool bPersistUnrealGeoDebris;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="0", ClampMax="50"))
    int32 MaxPersistentUnrealGeoDebrisPieces;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="0.05", ClampMax="5.0"))
    float UnrealGeoDebrisStateCaptureInterval;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo")
    bool bEnableUnrealGeo;

    // Selects semantics for future operations only. Committed operations carry
    // their own immutable pipeline stamp in UnrealGeoOperationHistory.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Replicated, Category="Red Faction|UnrealGeo")
    EUnrealGeoDestructionPipeline UnrealGeoDestructionPipeline;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="6", ClampMax="48"))
    int32 UnrealGeoTunnelSides;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="0.0"))
    float UnrealGeoRadiusBias;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="1.0"))
    float UnrealGeoTextureWorldScale;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals")
    bool bEnableUnrealGeoImpactLighting;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="0.0"))
    float UnrealGeoImpactLightIntensity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="0.05", ClampMax="1.0"))
    float UnrealGeoImpactLightDuration;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="1.0", ClampMax="6.0"))
    float UnrealGeoImpactLightRadiusMultiplier;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="0.0", ClampMax="2.0"))
    float UnrealGeoCavityLightIntensityMultiplier;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="0.05", ClampMax="8.0"))
    float UnrealGeoCavityLightDuration;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="1.0", ClampMax="8.0"))
    float UnrealGeoCavityLightRadiusMultiplier;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo|Visuals", meta=(ClampMin="0.0", ClampMax="1.0"))
    float UnrealGeoCavityLightInwardOffsetMultiplier;

    // RF schedules and records at most 128 GeoMod operations per loaded level.
    // These settings apply to Original and legacy bounded ledgers. The current
    // Unreal pipeline always uses its versioned unbounded world policy.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="0", ClampMax="4096"))
    int32 MaxUnrealGeoOperations;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo")
    bool bUnlimitedUnrealGeoOperations;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo")
    bool bUseLocalizedUnrealGeoRebuilds;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo")
    bool bPartitionLargeUnrealGeoSections;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="100.0"))
    float UnrealGeoChunkSize;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|UnrealGeo", meta=(ClampMin="32", ClampMax="4096"))
    int32 UnrealGeoMaxTrianglesPerChunk;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, ReplicatedUsing=OnRep_UnrealGeoOperationHistory, Category="Red Faction|UnrealGeo")
    TArray<FUnrealGeoOperationRecord> UnrealGeoOperationHistory;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, ReplicatedUsing=OnRep_GlassBreakHistory, Category="Red Faction|Glass")
    TArray<FRedFactionGlassBreakRecord> GlassBreakHistory;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category="Red Faction|UnrealGeo")
    FUnrealGeoCutDiagnostic LastUnrealGeoCutDiagnostic;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FUnrealGeoDebrisState> PersistentUnrealGeoDebrisStates;

    // Live replicated state. Save/load needs an identity-validated UID snapshot;
    // serializing this order-dependent presentation array directly is unsafe.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_RuntimeLightStates, Category="Red Faction|Lighting")
    TArray<FRedFactionRuntimeLightState> RuntimeLightStates;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_RuntimeClutterStates, Category="Red Faction|Combat")
    TArray<FRedFactionRuntimeClutterState> RuntimeClutterStates;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_RuntimePickupStates, Category="Red Faction|Items")
    FRedFactionRuntimePickupStatePayload RuntimePickupStatePayload;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_RuntimeTriggerStates, Category="Red Faction|Triggers")
    FRedFactionRuntimeTriggerStatePayload RuntimeTriggerStatePayload;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, ReplicatedUsing=OnRep_RuntimeMissionStates, Category="Red Faction|Mission")
    FRedFactionRuntimeMissionStatePayload RuntimeMissionStatePayload;

    // A level the player comes back to must not run its opening scripts again.
    bool bOpensFromMemory = false;
    bool CaptureLevelMemory(struct FRedFactionLevelMemory& OutMemory) const;
    // False while its characters are still being made.
    bool CanRestoreLevelMemory() const;
    bool RestoreLevelMemory(const struct FRedFactionLevelMemory& Memory, FString& OutError);

private:
    bool QueryNativeAIObstructionRF(const FVector3f& Start, const FVector3f& End, uint32 Mask,
        bool& Blocked, FString& Error) const;
    void UpdateDecodedClutterDeaths(float DeltaSeconds);
    FRedFactionClutterExplosionClock ClutterExplosionClock;
    int64 ClutterExplosionClockGeneration = -1;
    friend class URedFactionGlassPhysicsSubsystem;
    friend class FRedFactionSkyRetailTest;
    friend class FRedFactionAltAIDroppedPickupTransactionTest;
    friend class FRedFactionLevelOverlayRetailTest;
    friend class FRedFactionAIWeaponScavengingRuntimeTest;
    friend class FRedFactionAIWeaponScavengingFairnessRuntimeTest;
    friend class FRedFactionAltAIProjectileOriginRuntimeTest;
    friend class FRedFactionAIEvasionRuntimeTest;
    friend class FRedFactionAltAIProjectileAdmissionRuntimeTest;
    friend class FRedFactionAltAIMeleeContactRuntimeTest;
    friend class FRedFactionAltAITargetRetirementRuntimeTest;
    friend class FRedFactionAIWeaponScavengingOwnershipRuntimeTest;
    friend class FRedFactionAIWeaponScavengingContactRuntimeTest;
    friend class FRedFactionAIMapItemRuntimeTest;
    friend class FRedFactionAltAIReloadCoverRuntimeTest;
    friend class FRedFactionDroppedWeaponOwnershipRuntimeTest;
    friend class FRedFactionImportedNavigationRuntimeTest;
    friend class FUnrealGeoMixedPipelineReplayTest;
    friend class FUnrealGeoRepeatedSameWallCutTest;
    friend class FUnrealGeoSectionMaterialSeamCutTest;
    friend class FUnrealGeoClosedSolidSeparationTest;
    friend class FUnrealGeoStructuralCollapseTransactionTest;
    friend class FUnrealGeoControllerPipelineIntegrationTest;
    friend class FUnrealGeoContinuousTunnelBreakthroughTest;
    friend class FUnrealGeoWeaponImpactRoomRecoveryTest;
    friend class FUnrealGeoImpactCommitPerformanceTest;
    friend class FUnrealGeoApertureTransportRuntimeTest;
    friend class FUnrealGeoLightingPixelsTest;
    friend class FRedFactionImportedEnvironmentPoolingRuntimeTest;
    friend class FRedFactionModernImportedLightPlacementTest;
    friend class FRedFactionDm01UnrealGeoRegionalCutTest;
    friend class FRedFactionGeoRegionVisualizationTest;
    friend class FRedFactionRetailUnrealGeoLiveCutTest;
    friend class FRedFactionImportedLevelRuntimeMemoryReleaseTest;
    friend class FRedFactionImportedLevelCollisionReadinessTest;
    friend class FRedFactionAuthoredSkyRuntimeTest;
    friend class FRedFactionOriginalAISetFriendlinessEventTest;
    friend class FRedFactionMissionMessagePresentationRuntimeTest;
    friend class FRedFactionHUDPersonaWorldTest;
    friend class FRedFactionTypedMissionOwnershipTest;
    friend class FRedFactionAuthoredEntityReentryOwnershipTest;
    friend class FRedFactionOriginalAISetModeEventTest;
    friend class FRedFactionOriginalAIGotoEventTest;
    friend struct FRedFactionRealLevelFixture;
    friend class FRedFactionOriginalAIWeaponEventsTest;
    friend class FRedFactionMissionPlayAnimationTest;
    friend class FRedFactionMissionScriptAnimationCleanupTest;
    friend class FRedFactionMissionWhenDeadTest;
    friend class FRedFactionMissionWhenDeadTargetsTest;
    friend class FRedFactionMoverEffectDeliveryTest;
    friend class FRedFactionOriginalMovingShadowReceiverWorldTest;
    friend class FRedFactionOriginalTransientWorldLightRegistryTest;
    friend class FRedFactionUnrealPbrWholeMeshReconciliationTest;

    UFUNCTION()
    void OnRep_ImportedLevelDescriptor();

    UFUNCTION()
    void OnRep_UnrealGeoOperationHistory();

    UFUNCTION()
    void OnRep_GlassPipeline();

    UFUNCTION()
    void OnRep_AssetDestructionPipeline();

    UFUNCTION()
    void OnRep_GlassBreakHistory();

    UFUNCTION(NetMulticast, Unreliable)
    void MulticastStrikeGlassPieces(FVector Start, FVector End, float ImpulseStrength);

    UFUNCTION(NetMulticast, Reliable)
    void MulticastReactivateOriginalGlassShards(
        FVector WorldOrigin,
        float RadiusCentimeters,
        int32 RadialEventSequence);

    UFUNCTION()
    void OnRep_RuntimeLightStates();

    UFUNCTION()
    void OnRep_RuntimeClutterStates();

    UFUNCTION(NetMulticast, Reliable)
    void MulticastDecodedClutterExplosion(int64 Generation, int32 ClutterIndex, int64 ClutterUid);

    // Mission music and sounds of a LAN match, by event index and direction.
    UFUNCTION(NetMulticast, Reliable)
    void MulticastImportedMissionSound(int64 Generation, int32 EventIndex, bool bForward);
    // The current track. Players who join later start it, too.
    UPROPERTY(Replicated)
    FRedFactionMissionMusicState MissionMusicState;
    int32 PresentedMissionMusicRevision = 0;

    UFUNCTION()
    void OnRep_RuntimePickupStates();

    UFUNCTION()
    void OnRep_RuntimeTriggerStates();

    UFUNCTION()
    void OnRep_RuntimeMissionStates();

    void ApplyReplicatedUnrealGeoHistory();
    void StageReplicatedUnrealGeoHistoryPayload(
        const TArray<FUnrealGeoOperationRecord>& ReceivedOperations);
    void CompleteReplicatedUnrealGeoHistoryAttempt(bool bReplaySucceeded);
    bool ApplyGlassBreakRecord(
        FRedFactionGlassBreakRecord& InOutRecord,
        bool bReplay,
        bool bPresentShards,
        FString& OutError);
    bool ApplyGlassBreaksForUnrealGeoPrefix(
        int32 CompletedUnrealGeoOperationCount,
        FString& OutError);
    bool ApplyReplicatedGlassBreakHistory(FString& OutError);
    void StageReplicatedGlassBreakHistoryPayload(
        const TArray<FRedFactionGlassBreakRecord>& ReceivedRecords);
    FRedFactionImportedLevelDescriptor BuildImportedLevelDescriptor(int64 Generation) const;
    void ApplyImportedLevelDescriptorOptions(const FRedFactionImportedLevelDescriptor& Descriptor);
    void PublishImportedLevelDescriptorAfterSuccessfulImport();
    void TrackImportedMeshCollisionBuild(const FGuid& BodySetupGuidBeforeBuild);
    bool CanApplyReplicatedImportedLevelOverlays() const;
    void QuarantineReplicatedImportedLevelOverlays();
    void ClearMarkers();
    void ClearPersistentUnrealGeoDebris(bool bClearSavedState);
    void CapturePersistentUnrealGeoDebrisStates(float DeltaSeconds);
    bool SpawnPersistentUnrealGeoDebrisActor(const FUnrealGeoDebrisState& DebrisState, FString& OutError);
    void ClearSpawnedWeaponPickups();
    void ClearSpawnedDroppedWeaponPickups();
    void ClearSpawnedClutterActors();
    void ClearSpawnedLevelLights();
    void ClearSpawnedAmbientSounds();
    void ClearImportedSceneInteractions();
    void DestroySpawnedNavMeshBoundsVolume();
    void ReleaseImportedDiagnosticGeometry();
    void ClearAuthoredSkyMesh();
    bool RebuildAuthoredSkyMesh(FString& OutError);
    void UpdateAuthoredSky(float DeltaSeconds);

    // The real sky of the Unreal look (RedFactionImportedLevelActorSky.cpp).
    bool HasRealSky() const;
    float GetSkyHour() const;
    void ResolveSkyOpenings();
    void ClearRealSky();
    void UpdateRealSky(const FQuat& StarRotation);
    void ApplyRealSkyToLevelLight();
    void SharePaintedLight(float Share);
    void NoteSkyRoomsInView(const TBitArray<>* Lit);
    bool BeginNativeMissionImport(FString& OutError);
    bool PublishNativeMissionImport(int64 Generation, FString& OutError);
    void RetireNativeMissionImport();
    void TickNativeMissionGlobals();
    void ReleaseRuntimeMemory();
    void RebuildMarkers();
    void RebuildSpawnedWeaponPickups();
    void SpawnImportedTeamBanner(const FRedFactionLevelItem& Item);
    void InitializeRuntimePickupStates();
    bool ValidateRuntimePickupStates() const;
    void ApplyRuntimePickupStates();
    void InitializeRuntimeTriggerStates();
    bool ValidateRuntimeTriggerStates() const;
    bool IsImportedTriggerActivationEligible(
        int32 SourceTriggerIndex,
        const AActor* Activator,
        bool bExplicitUse,
        bool bDedicatedAutoUse = false) const;
    bool ActivateImportedTriggerMissionLinks(
        int32 InteractionIndex,
        AActor* Activator = nullptr,
        bool bExplicitUse = false,
        bool bDedicatedAutoUse = false, bool bDeferredAirlock = false, bool bSuppressMovers = false);
    void UpdatePendingImportedTriggerActivations();
    void RebuildSpawnedClutterActors();
    void SpawnImportedSecurityCameras();
    // Vehicles (RedFactionImportedLevelActorVehicles.cpp).
    void SpawnImportedVehicles();
    class ARedFactionVehicleActor* SpawnImportedVehicle(const FString& ClassName, int64 Uid, int32 Index,
        const FTransform& Place, float Life, int32 Friendliness, const FString& Weapon = FString());
    void DispatchImportedVehicleEvents(ERedFactionLevelEventKind Kind);
    void CaptureVehicleMemory(struct FRedFactionLevelMemory& Out) const;
    void RestoreVehicleMemory(const struct FRedFactionLevelMemory& Memory);
    void SpawnImportedCreatures();
    void CaptureCreatureMemory(struct FRedFactionLevelMemory& Out) const;
    void RestoreCreatureMemory(const struct FRedFactionLevelMemory& Memory);
    void UpdateImportedSecurityCameras(float DeltaSeconds);
    // Movers' passengers, vehicle crews and the events about them:
    // RedFactionImportedLevelActorMissionObjects.cpp.
    struct FImportedRider
    {
        FTransform Record;
        FTransform Pose;
    };
    TMap<int64, FImportedRider> ImportedRiders;
    TSet<int64> DetachedRiderUids;
    void ClearPlacedBodies();
    TMap<int64, TWeakObjectPtr<ARedFactionBrowserCharacter>> PlacedBodies;
    TMap<FString, FString> ClutterModelsByClass;
    int64 ImportedRiderGeneration = INDEX_NONE;
    float SecondsUntilCrewLook = 0.0f;
    void ResetImportedRiders();
    void UpdateImportedRiders(float DeltaSeconds);
    void SeatImportedVehicleCrews();
    void DetachImportedRider(int64 Uid);
    void ApplyImportedObjectEffect(const FRedFactionLevelEvent& Event, bool bForward);
    void RaiseImportedSecurityCameraAlert(ARedFactionSecurityCameraActor& Camera, ARedFactionBrowserCharacter& Player);
    void RebuildRetailHUDTargetRegistry(
        const TMap<FString, const FRedFactionClutterClassDefinition*>& DefinitionsByClass);
    void InitializeRuntimeClutterStates(
        const TMap<FString, const FRedFactionClutterClassDefinition*>& DefinitionsByClass);
    bool ValidateRuntimeClutterStates() const;
    void ApplyRuntimeClutterStates(bool bPresentDestruction);
    bool ToggleImportedClutterSkin(int32 ClutterIndex);
    void UpdateImportedTriggerClutterResets(double NowSeconds, int32 OnlyTriggerIndex = INDEX_NONE);
    void RebuildSpawnedLevelLights();
    bool KeepRuntimeLightsForView(const FVector& ViewLocation, int32 ViewRoomIndex);
    bool bLampsLeftOut = false;
    // One solid piece of the level for lamp shadows.
    void RefreshShadowShape();
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> ShadowShapeMeshComponent;
    uint32 ShadowShapeFingerprint = 0;
    // Light bounced off the walls, behind RF.BouncedLight.
    void RefreshBouncedLight();
    void ClearBouncedLight();
    bool IsBouncedLightShown() const;
    void GatherBouncedLightShape(RedFactionBouncedLight::FLevelShape& Scene);
    bool GatherBouncedLightLamps(TArray<RedFactionBouncedLight::FLamp>& Lamps) const;
    TSharedPtr<FRedFactionBouncedLight> BouncedLight;
    bool bBouncedLightShapeChanged = false;
    double NextBouncedLightLampCheck = 0.0;
    float ResolveUnrealLightFillPressure(int32 ViewRoomIndex, int32 LightCount) const;
    void RefreshOriginalRuntimeLightReceiversAfterGeometryMutation();
    void ClearOriginalDynamicLightMesh();
    bool RebuildOriginalDynamicLightMesh(FString& OutError);
    void ClearOriginalTransientDynamicLightMesh();
    void ClearOriginalTransientWorldLightRegistry();
    bool IsOriginalNonWorldLightingReceiverOwnerCurrent(int64 ExpectedLevelGeneration) const;
    bool RegisterOriginalNonWorldLightingReceiver(
        ARedFactionBrowserCharacter* Character, int64 ExpectedLevelGeneration);
    bool IsOriginalNonWorldLightingReceiverRegistered(
        ARedFactionBrowserCharacter* Character, int64 ExpectedLevelGeneration) const;
    void UnregisterOriginalNonWorldLightingReceiver(
        ARedFactionBrowserCharacter* Character, int64 ExpectedLevelGeneration);
    void FlushOriginalNonWorldLightingReceivers();
    // Pickups and mesh objects are lit the way characters are.
    void RelightOriginalNonWorldProps(float DeltaSeconds);
    float OriginalPropRelightSeconds = 0.0f;
    int32 CountEligibleOriginalTransientWorldPointLights() const;
    bool RebuildOriginalTransientDynamicLightMesh(FString& OutError);
    void RefreshOriginalTransientDynamicLightMesh();
    void RetireDeferredOriginalTransientWorldPointLightsAfterProjectionFlush();
    void SetOriginalWorldLightOverlayOwnership(bool bOverlayOwnsWorldLighting);
    void ApplyOriginalDynamicLightIntensityPresentation(
        const TArray<int32>& LightIndices);
    void RebuildSpawnedAmbientSounds();
    void UpdateRuntimeAmbientSounds(float DeltaSeconds = 0.0f);
    void RefreshRuntimeLightSelection(float DeltaSeconds);
    void UpdateRuntimeChangingLights(float DeltaSeconds);
    void ApplyRuntimeLightIntensityPresentation(const TArray<int32>& LightIndices);
    void InitializeRuntimeLightStates();
    bool RebuildRuntimeLightStateLookup(bool bRequireMatchingImportedLights);
    bool IsRuntimeLightEnabledByIndex(int32 LightIndex) const;
    float GetRuntimeLightIntensityMultiplierByIndex(int32 LightIndex) const;
    bool SetRuntimeLightEnabledByIndex(int32 LightIndex, bool bEnabled);
    void CommitRuntimeLightStateChanges();
    void InitializeRuntimeMissionStates();
    bool ValidateRuntimeMissionStates() const;
    bool RebuildRuntimeMissionStateLookups();
    void ApplyRuntimeMissionStatePresentation();
    void CommitRuntimeMissionStateChanges();
    bool ApplyImportedPushRegionState(const FRedFactionLevelEvent& Event, bool bEnabled);
    void TickJumpPads();
    // Characters already inside a pad, so its sound plays once per launch.
    TSet<TWeakObjectPtr<ACharacter>> JumpPadRiders;
    bool ValidateImportedPushRegionStateTargets(
        const FRedFactionLevelEvent& Event, bool bForward, FString& OutError) const;
    bool ApplyRuntimeAmbientSoundPresentationByUid(int64 SoundUid, bool bEnabled);
    bool DispatchImportedLightingEvent(int32 EventIndex);
    bool ValidateImportedMissionEventGraph(
        int32 EventIndex,
        FString& OutError,
        int32* OutExpandedNodeCount = nullptr) const;
    friend class FRedFactionMoverMissionActivationTest;
    friend class FRedFactionMoverSpecializedEventsTest;
    friend class FRedFactionMoverOccupancyWorldTest;
    FRedFactionMoverOccupancyState QueryImportedMoverOccupancy(int64 Generation, int64 MoverUid, int64 TriggerUid, bool bEndpointCheck);
    bool IsImportedMoverTargetAvailable(int64 Uid) const;
    bool DispatchImportedMoverTarget(int64 Uid, bool bEnable);
    int64 ActiveMissionTriggerUid = -1;
    bool bActiveMissionForward = true;
    bool ScheduleImportedMissionEvent(int32 EventIndex, bool bMissionGraphDispatch);
    bool DispatchImportedMissionEvent(int32 EventIndex);
    bool DispatchImportedMissionEventNode(
        int32 EventIndex,
        int32 Depth,
        int32& InOutDispatchedNodeCount,
        bool& bOutLightStateChanged);
    ARedFactionWeaponPickupActor* SpawnDroppedWeaponPickup(
        const FRedFactionDroppedWeaponPickup& DroppedPickup);
    void UpdatePendingImportedLightingEvents(float DeltaSeconds);
    void UpdateActiveImportedMissionMessage(float DeltaSeconds);
    void TrackImportedMissionMessageAudio(int64 EventUid, UAudioComponent* AudioComponent, bool bOrdinaryHudOverride);
    void StopImportedMissionMessageAudio();
    void RebuildImportedSceneInteractions();
    void RefreshNavMeshBoundsVolume();
    void QueueUnrealGeoLightingRefresh();
    void UpdatePendingUnrealGeoLightingRefresh();
    void FlushPendingUnrealGeoLightingRefresh();
    void QueueUnrealGeoNavigationRefresh();
    void UpdatePendingUnrealGeoNavigationRefresh(float DeltaSeconds);
    void FlushPendingUnrealGeoNavigationRefresh();
    void ClearImportedEnvironmentLighting();
    void ResetImportedModernEnvironmentTransition();
    void SetImportedModernEnvironmentTransitionTarget(
        const FRedFactionModernEnvironmentPresentationState& TargetState);
    void UpdateImportedModernEnvironmentTransition(float DeltaSeconds);
    void ApplyImportedModernEnvironmentPresentationState();
    void RefreshGraphicsPipelineState(bool bRefreshOwnedVisualActors);
    void RequestGraphicsPipelineTemporalHistoryReset();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewGraphicsPipeline);
    void HandleOriginalGammaChanged(float NewGamma);
    void ApplyImportedWorldPausedState();
    bool AddImportedSceneInteractionVolume(
        ERedFactionSceneInteractionKind Kind,
        int32 SourceTriggerIndex,
        int32 SourceClutterIndex,
        int64 SourceUid,
        const FString& SourceName,
        const FVector& Position,
        const FRotator& Rotation,
        const FVector& Extent,
        bool bNpcActivates,
        const TArray<int32>& LinkedIds);
    void SetImportedDoorOpen(
        int32 InteractionIndex,
        bool bOpen,
        AActor* InteractingActor,
        bool bExplicitUse);
    void ActivateImportedLadder(ACharacter* Character, int32 InteractionIndex);
    void DeactivateImportedLadder(ACharacter* Character, int32 InteractionIndex);
    int32 FindImportedClutterIndexByUid(int64 ClutterUid) const;
    void ResolveImportedDoorClutterLinks(FRedFactionSceneInteractionRuntime& Interaction) const;
    FString DescribeImportedDoorClutterLinks(const FRedFactionSceneInteractionRuntime& Interaction) const;
    int32 FindSceneInteractionIndexForComponent(const UPrimitiveComponent* Component) const;
    int32 FindBestSceneInteractionForActor(const AActor* InteractingActor, float MaxDistance) const;
    void RecordUnrealGeoPreflightFailure(
        EUnrealGeoCutFailureStage FailureStage,
        const FString& Error);
    bool ResolveImpactMeshSectionIndex(
        const FHitResult& ImpactResult,
        int32& OutSectionIndex) const;
    bool CanonicalizeUnrealGeoRfSavedWorldPosition(
        const FVector& WorldPosition,
        FVector& OutWorldPosition,
        FString& OutError) const;
    UFUNCTION()
    void OnSceneInteractionBeginOverlap(
        UPrimitiveComponent* OverlappedComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComp,
        int32 OtherBodyIndex,
        bool bFromSweep,
        const FHitResult& SweepResult);
    UFUNCTION()
    void OnSceneInteractionEndOverlap(
        UPrimitiveComponent* OverlappedComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComp,
        int32 OtherBodyIndex);
    bool ApplyGeomodDamageInternal(const TArray<FVector>& WorldOrigins, float Radius, float ImpulseStrength, const FVector& WorldDirection, EUnrealGeoOperationKind OperationKind, FString& OutError, const FString* InteriorTextureOverride = nullptr, bool bRequestedOpenTunnelExit = false, int32 ExpectedBreakthroughSourceFaceIndex = INDEX_NONE, FUnrealGeoCutResult* OutCutResult = nullptr, const FQuat* CutterOrientationOverride = nullptr, const FVector* CutterConstraint0Override = nullptr, const FVector* CutterConstraint1Override = nullptr, bool bClipCraterExteriorToImpactPlane = false, EUnrealGeoDestructionPipeline OperationPipeline = EUnrealGeoDestructionPipeline::Unspecified, int32 RfCutterIdOverride = INDEX_NONE, FUnrealGeoOperationRecord* OutAppliedOperationRecord = nullptr, const TArray<FUnrealGeoRfChildOperationRecord>* ChildOperationsOverride = nullptr, int32 CutterCompositionSchemaVersion = 0, int32 SourceRoomIdOverride = INDEX_NONE, FUnrealGeoApplyOutcome* OutApplyOutcome = nullptr, int32 PipelineSemanticsVersionOverride = 0);
    bool ResolveUnrealGeoCutterAdmission(EUnrealGeoDestructionPipeline OperationPipeline, const FVector& WorldOrigin, float RequestedRadius, FUnrealGeoRfRegionAdmission& OutAdmission, FString& OutError) const;
    bool BuildGeomodTunnelPath(const FVector& WorldOrigin, const FVector& WorldDirection, float Radius, float StepDistance, int32 MaxSteps, TArray<FVector>& OutWorldOrigins, int32& OutExpectedBreakthroughSourceFaceIndex) const;
    bool BuildUnrealGeoTunnelSection(const TArray<FVector>& LocalOrigins, const FVector& LocalDirection, float Radius, const FString& TextureName, bool bOpenTunnelExit, FRedFactionMeshSection& OutSection, const TArray<FVector>* CutterPositions = nullptr, const TArray<int32>* CutterIndices = nullptr, const TArray<FUnrealGeoMode3SolidInterval>* Mode3SolidIntervals = nullptr, int32 TextureWidth = 16, int32 TextureHeight = 16) const;
    bool BuildUnrealGeoCavitySection(const FVector& LocalOrigin, float Radius, const FString& TextureName, FRedFactionMeshSection& OutSection, const TArray<FVector>* CutterPositions = nullptr, const TArray<int32>* CutterIndices = nullptr, const FVector* LocalInwardDirection = nullptr, const TArray<FUnrealGeoMode3SolidInterval>* Mode3SolidIntervals = nullptr, int32 TextureWidth = 16, int32 TextureHeight = 16) const;
    bool RebuildImportedMesh(FString& OutError, bool bDeferNavigationRefresh = false);
    bool RebuildImportedMeshSections(const TArray<int32>& SectionIndices, FString& OutError);
    void RebuildUnrealGeoSectionBounds();
    void UpdateUnrealGeoSectionBounds(const TArray<int32>& SectionIndices);
    void ResolveUnrealGeoGeneratedMaterial(const FString& TextureOverride, FString& OutTextureName, int32& OutTextureWidth, int32& OutTextureHeight) const;
    void SpawnUnrealGeoImpactFx(const FVector& WorldOrigin, const FVector& CavityWorldOrigin, float Radius, float ImpulseStrength);
    void ClearUnrealGeoApertureLights();
    void RefreshUnrealGeoApertureLights();
    void SpawnGeomodDebris(const FVector& WorldOrigin, const FVector& WorldDirection, float Radius, float ImpulseStrength, int32 RequestedPieces, const TArray<FVector>& LocalTriangleCenters, const TArray<FUnrealGeoRemovedFragment>& RemovedFragments, int32 OperationSequence, EUnrealGeoDestructionPipeline OperationPipeline, const FString& TextureName);
    UArrowComponent* CreateMarker(const FName ComponentName, const FVector& Position, const FRotator& Rotation, const FColor& Color, float ArrowLength);
    void ClearGeoRegionVisualization();
    void RebuildGeoRegionVisualization();

    bool bDamageKeptToGeoRegions = false;

    UPROPERTY(Transient)
    bool bGeoRegionsVisible = false;

    UPROPERTY(Transient)
    int32 VisibleGeoRegionCount = 0;

    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> GeoRegionVisualizationComponent;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> GeoRegionVisualizationMaterial;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UArrowComponent>> MarkerComponents;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionWeaponPickupActor>> SpawnedWeaponPickups;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionVfxItemActor>> SpawnedTeamBanners;
    // Host construction/retirement fence; a nested rebuild supersedes old IO.
    uint64 NativeItemRebuildSerial = 0;
    TSharedPtr<FRedFactionNativeMissionImportLease> NativeMissionImportLease;

    TArray<TWeakObjectPtr<ARedFactionWeaponPickupActor>> SpawnedDroppedWeaponPickups;
    bool bClearingSpawnedDroppedWeaponPickups = false;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionImportedMeshActor>> SpawnedClutterActors;

    TArray<FRedFactionRetailHUDTargetBinding> RetailHUDTargetRegistry;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionUnrealGeoDebrisActor>> SpawnedUnrealGeoDebrisActors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USpotLightComponent>> UnrealGeoApertureLightComponents;
    TArray<FUnrealGeoApertureOpening> UnrealGeoApertureOpenings;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AActor>> SpawnedLevelLights;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UAudioComponent>> SpawnedAmbientSoundComponents;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USoundWaveProcedural>> SpawnedAmbientSoundWaves;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UBoxComponent>> SceneInteractionVolumes;

    UPROPERTY(Transient)
    TObjectPtr<AActor> ImportedEnvironmentDirectionalLight;

    UPROPERTY(Transient)
    TObjectPtr<AActor> ImportedEnvironmentSkyLight;

    UPROPERTY(Transient)
    TObjectPtr<AActor> ImportedEnvironmentFog;

    UPROPERTY(Transient)
    TObjectPtr<APostProcessVolume> ImportedEnvironmentPostProcessVolume;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> ImportedOriginalLinearFogMaterialInstance;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> ImportedOriginalGammaMaterialInstance;

    UPROPERTY(Transient)
    TObjectPtr<ASkyAtmosphere> ImportedEnvironmentSkyAtmosphere;

    UPROPERTY(Transient)
    TObjectPtr<ARedFactionSkyActor> RealSky;

    TArray<int32> SkyOpeningRooms;
    TSet<int32> OutdoorRooms;
    // The whole painted light of each outdoor material.
    TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, float> PaintedLight;
    float PaintedLightShare = 1.0f;
    double NextPaintedLightSeconds = 0.0;
    ERedFactionSkyKind RealSkyKind{};
    bool bSkyInView = true;
    float UnderSky = 0.0f;
    bool bViewUnderOpenSky = false;
    bool bVolumetricFogHeldBack = false;

    uint32 ImportedEnvironmentSkyCaptureSignature = 0;
    uint32 ImportedEnvironmentManualSkyRecaptureCount = 0;
    bool bHasImportedEnvironmentSkyCaptureSignature = false;
    bool bImportedEnvironmentSkyLightActive = false;
    bool bHasImportedModernEnvironmentPresentationState = false;
    bool bImportedModernEnvironmentTransitionPending = false;
    FRedFactionModernEnvironmentPresentationState
        ImportedModernEnvironmentPresentationState;
    FRedFactionModernEnvironmentPresentationState
        ImportedModernEnvironmentPresentationTarget;

    UPROPERTY(Transient)
    TObjectPtr<ANavMeshBoundsVolume> SpawnedNavMeshBoundsVolume;

    bool bPendingUnrealGeoLightingRefresh = false;
    bool bPendingUnrealGeoNavigationRefresh = false;
    float PendingUnrealGeoNavigationRefreshDelaySeconds = 0.0f;

    UPROPERTY(Transient)
    TArray<FRedFactionMeshSection> ImportedMeshSections;

    UPROPERTY(Transient)
    TArray<FRedFactionMeshSection> ImportedBaseMeshSections;

    UPROPERTY(Transient)
    TArray<FRedFactionMeshSection> AuthoredSkyMeshSections;

    UPROPERTY(Transient)
    int32 AuthoredSkyRoomIndex = INDEX_NONE;

    UPROPERTY(Transient)
    float AuthoredSkyDepthScale = 1.0f;

    // Skybox_State copies only the authored axis byte and degrees-per-second.
    // RF preserves the accumulated angle across those events and level reset.
    int32 RuntimeSkyboxRotationAxis = TEXT('x');
    float RuntimeSkyboxRotationDegreesPerSecond = 0.0f;
    float RuntimeSkyboxRotationAngleDegrees = 0.0f;

    TArray<FBox> UnrealGeoSectionBounds;
    FUnrealGeoTopologySnapshot UnrealGeoTopologySnapshot;
    FUnrealGeoTopologySnapshot ImportedBaseUnrealGeoTopologySnapshot;
    mutable FRedFactionRuntimeGeometry RuntimeGeometry;

    // Liquid is not solid to players: its authored faces collide on a twin
    // component they pass through (traces and AI still hit it), and they swim.
    void UpdateLiquidCollision();
    void UpdateLiquidSwimming();
    void UpdateLiquidSounds();
    // Water that rises or falls (Set_Liquid_Depth): the rooms' uids, the new
    // depth in centimeters and how long it takes.
    struct FImportedLiquidMove
    {
        int64 Generation = 0;
        int32 RoomIndex = INDEX_NONE;
        float From = 0.0f;
        float To = 0.0f;
        float Seconds = 0.0f;
        float Elapsed = 0.0f;
    };
    TArray<FImportedLiquidMove> ImportedLiquidMoves;
    TMap<int32, float> MovedLiquidDepths;
    int64 MovedLiquidGeneration = 0;
    void MoveImportedLiquid(int64 RoomUid, float Depth, float Seconds);
    void StopImportedLiquid(int64 RoomUid);
    void UpdateImportedLiquidMoves(float DeltaSeconds);
    bool IsLiquidSurfaceSection(int32 SectionIndex) const;
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> LiquidCollisionComponent;
    UPROPERTY(Transient)
    TObjectPtr<class APhysicsVolume> LiquidWaterVolume;
    TArray<int32> LiquidCollisionSections;
    uint64 LiquidCollisionKey = 0;

    // Water and lava surfaces, drawn by the Unreal pipeline only.
    void UpdateUnrealLiquidSurfaces();
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> UnrealLiquidMeshComponent;
    TArray<int32> UnrealLiquidRooms;
    uint64 UnrealLiquidSurfaceKey = 0;
    // Pictures the designer put on the walls, and the bags of sandbag walls.
    void UpdateLevelOverlays();
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> LevelDecalMeshComponent;
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> SandbagMeshComponent;
    // Placed blood that the Unreal look draws wet.
    UPROPERTY(Transient)
    TArray<TObjectPtr<class UDecalComponent>> LevelBloodDecals;
    uint64 LevelOverlayKey = 0;

    // Authored opaque liquid faces that the drawn surface replaces.
    TArray<int32> UnrealLiquidHiddenSections;
    TSharedPtr<const FRedFactionNativeMovingSolidBirthCohort> NativeMovingSolidBirth;
    uint64 MovingGeometryBuildSequence = 0;
    bool PrepareNativeMovingSolidBirth(const TSharedPtr<const FRedFactionNativeGeometryScene>& InitialStaticScene,
        FString& OutError);
    mutable TSharedPtr<FRedFactionOriginalAINavigationScene> OriginalAINavigationScene;
    mutable int64 OriginalAINavigationGeneration = INDEX_NONE;
    mutable uint64 OriginalAINavigationPublicationEpoch = 0;
    int64 RuntimeGeometryLevelGeneration = 0;
    bool bRuntimeGeometryPublished = false;
    uint64 RuntimeGeometryPublicationEpoch = 0;
    bool EnsureImportedRuntimeGeometry() const;
    mutable TArray<int32> OriginalProjectedShadowPolygonIndicesByMinimumX;
    mutable TArray<int32> OriginalProjectedShadowPolygonIndicesByMinimumY;
    mutable TArray<int32> OriginalProjectedShadowPolygonIndicesByMinimumZ;
    mutable int64 OriginalProjectedShadowSpatialIndexGeneration = 0;
    mutable int64 OriginalProjectedShadowSpatialIndexTopologyHash = 0;
    mutable int32 OriginalProjectedShadowSpatialIndexPolygonCount = 0;
    mutable bool bOriginalProjectedShadowSpatialIndexValid = false;

    TArray<FRedFactionSceneInteractionRuntime> SceneInteractions;
    TSet<int32> ActiveImportedTriggerMissionDispatchIndices;
    TMultiMap<int64, int32> RuntimeLightStateIndicesByUid;
    TMap<int64, int32> ImportedLightingEventIndexByUid;
    enum class EImportedRemoveObjectOwner : uint8
    {
        Unsupported,
        Character,
        AmbientSound,
        Light,
        Event,
        Trigger,
        LevelEffect,
        // Known to the level, but not (or no longer) in the world.
        Absent
    };
    struct FImportedRemoveObjectTarget
    {
        EImportedRemoveObjectOwner Owner = EImportedRemoveObjectOwner::Unsupported;
        int32 SourceIndex = INDEX_NONE;
        ARedFactionBrowserCharacter* Character = nullptr;
    };
    FImportedRemoveObjectTarget ResolveImportedRemoveObjectTarget(int64 TargetUid) const;
    bool ValidateImportedRemoveObjectTargets(const FRedFactionLevelEvent& Event, FString& OutError) const;

    struct FImportedEntityCharacterBinding
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Character;
        int64 LevelGeneration = 0;
    };
    TMap<int64, FImportedEntityCharacterBinding> RuntimeCharacterByImportedEntityUid;
    // The RF common object can outlive a streaming binding and retire before
    // the UE source body completes its visual corpse handoff.
    struct FImportedEntityCommonObject : FImportedEntityCharacterBinding
    {
        bool bPendingRemoval = false;
        bool bRetired = false;
        bool bSuspended = false;
    };
    TMap<int64, FImportedEntityCommonObject> ImportedEntityCommonObjects;
    struct FImportedClutterCommonObject
    {
        TWeakObjectPtr<ARedFactionImportedMeshActor> Actor;
        int64 LevelGeneration = 0;
        float RemovalDelayRemainingSeconds = 0.0f;
        bool bPendingRemoval = false;
        bool bRetired = false;
    };
    TMap<int64, FImportedClutterCommonObject> ImportedClutterCommonObjects;
    struct FImportedTriggerAttachment
    {
        TWeakObjectPtr<AActor> Owner;
        TWeakObjectPtr<USceneComponent> OwnerComponent;
        int64 OwnerUid = -1;
        FTransform Pose = FTransform::Identity;
        bool bHasPose = false;
        bool bPendingRemoval = false;
        bool bRetired = false;
    };
    TMap<int32, FImportedTriggerAttachment> ImportedTriggerAttachments;
    int64 TriggerAttachmentGeneration = INDEX_NONE;
    bool bInitializingTriggerAttachments = false;
    void InitializeImportedTriggerAttachments();
    void UpdateImportedTriggerAttachments(int32 OnlyTriggerIndex = INDEX_NONE);
    void ApplyImportedTriggerAttachmentVolumes(int32 TriggerIndex);
    FRedFactionLevelTrigger GetRuntimeImportedTrigger(int32 TriggerIndex) const;
    bool IsImportedTriggerRetired(int32 TriggerIndex) const;
    friend class FRedFactionTriggerAttachmentWorldTest;
    TSet<int32> ForwardEnabledTriggerScanIndices;
    // Events deleted by Remove_Object. The deletion is deferred to the next
    // drain, like that of every other common object.
    TSet<int64> PendingRemovedImportedEventUids;
    TSet<int64> RemovedImportedEventUids;
    int64 RemovedImportedEventGeneration = INDEX_NONE;
    bool IsImportedEventRemoved(int64 EventUid) const;
    void QueueImportedEventRemoval(int64 EventUid);
    bool QueueImportedTriggerRemoval(int32 TriggerIndex);
    // Links a trigger cannot run are skipped and reported once.
    TSet<TPair<int64, int64>> ReportedUnsupportedTriggerLinks;
    TMap<int32, double> UnsupportedTriggerRetryTimes;
    void ReportUnsupportedTriggerLink(const TCHAR* Source, int64 TriggerUid, int64 TargetUid, const FString& Reason);
    void RegisterImportedClutterCommonObject(ARedFactionImportedMeshActor* Actor);
    bool EnableImportedTriggerByUid(int64 TriggerUid, bool bEnable = true);
    void UpdateForwardEnabledTriggerScans();
    bool IsActorInsideRuntimeTrigger(int32 TriggerIndex, const AActor* Actor) const;
    void UpdateImportedTriggerMovementScans();
    void UpdateSharedMissionTriggerScans(int64 Generation);
    void AdvanceImportedTriggerClock(float DeltaSeconds);
    void InitializeImportedAirlocks();
    bool AdmitImportedAirlockQuery(int32 TriggerIndex, AActor* Activator, bool bExplicitUse, bool& bOutDelayed);
    void UpdateImportedAirlocks(int32 OnlyTriggerIndex = INDEX_NONE);
    bool ShouldSuppressAirlockMovers(int32 TriggerIndex) const;
    struct FImportedAirlockPending
    {
        FRedFactionAirlockCycle Cycle;
        TWeakObjectPtr<AActor> Activator;
        bool bExplicitUse = false;
        uint64 SkipAttachmentFrame = MAX_uint64;
    };
    TArray<FImportedAirlockPending> ImportedAirlocks;
    TArray<bool> ImportedRoomPressurized;
    int64 AirlockGeneration = INDEX_NONE;
    friend class FRedFactionAirlockWorldTest;
    friend class FRedFactionAirlockRetailTest;
    ERedFactionTriggerQueryResult TestImportedTriggerEntity(int32 InteractionIndex, AActor* Actor, bool bExplicitUse, bool* bOutCommitted = nullptr);
    FRedFactionTriggerUseScanResult ScanImportedTriggersForUse(AActor* Actor);
    bool ScanImportedAutoTriggersForUse(AActor* Actor, bool& bOutCommitted);
    void InitializeImportedAutoTriggerBindings();
    struct FImportedAutoTriggerTarget { int64 Uid = 0; TWeakObjectPtr<ARedFactionBrowserCharacter> Character; };
    TMap<int32, TArray<FImportedAutoTriggerTarget>> ImportedAutoTriggerTargets;
    int64 AutoTriggerBindingGeneration = INDEX_NONE;
    friend class FRedFactionTriggerUseWorldTest;
    friend class FRedFactionTriggerUseRetailTest;
    friend class FRedFactionRetailDoorAutoOpenTest;
    friend class FRedFactionRetailDoorNpcTest;
    friend class FRedFactionTriggerInsideTimeWorldTest;
    friend class FRedFactionTriggerInsideTimeRetailTest;
    friend class FRedFactionTriggerGeometryWorldTest;
    struct FImportedNativeEntityRosterConstruction
    {
        uint64 Token = 0;
        int64 Generation = 0;
        uint64 Publication = 0;
        TSharedPtr<const FRedFactionNativeMissionImportLease> Import;
        int32 ExpectedRows = 0;
        int32 SuccessfulRows = 0;
        TSet<int32> NativeRejectedOrdinals;
        uint64 ResultsRevision = 0;
        bool bClosed = false;
        bool bAborted = false;
    };
    FImportedNativeEntityRosterConstruction NativeEntityRosterConstruction;
    uint64 NativeEntityRosterConstructionSequence = 0;
    int64 ImportedEntityInitializationGeneration = INDEX_NONE;
    int64 StartupTriggerGeneration = INDEX_NONE;
    bool bDispatchingStartupTriggers = false;
    bool FinalizeImportedStartup();
    friend class FRedFactionLevelStartupTest;
    friend class FRedFactionMissionInvertTest;
    friend class FRedFactionMissionProtectionTest;
    friend class FRedFactionMissionUnHideTest;
    bool QueueImportedUnHide(const FRedFactionLevelEvent& Event, bool bShow);
    void UpdateImportedUnHide();
    void ResetImportedMissionVisibility();
    void EnsureImportedVisibilityGeneration();
    void SetImportedCommonInactive(int64 Uid, bool bInactive);
    bool IsImportedCommonInactive(int64 Uid) const;
    void SetImportedActorInactive(AActor* Actor, bool bInactive);
    bool IsImportedVisibilitySegmentObstructed(const FVector& Start, const FVector& End) const;
    TMap<int64, TSharedPtr<FRedFactionUnHideRuntime>> UnHideRuntimeByUid;
    TMap<int64, bool> MissionCommonInactiveOverrides;
    TArray<TWeakObjectPtr<AActor>> MissionInactiveActors;
    int64 MissionVisibilityGeneration = INDEX_NONE;
    bool ApplyImportedMissionProtection(const FRedFactionLevelEvent& Event, bool bEnable);
    bool ApplyImportedMissionAlarm(const FRedFactionLevelEvent& Event, bool bEnable, FString& OutEffectsDiagnostic);
    void UpdateImportedMissionProtection(float DeltaSeconds);
    void AdvanceImportedMissionProtectionClock(float DeltaSeconds);
    void ResetImportedMissionProtection();
    bool IsImportedProtectionCommonUid(int64 Uid) const;
    void SetImportedCommonProtection(int64 Uid, bool bEnable);
    void SetImportedActorProtection(AActor* Actor, bool bEnable);
    int64 MissionProtectionGeneration = INDEX_NONE;
    double MissionProtectionClockMilliseconds = 0;
    TMap<int64, int64> MissionProtectionDeadlines;
    TMap<int64, bool> MissionCommonProtectionOverrides;
    TArray<TWeakObjectPtr<AActor>> MissionProtectionActors;
    // Sound, damage, item, AI-order and logic events
    // (RedFactionImportedLevelActorMissionEvents.cpp).
    friend class FRedFactionMissionEffectsFixture;
    struct FImportedMissionVoice
    {
        TWeakObjectPtr<UAudioComponent> Component;
        float ReverseAfterSeconds = 0.0f;
        bool bPaused = false;
    };
    struct FImportedCyclicTimer
    {
        bool bEnabled = false;
        int32 FiredCount = 0;
        float RemainingSeconds = 0.0f;
    };
    static bool IsImportedMissionEffectSharedInMultiplayer(ERedFactionLevelEventKind Kind);
    // Emitters, bolts and cutscenes (RedFactionImportedLevelActorEffects.cpp).
    struct FImportedCutsceneRun
    {
        int32 SceneIndex = INDEX_NONE;
        int32 ShotIndex = INDEX_NONE;
        float ShotSeconds = 0.0f;
        bool bPlayerWasHidden = false;
        TWeakObjectPtr<class ACameraActor> Camera;
        TWeakObjectPtr<ARedFactionBrowserCharacter> Player;
    };
    TOptional<FImportedCutsceneRun> ImportedCutscene;
    TMap<int64, TWeakObjectPtr<AActor>> LevelEffectActors;
    // Emitters and bolts switched by the mission, and people whose death no
    // longer ends the game.
    TMap<int64, bool> MissionSwitches;
    int64 LevelEffectGeneration = INDEX_NONE;
    bool bMissionLost = false;
    void SpawnImportedLevelEffects();
    void DestroyImportedLevelEffects();
    void SetImportedLevelEffectEnabled(int64 Uid, bool bEnabled);
    bool StartImportedCutscene(int64 EventUid);
    void BeginImportedCutsceneShot();
    void UpdateImportedCutscene(float DeltaSeconds);
    void StopImportedCutscene(bool bTellLevel);
    void EndImportedGame(const FString& Name);
    void UpdateImportedEndgameDeaths();
    void SetImportedAlarmSiren(const FRedFactionLevelEvent& Event, bool bOn);
    // Returns whether the event's own targets are activated afterwards.
    bool ApplyImportedMissionEffect(const FRedFactionLevelEvent& Event, bool bForward);
    void ApplyImportedMonitorState(const FRedFactionLevelEvent& Event);
    void ApplyImportedMissionOrder(const FRedFactionLevelEvent& Event, bool bForward);
    void UpdateImportedMissionEffects(float DeltaSeconds);
    void ResetImportedMissionEffects();
    void EnsureImportedMissionEffectGeneration();
    void PresentImportedMissionSound(const FRedFactionLevelEvent& Event, bool bForward);
    bool StartImportedMissionVoice(const FRedFactionLevelEvent& Event, const FString& FileName, float ReverseAfterSeconds);
    void SetImportedMissionSoundsPaused(bool bPaused);
    void ApplyImportedMissionDamage(AActor* Target, float Damage, const FString& DamageTypeName, bool bContinuous);
    void ApplyImportedMissionExplosion(const FRedFactionLevelEvent& Event);
    void GiveImportedMissionItem(const FRedFactionLevelEvent& Event);
    void SetImportedNavigationPointEnabled(int64 PointUid, bool bEnabled);
    void DispatchImportedMissionEventFromUpdate(int32 EventIndex);
    // Characters and clutter by common UID. The position also covers events,
    // items, triggers, target markers and movers.
    AActor* ResolveImportedMissionActor(int64 Uid) const;
    bool ResolveImportedMissionPosition(int64 Uid, FVector& OutWorldPosition) const;
    void ForEachImportedMissionActor(const FRedFactionLevelEvent& Event, TFunctionRef<void(int64, AActor*)> Visit) const;
    ARedFactionBrowserCharacter* GetImportedMissionPlayer() const;
    int64 MissionEffectGeneration = INDEX_NONE;
    TMap<int64, FImportedMissionVoice> MissionVoicesByEventUid;
    TWeakObjectPtr<UAudioComponent> MissionMusic;
    TMap<int64, FImportedCyclicTimer> MissionCyclicTimers;
    TMap<int64, float> MissionWatchedHealthByUid;
    TSet<int64> FiredMissionMonitorUids;
    TMap<FString, int32> MissionGoals;
    TMap<int32, float> MissionNavigationPointRadii;
    TOptional<float> MissionPreviousGravityZ;
    float MissionLastCountdownSeconds = 0.0f;
    TWeakObjectPtr<AActor> ActiveMissionActivator;
    int64 WhenDeadMonitorGeneration = INDEX_NONE;
    TSet<int64> FiredWhenDeadEventUids;
    TSet<int64> ReportedUnsupportedWhenDeadEventUids;
    bool ValidateImportedWhenDeadTargets(const FRedFactionLevelEvent& Event, FString& OutError) const;
    void DrainImportedEntityCommonObjectRemovals(float DeltaSeconds = 0.0f);
    void UpdateImportedWhenDeadEvents();
    TMap<int64, int32> RuntimeSwitchStateIndexByEventUid;
    TMap<int64, int32> RuntimeAmbientStateIndexByUid;
    TMap<int64, int32> RuntimeAmbientSoundRecordIndexByUid;
    TArray<int32> RuntimeAmbientSoundImportedIndices;
    TArray<float> RuntimeAmbientSoundSourceGains;
    TArray<int32> RuntimeAmbientSoundFrontendSlots;
    TArray<float> RuntimeAmbientSoundAdmissionDelayRemainingSeconds;
    TArray<bool> RuntimeAmbientSoundAdmissionPending;
    int32 RuntimeAmbientSoundActiveSlotCount = 0;
    FRedFactionHUDMessageState OrdinaryHUDMessage;
    FRedFactionHUDMessageState PersonaHUDMessage;
    uint64 NextHUDMessageSequence = 0;
    TWeakObjectPtr<UAudioComponent> PersonaHUDVoice;
    TMap<FString, TWeakObjectPtr<UAudioComponent>> PersonaHUDVoicesByName;
    bool bHasPendingImportedLevelTransitionRequest = false;
    FRedFactionImportedLevelTransitionRequest PendingImportedLevelTransitionRequest;
    TMap<int64, TWeakObjectPtr<UAudioComponent>> ActiveImportedMessageAudioByEventUid;
    TArray<TWeakObjectPtr<UAudioComponent>> ActiveImportedMessageAudioForCleanup;
    struct FPendingImportedLightingEvent
    {
        int32 EventIndex = INDEX_NONE;
        int64 EventUid = 0;
        int64 LevelGeneration = 0;
        float RemainingDelaySeconds = 0.0f;
        bool bMissionGraphDispatch = false;
        int64 TriggerUid = -1;
        bool bForward = true;
        TWeakObjectPtr<AActor> Activator;
    };
    TArray<FPendingImportedLightingEvent> PendingImportedLightingEvents;
    TMap<TWeakObjectPtr<ACharacter>, int32> ActiveLadderCharacters;
    int32 NextUnrealGeoOperationSequence = 0;
    bool bReplayingUnrealGeoOperations = false;
    bool bApplyingReplicatedUnrealGeoHistory = false;
    // The replicated property is wire ingress on clients. Keep the last
    // successfully reconstructed ledger separate so a rejected payload cannot
    // describe geometry that was rolled back to an older applied generation.
    TArray<FUnrealGeoOperationRecord> LastSuccessfullyAppliedClientUnrealGeoOperationHistory;
    // A separate array is required because an authoritative empty history is a
    // real pending payload, not the absence of one; the bool carries presence.
    TArray<FUnrealGeoOperationRecord> PendingReplicatedUnrealGeoOperationHistory;
    bool bPendingReplicatedUnrealGeoHistory = false;
    int32 ActiveReplayUnrealGeoOperationSequence = INDEX_NONE;
    int32 NextPersistentUnrealGeoDebrisId = 0;
    float UnrealGeoDebrisStateCaptureAccumulator = 0.0f;
    float RuntimeLightSelectionRefreshAccumulator = 0.0f;
    FVector LastRuntimeLightSelectionViewLocation = FVector::ZeroVector;
    bool bHasRuntimeLightSelectionViewLocation = false;
    int32 LastRuntimeLightSelectionViewRoomIndex = INDEX_NONE;
    bool bHasOriginalFogViewState = false;
    int32 LastOriginalFogViewRoomIndex = INDEX_NONE;
    bool bLastOriginalFogViewUsesLiquid = false;
    bool bUnrealFogViewSubmerged = false;
    int32 ActiveRuntimeLightCount = 0;
    int32 ViewRelevantRuntimeLightCount = 0;
    float LastRuntimeLightFillPressure = 0.0f;
    bool bAllRuntimeLightsActive = false;
    int32 LastAppliedMaxRuntimeLights = INDEX_NONE;
    bool bLastAppliedLightingPhase1 = false;
    bool bLastAppliedLightingPhysical = false;
    int32 LastAppliedMaxShadowedRuntimeLights = INDEX_NONE;
    // Previous selection, used as hysteresis so lights near the cutoff do not flip each refresh.
    TSet<int32> PreviousSelectedRuntimeLightIndices;
    TSet<int32> PreviousShadowedRuntimeLightIndices;
    // Place of every level light in the Unreal look, clear of walls. W is the
    // length of a tube light.
    TArray<FVector4> UnrealLightPlacements;
    void UpdateUnrealLightPlacements();
    float LastAppliedRuntimeLightMaxDrawDistance = -1.0f;
    bool bHasAppliedRuntimeLightConfiguration = false;
    uint64 RuntimeLightStateGeneration = 0;
    uint64 LastAppliedRuntimeLightStateGeneration = MAX_uint64;
    bool bPendingReplicatedRuntimeLightStates = false;

    struct FRuntimeLightPresentationBinding
    {
        TWeakObjectPtr<AActor> LightActor;
        float IntensityPerMultiplier = 0.0f;
        float MaximumIntensity = 0.0f;
        double LastInReachSeconds = -1000.0;
    };
    TMap<int32, FRuntimeLightPresentationBinding> RuntimeLightPresentationByIndex;
    // Unreal pipeline only: eases intensity after a reselection so lights that
    // enter, or move between shadowed and fill roles, do not snap.
    struct FRuntimeLightFade
    {
        float StartIntensity = 0.0f;
        float TargetIntensity = 0.0f;
        float ElapsedSeconds = 0.0f;
    };
    TMap<int32, FRuntimeLightFade> RuntimeLightFadesByIndex;
    void UpdateRuntimeLightFades(float DeltaSeconds);
    void UpdateRuntimeShadowSelection();
    // Bit positions preserve RF's frame-local active-list order. Section masks
    // are the receiver broad phase. The outer triangle-mask array remains
    // section-aligned; empty inner arrays are zero-mask non-receivers.
    TArray<int32> OriginalRuntimeLightIndicesByMaskBit;
    TArray<uint32> OriginalRuntimeSectionLightMasks;
    TArray<TArray<uint32>> OriginalRuntimeTriangleLightMasks;
    TArray<FRedFactionMeshSection> OriginalDynamicLightMeshSections;
    TArray<int32> OriginalDynamicLightIndicesByOverlaySection;
    bool bOriginalWorldLightOverlayReady = false;

    struct FOriginalTransientWorldPointLightRegistration
    {
        TWeakObjectPtr<USceneComponent> PositionComponent;
        TWeakObjectPtr<UActorComponent> TickPrerequisiteComponent;
        int32 Handle = INDEX_NONE;
        int64 ExpectedLevelGeneration = 0;
        uint64 SourceSequence = 0;
        float AttenuationRadius = 0.0f;
        FLinearColor Color = FLinearColor::Black;
        float Brightness = 0.0f;
        FVector LastProjectedWorldPosition = FVector::ZeroVector;
        bool bHasLastProjectedWorldPosition = false;
        bool bPendingUnregisterAfterProjectionFlush = false;
    };
    TArray<FOriginalTransientWorldPointLightRegistration>
        OriginalTransientWorldPointLights;
    friend class ARedFactionBrowserCharacter;
    struct FOriginalNonWorldLightingReceiverRegistration
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Character;
        int64 ExpectedLevelGeneration = 0;
    };
    TArray<FOriginalNonWorldLightingReceiverRegistration> OriginalNonWorldLightingReceivers;
    bool CaptureOriginalNonWorldPointLights(
        TArray<FRedFactionOriginalNonWorldPointLight>& OutLights) const;
    TArray<int32> OriginalRuntimeReceiverSectionIndices;
    FBox OriginalRuntimeWorldReceiverBounds = FBox(ForceInit);
    TArray<FRedFactionMeshSection> OriginalTransientDynamicLightMeshSections;
    TArray<int32> OriginalTransientDynamicLightHandlesByOverlaySection;
    int32 OriginalRuntimeTransientWorldLightBudget = 0;
    int32 NextOriginalTransientWorldLightHandle = 1;
    uint64 NextOriginalTransientWorldLightSequence = 1;
    uint64 OriginalTransientWorldLightRegistryGeneration = 0;
    uint64 LastAppliedOriginalTransientWorldLightRegistryGeneration = MAX_uint64;
    bool bOriginalRuntimeWorldReceiverQueryAuthoritative = false;
    bool bOriginalTransientDynamicLightMeshReady = false;
    bool bOriginalTransientDynamicLightMeshDirty = false;
    TArray<int32> RuntimeChangingLightIndices;
    bool bPendingReplicatedRuntimeClutterStates = false;
    bool bPendingReplicatedRuntimePickupStates = false;
    bool bPendingReplicatedRuntimeTriggerStates = false;
    bool bPendingReplicatedRuntimeMissionStates = false;
    bool bRuntimePushRegionStatesReady = false;
    TArray<uint64> RuntimeTriggerLastActivationFrames;
    TArray<FRedFactionTriggerInsideTime> RuntimeTriggerInsideTimes;
    double ImportedTriggerClockMilliseconds = 0;
    TArray<int32> RuntimeClutterSkinCounts;
    bool bPendingReplicatedGlassBreakHistory = false;
    bool bApplyingReplicatedImportedLevelDescriptor = false;
    bool bImportedLevelReadyForNetworkGameplay = false;
    bool bPreserveModernEnvironmentAfterMaterialFailure = false;
    uint32 ImportedGraphicsPipelineTemporalResetCount = 0;
    FRedFactionImportedLevelDescriptor AppliedImportedLevelDescriptor;
    int64 ImportedLevelContentByteCount = 0;
    int64 ImportedLevelContentHash = 0;
    FGuid ImportedLevelCollisionBaselineGuid;
    bool bImportedLevelCollisionBuildRequested = false;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FDelegateHandle OriginalGammaChangedHandle;
    FDelegateHandle PBRChangedHandle;
    void HandlePBRChanged();
    bool bPendingWorldReentryGraphicsRefresh = false;
    TArray<FRedFactionGlassBreakRecord> PendingReplicatedGlassBreakHistory;
    TSet<int32> PendingGlassPresentationSequences;
    int32 NextGlassBreakSequence = 0;
    int32 LastReplayedGlassBreakSequence = INDEX_NONE;
    int32 LastObservedGlassBreakSequence = INDEX_NONE;

    UPROPERTY(Transient)
    FVector SpawnedNavMeshBoundsBaseExtent = FVector::ZeroVector;

    UPROPERTY(Transient)
    bool bImportedWorldPaused = false;
};
