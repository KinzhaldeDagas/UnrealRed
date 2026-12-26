#pragma once

#include "AIController.h"
#include "CoreMinimal.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionTypes.h"
#include "RedFactionAdvancedCombatAI.h"
#include "RedFactionAIPipeline.h"
#include "RedFactionAIController.generated.h"

class UAIPerceptionComponent;
class UAISenseConfig_Damage;
class UAISenseConfig_Hearing;
class UAISenseConfig_Sight;
struct FCollisionQueryParams;
class ARedFactionWeaponPickupActor;
class ARedFactionWeaponProjectileActor;
class ARedFactionBrowserCharacter;

UCLASS()
class UNREALRED_API URedFactionAIPerceptionComponent : public UAIPerceptionComponent
{
    GENERATED_BODY()

public:
    void ResetRuntimePerception(bool bRenewListener = true);
    virtual void OnUnregister() override;

protected:
    virtual bool ConditionallyStoreSuccessfulStimulus(
        FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus) override;
};

UCLASS()
class UNREALRED_API ARedFactionAIController : public AAIController
{
    GENERATED_BODY()

public:
    explicit ARedFactionAIController(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

    void SetAIPipeline(ERedFactionAIPipeline NewPipeline);
    APawn* ResolveUnrealCombatTarget(
        float MaximumDistanceCentimeters,
        const APawn* CurrentTarget = nullptr);
    bool HasUnrealLineOfSightTo(const AActor* Target) const;
    bool IsEligibleUnrealCombatTarget(const APawn* Target) const;
    bool HasLocalMultiplayerReactionElapsed(const APawn* Target) const;
    // Preserve selected identity after destruction, without resolving a dead actor.
    // Called after the controlled character clears its selected invalid target.
    void RetireUnrealCombatTargetMoves(TWeakObjectPtr<const APawn> Target);
    bool GetUnrealSightObservation(const APawn* Target,
        FVector& OutLocation, FVector& OutVelocity, float& OutAgeSeconds) const;
    bool GetUnrealLastKnownTargetLocation(
        const APawn* Target,
        FVector& OutLocation,
        float& OutAgeSeconds) const;
    bool FindUnrealTacticalLocation(
        const FVector& ThreatLocation,
        const AActor* ThreatActor,
        const FRedFactionAltAICombatDecision& Decision,
        FVector& OutLocation,
        float InvestigationReachRadius = 0.0f) const;
    // Investigate only a current sensory memory, never an unseen actor goal.
    bool UpdateUnrealInvestigation(const APawn* Target, float AcceptanceRadius);
    void ClearUnrealInvestigation();
    // Tell squad mates in the same room about a target this character has seen.
    // Returns how many were told. Does nothing until a new sighting is due.
    int32 UpdateUnrealSquadAlert(const APawn* Target);
    // Told where the target is, as if heard.
    bool ReceiveSecurityCameraAlert(APawn* Target);
    // Leave the blast of a live timed explosive this character has noticed.
    // True while evasion owns movement, including waiting in safety.
    bool UpdateUnrealEvasion();
    void ClearUnrealEvasion();
    bool GetUnrealEvasionLookPoint(FVector& OutLookPoint) const;
    bool GetUnrealEvasionDestination(FVector& OutDestination) const;
    // Path grid (RedFactionAIPathGrid.cpp). All of these fail until the grid
    // of the level is ready; the callers then use their own simpler choice.
    // A place to walk to that this character has not been to lately. Without a
    // home radius the whole level counts.
    bool ChooseUnrealPatrolPoint(const FVector& Home, float HomeRadius, FVector& OutDestination);
    float GetUnrealPatrolLength() const { return PatrolLength; }
    // From a crate or ledge back to the walkable area. False when already on it.
    bool GetUnrealReturnDirection(FVector& OutDirection) const;
    // In flight from a jump pad: picks a place to land on, rather one it has
    // not been to, and steers there. True while such a flight lasts.
    bool SteerUnrealFlight();
    // A step to either side while shooting, on walkable ground and with the
    // target still in view. False where there is no room.
    bool GetUnrealSidestep(const FVector& ThreatLocation, const AActor* ThreatActor, FVector& OutDirection);
    // Walk around, out of the target's view where possible, to its side.
    bool StartUnrealFlank(const FVector& ThreatLocation, const APawn* Target,
        const FRedFactionAltAICombatDecision& Decision);
    // True while the flank owns movement.
    bool UpdateUnrealFlank();
    void ClearUnrealFlank();
    bool IsUnrealFlanking() const { return Flank.bActive; }
    bool GetUnrealFlankLookPoint(FVector& OutLookPoint) const;
    // For the debug view: where the path grid is leading this character.
    bool GetUnrealPathGridRoute(TArray<FVector>& OutPoints) const;
    // After an investigation reaches its observation without finding the target,
    // look around and check nearby hidden places. Uses remembered evidence only.
    // Pass no target to continue a search after combat memory has expired.
    bool UpdateUnrealSearch(const APawn* RememberedTarget);
    void ClearUnrealSearch();
    bool GetUnrealSearchDestination(FVector& OutDestination) const;
    bool GetUnrealSearchLookPoint(FVector& OutLookPoint) const;
    // True also means a synchronous observer owns newer movement; callers must
    // inspect GetUnrealCoverMoveState before publishing a cover destination.
    bool RequestUnrealCoverMove(const FVector& Destination, float AcceptanceRadius);
    bool GetUnrealCoverMoveState(FVector& OutDestination, bool& OutArrived) const;
    void ClearUnrealCoverMove();
    bool IsUnrealCoverAtCurrentLocation(const FVector& ThreatLocation, const AActor* ThreatActor) const;
    bool UpdateUnrealWeaponScavenging();
    void ClearUnrealWeaponScavenging();
    bool IsUnrealScavengingRouteActive() const;
    bool GetUnrealScavengingLookPoint(FVector& OutLookPoint) const;
    // Badly hurt match bots may break off a fight. True while running away.
    bool UpdateUnrealRetreat();
    // Runs to a distant place the enemy cannot see. The flank route code moves it.
    bool StartUnrealRetreat();

    ERedFactionAIPipeline GetAIPipeline() const
    {
        return AIPipeline;
    }

    const UAIPerceptionComponent* GetRedFactionPerceptionComponent() const
    {
        return AIPerceptionComponent;
    }

    const UAISenseConfig_Hearing* GetRedFactionHearingConfig() const
    {
        return HearingConfig;
    }

    const UAISenseConfig_Damage* GetRedFactionDamageConfig() const
    {
        return DamageConfig;
    }

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void OnPossess(APawn* InPawn) override;
    virtual void OnUnPossess() override;
    virtual void OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result) override;

private:
    friend class FRedFactionAIControllerPerceptionLifecycleTest;
    friend class FRedFactionAIInvestigationOwnershipRuntimeTest;
    friend class FRedFactionAISearchRuntimeTest;
    friend class FRedFactionPathGridRuntimeTest;
    friend class FRedFactionAISquadAlertRuntimeTest;
    friend class FRedFactionAIEvasionRuntimeTest;
    friend class FRedFactionAltAIReloadCoverRuntimeTest;
    friend class FRedFactionAICoverArrivalRuntimeTest;
    friend class FRedFactionAIControllerObservationTest;
    friend class FRedFactionAIControllerTacticalRuntimeTest;
    friend class FRedFactionAIWeaponScavengingRuntimeTest;
    friend class FRedFactionAISupplyRunTest;
    friend class FRedFactionAIMapItemRuntimeTest;
    friend class FRedFactionAIRouteObstacleRuntimeTest;
    friend class FRedFactionAIWeaponScavengingFairnessRuntimeTest;
    friend class FRedFactionAIWeaponScavengingOwnershipRuntimeTest;
    friend class FRedFactionAIWeaponScavengingContactRuntimeTest;
    friend class FRedFactionAISightSnapshotRuntimeTest;
    friend class FRedFactionAltAITargetRetirementRuntimeTest;
    friend class FRedFactionAltAITargetRetirementMovementRuntimeTest;
    friend class FRedFactionAltAIDestroyedTargetRuntimeTest;
    friend class FRedFactionLocalMultiplayerAIBehaviorTest;
    friend class FRedFactionLocalMultiplayerBotSkillFireTest;
    friend class FRedFactionLocalMultiplayerRelationsRuntimeTest;
    struct FThreatMemory
    {
        double FirstSensedTimeSeconds = -1.0;
        FVector LastKnownLocation = FVector::ZeroVector;
        FVector LastVisibleLocation = FVector::ZeroVector;
        FVector LastVisibleVelocity = FVector::ZeroVector;
        double LastSensedTimeSeconds = -1.0;
        double LastVisibleTimeSeconds = -1.0;
        double LastDamageTimeSeconds = -1.0;
        double SquadAlertTimeSeconds = -1.0;
        float AccumulatedDamage = 0.0f;
        float LastKnownHealthFraction = 1.0f;
        bool bCurrentlyVisible = false;
    };

