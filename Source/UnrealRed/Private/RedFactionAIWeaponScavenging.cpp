#include "RedFactionAIController.h"

#include "Components/SphereComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionWeaponPickupActor.h"

namespace
{
    constexpr float ScavengingRadius = 1600.0f;
    constexpr float ScavengingObservationInterval = 0.75f;
    constexpr float ScavengingMemorySeconds = 3.0f;
    constexpr float ScavengingMaximumPath = 3000.0f;
}

bool ARedFactionAIController::CanObserveScavengingPickup(
    const ARedFactionWeaponPickupActor* Pickup) const
{
    const APawn* Body = GetPawn();
    if (!Body || !IsValid(Pickup) || !GetWorld() || Pickup->GetWorld() != GetWorld() ||
        !Pickup->IsDynamicDroppedPickup() || !Pickup->IsPickupActive() || Pickup->IsPickupPaused())
    {
        return false;
    }
    FVector Eye;
    FRotator EyeRotation;
    Body->GetActorEyesViewPoint(Eye, EyeRotation);
    const FVector Offset = Pickup->GetActorLocation() - Eye;
    if (Offset.ContainsNaN() || !FAISystem::IsValidLocation(Pickup->GetActorLocation()) ||
        Offset.SizeSquared() > FMath::Square(ScavengingRadius))
    {
        return false;
    }
    const float HalfAngle = FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal)
        .PeripheralVisionHalfAngleDegrees;
    if (!Offset.IsNearlyZero() && FVector::DotProduct(EyeRotation.Vector(), Offset.GetSafeNormal()) <
        FMath::Cos(FMath::DegreesToRadians(HalfAngle)))
    {
        return false;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAIWeaponObservation), true, Body);
    Query.AddIgnoredActor(Pickup);
    return !GetWorld()->LineTraceTestByChannel(Eye, Pickup->GetActorLocation(), ECC_Visibility, Query);
}

