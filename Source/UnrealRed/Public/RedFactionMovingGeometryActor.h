#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportTypes.h"
#include "RedFactionMoverRuntime.h"
#include "RedFactionUnrealGeoTopology.h"
#include "RedFactionShadowReceiverState.h"
#include "RedFactionMovingGeometryActor.generated.h"

class UProceduralMeshComponent;
class UAudioComponent;
class USoundWaveProcedural;
struct FRedFactionNativeGeometryScene;
struct FRedFactionNativeMovingSolidBirthCohort;

struct FRedFactionMoverOccupancyState
{
    bool bEndpointOccupied = false;
    bool bClosingOccupied = false;
};
DECLARE_DELEGATE_RetVal_FourParams(FRedFactionMoverOccupancyState, FRedFactionMoverOccupancyQuery, int64, int64, int64, bool);

DECLARE_DELEGATE_ThreeParams(FRedFactionMoverEffectConsumer, int64, int64, const FRedFactionMoverEffect&);

struct FRedFactionNativeGeometryMoverSweepFrame;
struct FRedFactionNativeGeometryWorldContactMover;

USTRUCT()
struct FRedFactionMovingSolidRuntime
{
    GENERATED_BODY()
    int64 Uid = -1;
    FTransform AuthoredPose = FTransform::Identity;
    TArray<int32> Contributors;
    // Keep source textures reachable after the level releases diagnostic data.
    UPROPERTY(Transient) TArray<FRedFactionMeshSection> Sections;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Mesh;
    bool bMissionInactive = false;
    uint8 ActiveCollisionMode = 0;
    // Original solid-local rings and raw RF admission fields, not render triangles.
    FUnrealGeoTopologySnapshot ShadowReceiverTopology;
    // Retained original solid-local rings/planes, independent of render sections.
    TSharedPtr<const FRedFactionNativeGeometryScene> NativePickupScene;
    FString NativePickupError;
    float NativePickupCommonRadiusRF = 0.0f;
    FVector3f NativePickupBoundsMinRF = FVector3f::ZeroVector;
    FVector3f NativePickupBoundsMaxRF = FVector3f::ZeroVector;
    // The pose as the mesh reports it, which is not bit for bit the composed
    // one: Unreal keeps the rotation as angles and rounds on the way back.
    FTransform NativePickupPose = FTransform::Identity;
    FTransform NativeComposedPose = FTransform::Identity;
    bool bNativePickupBoundsReady = false;
    TArray<float> NativeAuthoredBasisRF;
    FVector3f NativeAuthoredPositionRF = FVector3f::ZeroVector;
    uint32 NativeCommonFlags124 = 0x06000000u;
    uint32 NativeCommonFlags124KnownMask = 0x06040000u;
    //Known initial4BC210 room, not a query against later GeoMod geometry.
    int32 NativeInitialRoom = INDEX_NONE;
    bool bNativeInitialRoomKnown = false;

};

USTRUCT()
struct FRedFactionMoverAudioVoice
{
    GENERATED_BODY()
    int64 MoverUid = -1;
    int32 Slot = INDEX_NONE;
    bool bCurrentHandle = true;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Component;
    UPROPERTY(Transient) TObjectPtr<USoundWaveProcedural> Wave;
};

struct FRedFactionOwnedMoverEffect
{
    int64 MoverUid = -1;
    FRedFactionMoverEffect Effect;
};