    static constexpr double UnrealSearchLookSeconds = 1.2;
    static constexpr double UnrealSquadAlertDelaySeconds = 0.5;
    struct FUnrealSearch
    {
        TWeakObjectPtr<APawn> Pawn;
        TWeakObjectPtr<const APawn> Target;
        FVector Observation = FVector::ZeroVector;
        FVector Heading = FVector::ForwardVector;
        FVector Destination = FVector::ZeroVector;
        TArray<FVector, TInlineAllocator<6>> Searched;
        FAIRequestID MoveId;
        double ObservationTime = -1.0;
        double Deadline = 0.0;
        double NextStepTime = 0.0;
        int32 PointsVisited = 0;
        bool bActive = false;
    };
    struct FKnownExplosive
    {
        TWeakObjectPtr<const ARedFactionWeaponProjectileActor> Explosive;
        double ReactTime = 0.0;
        double IgnoreTime = 0.0;
    };
    struct FKnownBlast
    {
        FVector Origin = FVector::ZeroVector;
        float Radius = 0.0f;
    };
    struct FUnrealEvasion
    {
        FVector Destination = FVector::ZeroVector;
        FVector BlastOrigin = FVector::ZeroVector;
        FAIRequestID MoveId;
        double NextQueryTime = 0.0;
        bool bActive = false;
    };
    struct FUnrealFlank
    {
        TWeakObjectPtr<const APawn> Target;
        FVector ThreatLocation = FVector::ZeroVector;
        TArray<FVector> Points;
        FAIRequestID MoveId;
        double Deadline = 0.0;
        int32 Next = 0;
        bool bActive = false;
        bool bRetreat = false;
    };
    double RetreatUntil = 0.0;
    double NextRetreatDecisionTime = 0.0;
    double NextRetreatRouteTime = 0.0;
    FVector RetreatThreat = FVector::ZeroVector;
    double NextSupplyScanTime = 0.0;
    bool bScavengingSupplyRun = false;
    void EndUnrealFlank();
    bool MoveUnrealFlank();
    // Hidden places close by, nearest walk first.
    void FindUnrealGridCover(const FVector& ThreatLocation, const AActor* ThreatActor,
        const FCollisionQueryParams& Query, TArray<FVector>& OutPlaces) const;
    void ObserveUnrealExplosives();
    // Distance outside the nearest unshielded blast. Negative means in danger.
    float GetUnrealBlastClearance(const FVector& BodyLocation,
        TConstArrayView<FKnownBlast> Blasts, const FCollisionQueryParams& Query) const;
    bool FindUnrealEvasionPoint(TConstArrayView<FKnownBlast> Blasts,
        const FCollisionQueryParams& Query, FVector& OutDestination) const;
    void EndUnrealSearch();
    bool FindUnrealSearchPoint(FVector& OutDestination) const;

