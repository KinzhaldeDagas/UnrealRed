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
    ARedFactionAIController();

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
    // True also means a synchronous observer owns newer movement; callers must
    // inspect GetUnrealCoverMoveState before publishing a cover destination.
    bool RequestUnrealCoverMove(const FVector& Destination, float AcceptanceRadius);
    bool GetUnrealCoverMoveState(FVector& OutDestination, bool& OutArrived) const;
    void ClearUnrealCoverMove();
    bool IsUnrealCoverAtCurrentLocation(const FVector& ThreatLocation, const AActor* ThreatActor) const;
    bool UpdateUnrealWeaponScavenging();
    void ClearUnrealWeaponScavenging();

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
    friend class FRedFactionAltAIReloadCoverRuntimeTest;
    friend class FRedFactionAICoverArrivalRuntimeTest;
    friend class FRedFactionAIControllerObservationTest;
    friend class FRedFactionAIControllerTacticalRuntimeTest;
    friend class FRedFactionAIWeaponScavengingRuntimeTest;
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
        float AccumulatedDamage = 0.0f;
        float LastKnownHealthFraction = 1.0f;
        bool bCurrentlyVisible = false;
    };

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
    double ScavengingDeadline = 0.0;
    double ScavengingLastProgressTime = 0.0;
    bool bScavengingArrived = false;
    uint64 ScavengingStateRevision = 0;
    // Scheduling only: no cached pickup eligibility, source or path authority.
    uint32 ScavengingScanCursor = 0;
    int32 ScavengingLastObservationChecks = 0;
    int32 ScavengingLastRouteAttempts = 0;
};
