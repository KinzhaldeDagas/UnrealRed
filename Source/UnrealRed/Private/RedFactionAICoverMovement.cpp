#include "RedFactionAIController.h"

#include "Navigation/PathFollowingComponent.h"
#include "RedFactionBrowserCharacter.h"

namespace
{
    bool IsLiveCoverPawn(const ARedFactionAIController* Controller, const APawn* Pawn)
    {
        const auto* Character = Cast<ARedFactionBrowserCharacter>(Pawn);
        return Controller && Controller->HasAuthority() && !Controller->IsActorBeingDestroyed() &&
            Controller->GetAIPipeline() == ERedFactionAIPipeline::Unreal &&
            IsValid(Character) && Controller->GetPawn() == Character &&
            Character->IsAltAICombatMovementAvailable();
    }
}

void ARedFactionAIController::ClearUnrealCoverMove()
{
    ++CoverMoveRevision;
    const FAIRequestID OwnedRequest = CoverMoveId;
    CoverMoveId = FAIRequestID::InvalidRequest;
    CoverMovePawn.Reset();
    CoverMoveDestination = FVector::ZeroVector;
    CoverMoveAcceptanceRadius = 0.0f;
    bCoverMoveArrived = false;
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

bool ARedFactionAIController::GetUnrealCoverMoveState(FVector& OutDestination, bool& OutArrived) const
{
    OutDestination = FVector::ZeroVector;
    OutArrived = false;
    if (AreUnrealMovementRequestsBlocked() || !IsLiveCoverPawn(this, CoverMovePawn.Get()) ||
        CoverMoveDestination.ContainsNaN() || !FAISystem::IsValidLocation(CoverMoveDestination))
    {
        return false;
    }
    const UPathFollowingComponent* Following = GetPathFollowingComponent();
    if (!Following) { return false; }
    if (CoverMoveId.IsValid() && GetCurrentMoveRequestID() == CoverMoveId &&
        GetMoveStatus() != EPathFollowingStatus::Idle)
    {
        OutDestination = CoverMoveDestination;
        return true;
    }
    // Arrival requires our own successful completion, no replacement request,
    // and the exact reach mode used to submit this location (including height).
    if (bCoverMoveArrived && !GetCurrentMoveRequestID().IsValid() &&
        Following->HasReached(CoverMoveDestination, EPathFollowingReachMode::ExactLocation,
            CoverMoveAcceptanceRadius))
    {
        OutDestination = CoverMoveDestination;
        OutArrived = true;
        return true;
    }
    return false;
}

bool ARedFactionAIController::RequestUnrealCoverMove(const FVector& Destination, const float AcceptanceRadius)
{
    APawn* Body = GetPawn();
    if (AreUnrealMovementRequestsBlocked() || !IsLiveCoverPawn(this, Body) ||
        Destination.ContainsNaN() || !FAISystem::IsValidLocation(Destination) ||
        !FMath::IsFinite(AcceptanceRadius) || AcceptanceRadius < 0.0f)
    {
        return false;
    }
    const auto HasNewerMovement = [this, Body]()
    {
        FVector OwnedDestination;
        bool bArrived = false;
        return !AreUnrealMovementRequestsBlocked() && IsLiveCoverPawn(this, Body) &&
            (GetUnrealCoverMoveState(OwnedDestination, bArrived) || GetCurrentMoveRequestID().IsValid());
    };
    const FAIRequestID PreviousRequest = GetCurrentMoveRequestID();
    const uint64 ExpectedRevision = CoverMoveRevision + 1;
    ClearUnrealCoverMove();
    if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
    ClearUnrealWeaponScavenging();
    if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
    ClearUnrealInvestigation();
    if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
    ClearUnrealSearch();
    if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
    if (!IsLiveCoverPawn(this, Body) || AreUnrealMovementRequestsBlocked()) { return false; }
    if (GetCurrentMoveRequestID().IsValid())
    {
        // Only the request present before this decision may be replaced. A
        // cleanup callback may already have submitted a different decision.
        if (GetCurrentMoveRequestID() != PreviousRequest) { return HasNewerMovement(); }
        StopMovement();
        if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
        if (GetCurrentMoveRequestID().IsValid()) { return HasNewerMovement(); }
    }
    if (!IsLiveCoverPawn(this, Body) || AreUnrealMovementRequestsBlocked()) { return false; }

    FAIMoveRequest Request;
    Request.SetGoalLocation(Destination);
    Request.SetAcceptanceRadius(AcceptanceRadius);
    Request.SetReachTestIncludesAgentRadius(false);
    Request.SetReachTestIncludesGoalRadius(false);
    Request.SetUsePathfinding(true);
    Request.SetProjectGoalLocation(false); // tactical preflight already projected it
    Request.SetAllowPartialPath(false);
    Request.SetCanStrafe(true);
    Request.SetNavigationFilter(GetDefaultNavigationFilterClass());
    const FPathFollowingRequestResult Result = MoveTo(Request);
    if (CoverMoveRevision != ExpectedRevision) { return HasNewerMovement(); }
    if (!IsLiveCoverPawn(this, Body) || AreUnrealMovementRequestsBlocked())
    {
        if (Result.MoveId.IsValid() && GetCurrentMoveRequestID() == Result.MoveId) { StopMovement(); }
        return HasNewerMovement();
    }
    if (Result.Code == EPathFollowingRequestResult::Failed ||
        (Result.Code == EPathFollowingRequestResult::RequestSuccessful &&
            GetCurrentMoveRequestID() != Result.MoveId))
    {
        return HasNewerMovement();
    }
    CoverMovePawn = Body;
    CoverMoveDestination = Destination;
    CoverMoveAcceptanceRadius = AcceptanceRadius;
    CoverMoveId = Result.Code == EPathFollowingRequestResult::RequestSuccessful
        ? Result.MoveId : FAIRequestID::InvalidRequest;
    bCoverMoveArrived = Result.Code == EPathFollowingRequestResult::AlreadyAtGoal;
    return HasNewerMovement();
}

bool ARedFactionAIController::IsUnrealCoverAtCurrentLocation(
    const FVector& ThreatLocation, const AActor* ThreatActor) const
{
    return IsLiveCoverPawn(this, GetPawn()) &&
        IsUnrealTacticalCover(GetPawn()->GetNavAgentLocation(), ThreatLocation, ThreatActor);
}