    UFUNCTION()
    void HandleTargetPerceptionUpdated(AActor* Actor, FAIStimulus Stimulus);

    void RecordThreatStimulus(
        APawn* SourcePawn,
        const FVector& Location,
        bool bVisible,
        float DamageAmount,
        float ObservationAgeSeconds = 0.0f);
    void PruneThreatMemory(double NowSeconds, float MemorySeconds);
    bool IsUnrealInvestigationPawnAvailable(const APawn* ExpectedPawn) const;
    bool IsUnrealTacticalCover(const FVector& CandidateFeet,
        const FVector& ObservedThreatEye, const AActor* ThreatActor,
        const FCollisionQueryParams* SharedQuery = nullptr) const;
    bool CanObserveScavengingPickup(const ARedFactionWeaponPickupActor* Pickup) const;

    UPROPERTY(VisibleAnywhere, Category="Red Faction|AI")
    TObjectPtr<URedFactionAIPerceptionComponent> AIPerceptionComponent;

    UPROPERTY()
    TObjectPtr<UAISenseConfig_Sight> SightConfig;

    UPROPERTY()
    TObjectPtr<UAISenseConfig_Hearing> HearingConfig;

    UPROPERTY()
    TObjectPtr<UAISenseConfig_Damage> DamageConfig;