// Separate owner is intentional: CharacterMovement adds its movement base's
// ACTOR tick as a prerequisite. The imported level's actor ticks PostPhysics.
// This actor owns geometry/motion; mission admission and effect delivery are
// separate contracts and must not infer readiness just from a source UID.
UCLASS(NotBlueprintable, Transient)
class UNREALRED_API ARedFactionMovingGeometryActor : public AActor
{
    GENERATED_BODY()
public:
    ARedFactionMovingGeometryActor();
    bool Initialize(const FRedFactionLevelGeometry& Level, bool bCreateCollision,
        ERedFactionGraphicsPipeline Pipeline, FString& OutError, bool bDeferStartupBinding = false,
        const TSharedPtr<const FRedFactionNativeMovingSolidBirthCohort>& NativeBirth = {},
        const TFunction<bool()>& IsCurrent = {});
    void ClearRuntime();
    FRedFactionMoverEffectConsumer OnEffect;
    FRedFactionMoverOccupancyQuery QueryOccupancy;
    bool IsLinkedPickupEnabled(int64 Uid) const;
    bool TryReadLinkedPickupEnabled(int64 Uid, bool& OutEnabled) const;
    bool PresentAudioEffect(int64 MoverUid, const FRedFactionMoverEffect& Effect, int64 ExpectedGeneration, FString& OutError);
    void BindLevelGeneration(int64 Generation);
    bool CompleteStartupBinding(int64 Generation, FString& OutError);
    bool AreChildrenBound() const { return bChildrenBound; }
    // Clutter and vehicles that a mover takes along, not only its own walls.
    bool CarriesObject(int64 Uid) const;
    bool ComposeRiderPose(int64 Uid, const FTransform& AuthoredPose, FTransform& OutPose) const;
    void CaptureMemory(struct FRedFactionLevelMemory& OutMemory) const;
    void RestoreMemory(const struct FRedFactionLevelMemory& Memory);
    void SetImportedWorldPaused(bool bPaused);
    bool StopMover(int64 Uid, int64 ExpectedGeneration);
    bool ReverseMoverForEvent(int64 Uid, bool bReverseForwardDirection, int64 ExpectedGeneration);
    bool SetMoverPausedForEvent(int64 Uid, bool bPaused, int64 ExpectedGeneration);
    bool ModifyMoverTravelTimesForEvent(int64 Uid, bool bIncrease, float Percent, int64 ExpectedGeneration);
    bool ActivateMover(int64 Uid, int64 TriggerUid, int64 ExpectedGeneration);
    void AdvanceMotion(float DeltaSeconds);
    bool TakePendingEffects(int64 ExpectedGeneration, TArray<FRedFactionOwnedMoverEffect>& OutEffects);
    bool RefreshMaterials(ERedFactionGraphicsPipeline Pipeline, FString& OutError);
    // Original's compatibility lights are meant for objects without baked light.
    // Doors and lifts carry theirs, like the level's walls.
    static bool IsShieldedFromCompatibilityLights(
        const TArray<FRedFactionMeshSection>& Sections, ERedFactionGraphicsPipeline Pipeline);
    UProceduralMeshComponent* FindSolid(int64 Uid) const;
    void GatherOriginalShadowReceivers(TArray<FRedFactionShadowReceiverView>& OutReceivers) const;
    bool IsVisibilitySegmentObstructed(const FVector& Start, const FVector& End) const;
    bool QueryNativePickupSegmentObstruction(const FVector& Start, const FVector& End,
        int64 ExpectedGeneration, bool& OutObstructed, FString& OutError) const;
    void SetSolidMissionInactive(int64 Uid, bool bInactive);
    const FRedFactionMoverRuntime* FindMover(int64 Uid) const;
    FVector GetMoverSoundPosition(const FRedFactionMoverRuntime& Mover) const;
    int32 GetSolidCount() const { return Solids.Num(); }
    int32 GetMoverCount() const { return Movers.Num(); }
    int64 GetLevelGeneration() const { return LevelGeneration; }
    double GetMotionTimeSeconds() const { return MotionTimeSeconds; }
    // Context is supplied from the level's decoded trigger occupancy owner.
    // No solid sweep is substituted for RF's endpoint/closing trigger gates.
    bool SetTriggerOccupancy(int64 TriggerUid, bool bEndpointOccupied, bool bClosingOccupied, int64 ExpectedGeneration);

    //4D0220 publicmask3 over current type9 solids, raw level RF coordinates.
    bool QueryNativeMode12CoverRF(const FVector3f& RawStart, const FVector3f& RawEnd,
        int64 ExpectedGeneration, bool& OutObstructed, FString& OutError, uint32 Mask = 17) const;
    bool QueryNativeAISightSegmentObstructionRF(const FVector3f& RawStart,
        const FVector3f& RawEnd, int64 ExpectedGeneration,
        bool& OutObstructed, FString& OutError) const;
    bool CaptureNativeShapeSweepFramesRF(int64 ExpectedGeneration,
        TArray<FRedFactionNativeGeometryMoverSweepFrame>& OutFrames, FString& OutError) const;
    bool CaptureNativeWorldContactFramesRF(int64 ExpectedGeneration,
        TArray<FRedFactionNativeGeometryWorldContactMover>& OutFrames, FString& OutError) const;
    uint64 GetNativeQueryRevision() const { return RuntimeRevision; }


protected:
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;


private:
    bool IsNativeBirthCurrent(FString& OutError) const;
    enum class ESegmentQuery : uint8 { Pickup, Sight, Cover };
    bool QueryNativeSegmentObstructionRF(const FVector3f& RawStart,
        const FVector3f& RawEnd, int64 ExpectedGeneration, ESegmentQuery Query,
        bool& OutObstructed, FString& OutError, uint32 Mask = 17) const;
    bool ApplyPoses(float DeltaSeconds, FString& OutError);
    void AppendEffects(int64 Uid, const TArray<FRedFactionMoverEffect>& Effects);
    void ZeroVelocities();
    void DispatchPendingEffects();
    bool StartSound(int64 MoverUid, int32 Slot, FString& OutError);
    void StopMovementVoice(int64 MoverUid);
    void PruneFinishedVoices();
    void UpdateMovementVoice(int64 MoverUid);
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionMoverAudioDeliveryTest;
#endif
    UPROPERTY(Transient) TArray<FRedFactionMoverAudioVoice> AudioVoices;
    float SoundMinimumDistance = 5.0f;
    UPROPERTY(Transient) TArray<FRedFactionMovingSolidRuntime> Solids;
    TArray<FRedFactionMoverRuntime> Movers;
    TMap<int64, int32> MoverIndexByUid;
    TMap<int64, int32> SolidIndexByUid;
    TMap<int64, TPair<bool, bool>> TriggerOccupancy;
    TArray<FRedFactionOwnedMoverEffect> PendingEffects;
    TMap<int64, bool> PickupEnabledByUid;
    uint64 RuntimeRevision = 0;
    uint64 InitializationSequence = 0;
    TSharedPtr<const FRedFactionNativeMovingSolidBirthCohort> NativeBirthCohort;
    bool bNativeBirthRequired = false;
    bool bDispatchingEffects = false;
    int64 LevelGeneration = 0;
    double MotionTimeSeconds = 0;
    bool bImportedWorldPaused = false;
    bool bChildrenBound = true;
};