void ARedFactionAIController::ClearUnrealWeaponScavenging()
{
    ++ScavengingStateRevision;
    const FAIRequestID OwnedRequest = ScavengingMoveId;
    // Clear ownership before stopping movement: AbortMove synchronously calls
    // OnMoveCompleted, whose observers may already submit a replacement route.
    ScavengingMoveId = FAIRequestID::InvalidRequest;
    if (ARedFactionWeaponPickupActor* Pickup = ScavengingPickup.Get())
    {
        Pickup->ReleaseAltAIReservation(ScavengingClaimant.Get(), ScavengingLeaseGeneration);
    }
    ScavengingPickup.Reset();
    ScavengingClaimant.Reset();
    ScavengingLeaseGeneration = 0;
    bScavengingArrived = false;
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

bool ARedFactionAIController::UpdateUnrealWeaponScavenging()
{
    ++ScavengingStateRevision;
    ScavengingLastObservationChecks = 0;
    ScavengingLastRouteAttempts = 0;
    ARedFactionBrowserCharacter* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    UWorld* World = GetWorld();
    const auto HasNewerLiveDecision = [this, Body]()
    {
        if (AreUnrealMovementRequestsBlocked() || AIPipeline != ERedFactionAIPipeline::Unreal || !HasAuthority() || IsActorBeingDestroyed() ||
            !IsValid(Body) || GetPawn() != Body || !Body->IsAltAICombatMovementAvailable())
        {
            return false;
        }
        if (ScavengingPickup.IsValid() && ScavengingClaimant.Get() == Body &&
            ScavengingPickup->IsReservedByAltAI(Body, ScavengingLeaseGeneration) &&
            (bScavengingArrived || (ScavengingMoveId.IsValid() && GetCurrentMoveRequestID() == ScavengingMoveId)))
        {
            return true;
        }
        FVector OwnedCoverDestination;
        bool bCoverArrived = false;
        if (GetUnrealCoverMoveState(OwnedCoverDestination, bCoverArrived)) { return true; }
        FVector InvestigationLocation;
        float InvestigationAge = 0;
        if (bInvestigationArrived && !GetCurrentMoveRequestID().IsValid() &&
            GetUnrealLastKnownTargetLocation(InvestigationTarget.Get(), InvestigationLocation, InvestigationAge))
        {
            return true;
        }
        // A synchronous observer may hand movement to another live decision.
        // Report that tick as handled so the character's roaming fallback does
        // not immediately replace it. Idle/retired owners do not retain control.
        return GetCurrentMoveRequestID().IsValid() && GetMoveStatus() != EPathFollowingStatus::Idle;
    };
    if (AreUnrealMovementRequestsBlocked() || AIPipeline != ERedFactionAIPipeline::Unreal || !HasAuthority() || IsActorBeingDestroyed() || !World ||
        !Body || !Body->IsEligibleForAltAIWeaponRecovery())
    {
        ClearUnrealWeaponScavenging();
        return HasNewerLiveDecision();
    }
    const double Now = World->GetTimeSeconds();
    if (ScavengingPickup.IsValid())
    {
        ARedFactionWeaponPickupActor* Pickup = ScavengingPickup.Get();
        float Gain = 0.0f;
        if (ScavengingClaimant.Get() != Body || Now >= ScavengingDeadline ||
            Now - ScavengingLastSeenTime > ScavengingMemorySeconds ||
            !Pickup->IsReservedByAltAI(Body, ScavengingLeaseGeneration) ||
            !Pickup->GetActorLocation().Equals(ScavengingObservedLocation, 10.0f) ||
            !Pickup->TryEvaluateAltAIRecovery(Body, Gain) || !FMath::IsFinite(Gain) || Gain < 0.10f ||
            (!bScavengingArrived && (!ScavengingMoveId.IsValid() ||
                GetCurrentMoveRequestID() != ScavengingMoveId)))
        {
            ClearUnrealWeaponScavenging();
            return HasNewerLiveDecision();
        }
        if (Now >= NextScavengingObservationTime)
        {
            NextScavengingObservationTime = Now + ScavengingObservationInterval;
            ++ScavengingLastObservationChecks;
            if (CanObserveScavengingPickup(Pickup))
            {
                ScavengingLastSeenTime = Now;
                uint32 RenewedGeneration = 0;
                if (!Pickup->TryReserveForAltAI(Body, ScavengingMemorySeconds, RenewedGeneration) ||
                    RenewedGeneration != ScavengingLeaseGeneration)
                {
                    ClearUnrealWeaponScavenging();
                    return HasNewerLiveDecision();
                }
            }
        }
        if (FVector::DistSquared(Body->GetNavAgentLocation(), ScavengingProgressLocation) >= FMath::Square(40.0f))
        {
            ScavengingProgressLocation = Body->GetNavAgentLocation();
            ScavengingLastProgressTime = Now;
        }
        FString Error;
        if (Pickup->TryCollectByAltAI(Body, ScavengingLeaseGeneration, Error))
        {
            ClearUnrealWeaponScavenging();
            return true;
        }
        if (bScavengingArrived || Now - ScavengingLastProgressTime > 3.0)
        {
            ClearUnrealWeaponScavenging();
            return HasNewerLiveDecision();
        }
        return true;
    }
    // A destroyed pickup can leave a still-valid path; retire that owner before
    // considering another local observation.
    const uint64 ExpectedClearRevision = ScavengingStateRevision + 1;
    const FAIRequestID PreviousMove = GetCurrentMoveRequestID();
    ClearUnrealWeaponScavenging();
    if (ScavengingStateRevision != ExpectedClearRevision || GetPawn() != Body ||
        (GetCurrentMoveRequestID().IsValid() && GetCurrentMoveRequestID() != PreviousMove))
    {
        return HasNewerLiveDecision();
    }
    if (Now < NextScavengingObservationTime) { return false; }
    NextScavengingObservationTime = Now + ScavengingObservationInterval;

    struct FObservedPickup
    {
        ARedFactionWeaponPickupActor* Pickup = nullptr;
        float Gain = 0;
        FVector Destination = FVector::ZeroVector;
    };
    TArray<FOverlapResult> Overlaps;
    FCollisionObjectQueryParams Objects(ECC_WorldDynamic);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAIWeaponDiscovery), false, Body);
    World->OverlapMultiByObjectType(Overlaps, Body->GetActorLocation(), FQuat::Identity,
        Objects, FCollisionShape::MakeSphere(ScavengingRadius), Query);
    TArray<FObservedPickup> Nearby;
    TSet<ARedFactionWeaponPickupActor*> Seen;
    for (const FOverlapResult& Overlap : Overlaps)
    {
        ARedFactionWeaponPickupActor* Pickup = Cast<ARedFactionWeaponPickupActor>(Overlap.GetActor());
        if (!IsValid(Pickup) || !Pickup->IsDynamicDroppedPickup() || Seen.Contains(Pickup) ||
            Pickup->GetActorLocation().ContainsNaN()) { continue; }
        Seen.Add(Pickup);
        Nearby.Add({Pickup});
    }
    Nearby.Sort([](const FObservedPickup& A, const FObservedPickup& B)
    {
        return A.Pickup->GetUniqueID() < B.Pickup->GetUniqueID();
    });
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
    const FVector Feet = Body->GetNavAgentLocation();
    const ANavigationData* NavData = Navigation ? Navigation->GetNavDataForProps(Body->GetNavAgentPropertiesRef(), Feet) : nullptr;
    if (!NavData) { return false; }
    const FSharedConstNavQueryFilter Filter = UNavigationQueryFilter::GetQueryFilter(*NavData, this, GetDefaultNavigationFilterClass());
    // One circular cursor owns both budgets. Independent observation/path
    // windows can repeatedly skip the same candidates when their sizes alias.
    // A failed observation or route consumes its slot and advances this cursor;
    // the next scan resumes after the last candidate actually processed.
    int32 StartIndex = Nearby.IndexOfByPredicate([this](const FObservedPickup& Candidate)
    {
        return Candidate.Pickup->GetUniqueID() > ScavengingScanCursor;
    });
    if (StartIndex == INDEX_NONE) { StartIndex = 0; }
    TArray<FRedFactionAltAIScavengeCandidate> Candidates;
    for (int32 Offset = 0; Offset < Nearby.Num() &&
        ScavengingLastObservationChecks < 16 && ScavengingLastRouteAttempts < 4; ++Offset)
    {
        const int32 Index = (StartIndex + Offset) % Nearby.Num();
        FObservedPickup& Candidate = Nearby[Index];
        ScavengingScanCursor = Candidate.Pickup->GetUniqueID();
        ++ScavengingLastObservationChecks;
        // Every attempt uses a fresh eye observation before inventory or path
        // admission. The cursor never makes a remembered actor collectible.
        if (!CanObserveScavengingPickup(Candidate.Pickup) ||
            !Candidate.Pickup->TryEvaluateAltAIRecovery(Body, Candidate.Gain) ||
            !FMath::IsFinite(Candidate.Gain) || Candidate.Gain < 0.10f)
        {
            continue;
        }
        ++ScavengingLastRouteAttempts;
        FNavLocation Projected;
        if (!Navigation->ProjectPointToNavigation(Candidate.Pickup->GetActorLocation(), Projected,
            FVector(80, 80, 180), NavData, Filter)) { continue; }
        // A reached goal needs no route. Recast can return only one point
        // here, which UNavigationPath considers invalid despite no travel being
        // required. Final collection still requires real contact and visibility.
        const UPathFollowingComponent* Following = GetPathFollowingComponent();
        const bool bAlreadyReached = Following && Following->HasReached(
            Projected.Location, EPathFollowingReachMode::OverlapAgent, 0.0f);
        // Nav projection and the agent's reach radius can report arrival while
        // the actual drop remains beyond pickup contact, especially at an edge.
        // Do not let that zero-travel candidate repeatedly displace collectible
        // alternatives. A later fresh position/contact can admit it again.
        if (bAlreadyReached && !Candidate.Pickup->HasPhysicalAltAICollectionContact(Body)) { continue; }
        double PathLength = 0.0;
        if (!bAlreadyReached)
        {
            UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
                World, Feet, Projected.Location, this, GetDefaultNavigationFilterClass());
            if (!Path || !Path->IsValid() || Path->IsPartial()) { continue; }
            PathLength = Path->GetPathLength();
        }
        Candidate.Destination = Projected.Location;
        FRedFactionAltAIScavengeCandidate& Score = Candidates.AddDefaulted_GetRef();
        Score.StableIdentifier = Index;
        Score.UpgradeUtilityGain = Candidate.Gain;
        Score.PathLengthCentimeters = PathLength;
        Score.ObservationAgeSeconds = 0;
        Score.bEligible = true;
    }
    const int32 Selected = FRedFactionAltAIScavengeSelection::Select(
        Candidates, ScavengingMaximumPath, ScavengingMemorySeconds).StableIdentifier;
    if (!Nearby.IsValidIndex(Selected)) { return false; }
    FObservedPickup& Choice = Nearby[Selected];
    uint32 Generation = 0;
    if (!Choice.Pickup->TryReserveForAltAI(Body, ScavengingMemorySeconds, Generation)) { return false; }
    const TWeakObjectPtr<ARedFactionWeaponPickupActor> ReservedPickup = Choice.Pickup;
    const FVector ObservedLocation = Choice.Pickup->GetActorLocation();
    const FVector Destination = Choice.Destination;
    const uint64 AcquisitionRevision = ScavengingStateRevision;
    const auto HasCurrentAcquisition = [&]()
    {
        return !AreUnrealMovementRequestsBlocked() && ScavengingStateRevision == AcquisitionRevision && GetPawn() == Body &&
            !IsActorBeingDestroyed() && AIPipeline == ERedFactionAIPipeline::Unreal && IsValid(Body) &&
            ReservedPickup.IsValid() && ReservedPickup->IsReservedByAltAI(Body, Generation) &&
            ReservedPickup->GetActorLocation().Equals(ObservedLocation, 10.0f);
    };
    const auto ReleaseProvisionalLease = [&]()
    {
        // A nested acquisition by this same claimant can renew and adopt the
        // exact token. Its new request owns that lease; an outer stack frame
        // must not release it merely because its own acquisition was retired.
        const bool bAdoptedByNewerAcquisition = ScavengingStateRevision != AcquisitionRevision &&
            ScavengingPickup == ReservedPickup && ScavengingClaimant.Get() == Body &&
            ScavengingLeaseGeneration == Generation && ReservedPickup.IsValid() &&
            ReservedPickup->IsReservedByAltAI(Body, Generation) &&
            (bScavengingArrived || (ScavengingMoveId.IsValid() && GetCurrentMoveRequestID() == ScavengingMoveId));
        if (!bAdoptedByNewerAcquisition && ReservedPickup.IsValid())
        {
            ReservedPickup->ReleaseAltAIReservation(Body, Generation);
        }
    };
    const auto ClearOtherDecision = [&](const auto& ClearDecision)
    {
        const FAIRequestID BeforeClear = GetCurrentMoveRequestID();
        ClearDecision();
        return HasCurrentAcquisition() &&
            (!GetCurrentMoveRequestID().IsValid() || GetCurrentMoveRequestID() == BeforeClear);
    };
    if (!ClearOtherDecision([this]() { ClearUnrealInvestigation(); }) ||
        !ClearOtherDecision([this]() { ClearUnrealCoverMove(); }))
    {
        ReleaseProvisionalLease();
        return HasNewerLiveDecision();
    }
    if (GetCurrentMoveRequestID().IsValid())
    {
        // MoveToLocation itself aborts before submitting and cannot let its
        // caller inspect intervening completion observers. Do that boundary
        // explicitly, then use MoveTo's captured result ID below.
        StopMovement();
        if (!HasCurrentAcquisition() || GetCurrentMoveRequestID().IsValid())
        {
            ReleaseProvisionalLease();
            return HasNewerLiveDecision();
        }
    }
    if (!HasCurrentAcquisition())
    {
        ReleaseProvisionalLease();
        return HasNewerLiveDecision();
    }
    ScavengingPickup = ReservedPickup;
    ScavengingClaimant = Body;
    ScavengingLeaseGeneration = Generation;
    ScavengingObservedLocation = ObservedLocation;
    ScavengingProgressLocation = Feet;
    ScavengingLastProgressTime = ScavengingLastSeenTime = Now;
    ScavengingDeadline = Now + 12.0;
    // Location ownership prevents an unseen relocation from silently steering AI.
    FAIMoveRequest MoveRequest(Destination);
    MoveRequest.SetAcceptanceRadius(0.0f);
    MoveRequest.SetReachTestIncludesAgentRadius(true);
    MoveRequest.SetUsePathfinding(true);
    MoveRequest.SetProjectGoalLocation(false);
    MoveRequest.SetCanStrafe(false);
    MoveRequest.SetNavigationFilter(GetDefaultNavigationFilterClass());
    MoveRequest.SetAllowPartialPath(false);
    const FPathFollowingRequestResult Result = MoveTo(MoveRequest);
    const bool bRequestStillCurrent = Result.Code == EPathFollowingRequestResult::RequestSuccessful
        ? GetCurrentMoveRequestID() == Result.MoveId
        : !GetCurrentMoveRequestID().IsValid();
    if (!HasCurrentAcquisition() || !bRequestStillCurrent)
    {
        if (ScavengingStateRevision == AcquisitionRevision)
        {
            // Only retire a move that this call actually submitted. A newer
            // callback-owned request is never inferred from mutable current ID.
            ScavengingMoveId = Result.Code == EPathFollowingRequestResult::RequestSuccessful
                ? Result.MoveId : FAIRequestID::InvalidRequest;
            ClearUnrealWeaponScavenging();
        }
        else if (Result.Code == EPathFollowingRequestResult::RequestSuccessful &&
            GetCurrentMoveRequestID() == Result.MoveId)
        {
            // Cancellation can occur before RequestMove returns its ID, when
            // Clear cannot yet know which newly submitted route to stop. Retire
            // only that returned request, without clearing newer decision state.
            GetPathFollowingComponent()->AbortMove(*this,
                FPathFollowingResultFlags::ForcedScript, Result.MoveId);
        }
        ReleaseProvisionalLease();
        return HasNewerLiveDecision();
    }
    ScavengingMoveId = Result.Code == EPathFollowingRequestResult::RequestSuccessful
        ? Result.MoveId : FAIRequestID::InvalidRequest;
    bScavengingArrived = Result.Code == EPathFollowingRequestResult::AlreadyAtGoal;
    if (Result.Code == EPathFollowingRequestResult::Failed)
    {
        ClearUnrealWeaponScavenging();
        return HasNewerLiveDecision();
    }
    return true;
}