    ERedFactionAIPipeline AIPipeline = ERedFactionAIPipeline::Original;
    TMap<TWeakObjectPtr<APawn>, FThreatMemory> ThreatMemoryByPawn;
    TWeakObjectPtr<const APawn> InvestigationTarget;
    TWeakObjectPtr<APawn> InvestigationPawn;
    FVector InvestigationObservation = FVector::ZeroVector;
    FVector InvestigationDestination = FVector::ZeroVector;
    FAIRequestID InvestigationMoveId;
    uint64 InvestigationStateRevision = 0;
    double NextInvestigationQueryTime = 0.0;
    float InvestigationAcceptanceRadius = 0.0f;
    bool bInvestigationArrived = false;
    bool bInvestigationUnreachable = false;
    FUnrealSearch Search;
    FUnrealEvasion Evasion;
    FUnrealFlank Flank;
    double NextFlankTime = 0.0;
    TMap<FIntVector, double> PatrolVisits; // Path grid keys.
    FVector FlightLanding = FVector::ZeroVector;
    double SidestepUntil = 0.0;
    int32 SidestepSide = 0;
    bool bFlying = false;
    FVector PatrolDestination = FVector::ZeroVector;
    double PatrolTime = -1000.0;
    float PatrolLength = 0.0f;
    TArray<FKnownExplosive> KnownExplosives;
    double NextExplosiveScanTime = 0.0;
    TWeakObjectPtr<APawn> CoverMovePawn;
    FVector CoverMoveDestination = FVector::ZeroVector;
    FAIRequestID CoverMoveId;
    uint64 CoverMoveRevision = 0;
    float CoverMoveAcceptanceRadius = 0.0f;
    bool bCoverMoveArrived = false;
    bool bUnrealMovementRequestsBlocked = false;
    // EndPlay can occur inside a reset's abort callback. Its retirement must
    // survive the temporary reset guard restoring its previous value.
    bool bUnrealMovementRuntimeEndedPlay = false;
    bool AreUnrealMovementRequestsBlocked() const
    {
        return bUnrealMovementRequestsBlocked || bUnrealMovementRuntimeEndedPlay;
    }
    TWeakObjectPtr<ARedFactionWeaponPickupActor> ScavengingPickup;
    TWeakObjectPtr<ARedFactionBrowserCharacter> ScavengingClaimant;
    FVector ScavengingObservedLocation = FVector::ZeroVector;
    FVector ScavengingProgressLocation = FVector::ZeroVector;
    FAIRequestID ScavengingMoveId;
    uint32 ScavengingLeaseGeneration = 0;
    double NextScavengingObservationTime = 0.0;
    double ScavengingLastSeenTime = 0.0;
    double NextScavengingValueTime = 0.0;
    double ScavengingDeadline = 0.0;
    double ScavengingLastProgressTime = 0.0;
    bool bScavengingArrived = false;
    uint64 ScavengingStateRevision = 0;
    // Scheduling only: no cached pickup eligibility, source or path authority.
    uint32 ScavengingScanCursor = 0;
    TMap<TWeakObjectPtr<ARedFactionWeaponPickupActor>, double> FailedMapItems;
    int32 ScavengingLastObservationChecks = 0;
    int32 ScavengingLastRouteAttempts = 0;
};
