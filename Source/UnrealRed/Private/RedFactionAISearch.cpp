#include "RedFactionAIController.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionPathGrid.h"

namespace
{
    constexpr double SearchMaximumSeconds = 14.0;
    constexpr int32 SearchMaximumPoints = 3;
    constexpr int32 SearchMaximumRouteQueries = 6;
    constexpr float SearchMaximumPath = 2400.0f;
    constexpr float SearchMaximumDistanceFromObservation = 2200.0f;
}

void ARedFactionAIController::EndUnrealSearch()
{
    // Keep the searched observation: remembering it must not restart a search
    // that already ended. ClearUnrealSearch also forgets it.
    const FAIRequestID OwnedRequest = Search.MoveId;
    Search.MoveId = FAIRequestID::InvalidRequest;
    Search.bActive = false;
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

void ARedFactionAIController::ClearUnrealSearch()
{
    // AbortMove broadcasts synchronously, so forget everything before stopping.
    const FAIRequestID OwnedRequest = Search.MoveId;
    Search = FUnrealSearch();
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

bool ARedFactionAIController::GetUnrealSearchDestination(FVector& OutDestination) const
{
    OutDestination = Search.Destination;
    return Search.bActive && Search.MoveId.IsValid() && GetCurrentMoveRequestID() == Search.MoveId;
}

bool ARedFactionAIController::GetUnrealSearchLookPoint(FVector& OutLookPoint) const
{
    const APawn* Body = GetPawn();
    if (!Search.bActive || !Body || !GetWorld()) { return false; }
    FVector Direction = Search.Heading;
    if (Search.MoveId.IsValid())
    {
        const FVector Velocity = Body->GetVelocity();
        Direction = Velocity.SizeSquared2D() > FMath::Square(50.0f)
            ? Velocity : Search.Destination - Body->GetNavAgentLocation();
    }
    else
    {
        // Sweep to both sides of the heading while standing.
        const double Remaining = Search.NextStepTime - GetWorld()->GetTimeSeconds();
        Direction = Direction.RotateAngleAxis(Remaining > UnrealSearchLookSeconds * 0.5 ? -75.0f : 75.0f, FVector::UpVector);
    }
    Direction = Direction.GetSafeNormal2D();
    if (Direction.IsNearlyZero()) { return false; }
    OutLookPoint = Body->GetActorLocation() + Direction * 600.0f;
    return true;
}

bool ARedFactionAIController::FindUnrealSearchPoint(FVector& OutDestination) const
{
    UWorld* World = GetWorld();
    const APawn* Body = GetPawn();
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
    if (!World || !Body || !Navigation) { return false; }
    const FVector Feet = Body->GetNavAgentLocation();
    const ANavigationData* NavData = Navigation->GetNavDataForProps(Body->GetNavAgentPropertiesRef(), Feet);
    if (!NavData) { return false; }
    const FSharedConstNavQueryFilter Filter = UNavigationQueryFilter::GetQueryFilter(
        *NavData, this, GetDefaultNavigationFilterClass());

    FVector Eye;
    FRotator EyeRotation;
    Body->GetActorEyesViewPoint(Eye, EyeRotation);
    FCollisionQueryParams Sight(SCENE_QUERY_STAT(RedFactionAltAISearch), true, Body);
    TArray<FVector, TInlineAllocator<16>> PeerLocations;
    for (TActorIterator<APawn> Iterator(World); Iterator; ++Iterator)
    {
        Sight.AddIgnoredActor(*Iterator);
        const auto* Peer = Cast<ARedFactionBrowserCharacter>(*Iterator);
        if (!Peer || Peer == Body || Peer->IsPlayerControlled() || Peer->IsCombatDead() ||
            RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Body, Peer))
        {
            continue;
        }
        PeerLocations.Add(Peer->GetNavAgentLocation());
        const auto* PeerController = Cast<ARedFactionAIController>(Peer->GetController());
        FVector PeerDestination;
        if (PeerController && PeerController->GetUnrealSearchDestination(PeerDestination))
        {
            PeerLocations.Add(PeerDestination);
        }
    }

    TArray<FRedFactionAltAISearchCandidate, TInlineAllocator<16>> Candidates;
    TArray<FVector, TInlineAllocator<16>> Locations;
    const auto AddCandidate = [&](const FVector& Place, const float PathLength)
    {
        if (FVector::Dist2D(Place, Search.Observation) > SearchMaximumDistanceFromObservation) { return; }
        FRedFactionAltAISearchCandidate& Candidate = Candidates.AddDefaulted_GetRef();
        Candidate.StableIdentifier = Locations.Add(Place);
        Candidate.PathLengthCentimeters = PathLength;
        Candidate.HeadingDot = FVector::DotProduct((Place - Feet).GetSafeNormal2D(), Search.Heading);
        Candidate.bAlreadyInView = !World->LineTraceTestByChannel(
            Eye, Place + Body->GetActorLocation() - Feet, ECC_Visibility, Sight);
        for (const FVector& Searched : Search.Searched)
        {
            Candidate.NearestSearchedDistanceCentimeters = FMath::Min(
                Candidate.NearestSearchedDistanceCentimeters,
                static_cast<float>(FVector::Dist(Place, Searched)));
        }
        for (const FVector& PeerLocation : PeerLocations)
        {
            Candidate.NearestPeerDistanceCentimeters = FMath::Min(
                Candidate.NearestPeerDistanceCentimeters,
                static_cast<float>(FVector::Dist(Place, PeerLocation)));
        }
    };
    for (const float Radius : {450.0f, 900.0f})
    {
        for (int32 Step = 0; Step < 8; ++Step)
        {
            const FVector Direction = Search.Heading.RotateAngleAxis(Step * 45.0f, FVector::UpVector);
            FNavLocation Projected;
            if (Navigation->ProjectPointToNavigation(Feet + Direction * Radius, Projected,
                    FVector(120.0f, 120.0f, 200.0f), NavData, Filter))
            {
                AddCandidate(Projected.Location, FVector::Dist(Feet, Projected.Location));
            }
        }
    }
    // The path grid adds places round corners and on other floors, with the
    // length of the walk.
    if (auto* Paths = URedFactionPathGridSubsystem::Find(this))
    {
        if (const TSharedPtr<const FRedFactionPathGrid> Grid = Paths->Request())
        {
            FRedFactionPathGrid::FReach Reach;
            Grid->FindReach(Paths->FindStart(*Grid, Feet), SearchMaximumPath, Reach);
            constexpr int32 MaximumGridPlaces = 24;
            const int32 Stride = FMath::Max(FMath::DivideAndRoundUp(Reach.Order.Num(), MaximumGridPlaces), 1);
            for (int32 Index = Stride; Index < Reach.Order.Num(); Index += Stride)
            {
                AddCandidate(Grid->Nodes[Reach.Order[Index]].Location, Reach.Length[Reach.Order[Index]]);
            }
        }
    }

    // The straight line only ranks which routes to query. A candidate must win
    // again with its real route length before it is accepted.
    TSet<int32> Routed;
    for (int32 Query = 0; Query < SearchMaximumRouteQueries;)
    {
        const int32 Selected = FRedFactionAltAISearchSelection::Select(Candidates, SearchMaximumPath).StableIdentifier;
        if (!Locations.IsValidIndex(Selected)) { return false; }
        if (Routed.Contains(Selected))
        {
            OutDestination = Locations[Selected];
            return true;
        }
        ++Query;
        Routed.Add(Selected);
        FRedFactionAltAISearchCandidate& Candidate = Candidates[Selected];
        const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
            World, Feet, Locations[Selected], const_cast<ARedFactionAIController*>(this),
            GetDefaultNavigationFilterClass());
        if (Path && Path->IsValid() && !Path->IsPartial())
        {
            Candidate.PathLengthCentimeters = Path->GetPathLength();
        }
        else
        {
            Candidate.StableIdentifier = INDEX_NONE;
        }
    }
    // The budget is spent. Take the best candidate that has a real route.
    for (FRedFactionAltAISearchCandidate& Candidate : Candidates)
    {
        if (!Routed.Contains(Candidate.StableIdentifier)) { Candidate.StableIdentifier = INDEX_NONE; }
    }
    const int32 Selected = FRedFactionAltAISearchSelection::Select(Candidates, SearchMaximumPath).StableIdentifier;
    if (!Locations.IsValidIndex(Selected)) { return false; }
    OutDestination = Locations[Selected];
    return true;
}

bool ARedFactionAIController::UpdateUnrealSearch(const APawn* RememberedTarget)
{
    APawn* Body = GetPawn();
    if (!IsUnrealInvestigationPawnAvailable(Body) || (Search.Pawn.IsValid() && Search.Pawn.Get() != Body))
    {
        ClearUnrealSearch();
        return false;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (RememberedTarget)
    {
        const FThreatMemory* Memory = ThreatMemoryByPawn.Find(RememberedTarget);
        if (!Memory || Search.Target.Get() != RememberedTarget ||
            Memory->LastSensedTimeSeconds > Search.ObservationTime)
        {
            // Another target or fresher evidence belongs to the investigation.
            ClearUnrealSearch();
            Memory = ThreatMemoryByPawn.Find(RememberedTarget); // aborting can run observers
            FVector Observation;
            float Age = 0.0f;
            if (!Memory || InvestigationPawn.Get() != Body || InvestigationTarget.Get() != RememberedTarget ||
                (!bInvestigationArrived && !bInvestigationUnreachable) || GetCurrentMoveRequestID().IsValid() ||
                !GetUnrealLastKnownTargetLocation(RememberedTarget, Observation, Age) ||
                !Observation.Equals(InvestigationObservation, 10.0f))
            {
                return false;
            }
            FVector Heading = bInvestigationArrived
                ? Body->GetActorForwardVector() : Observation - Body->GetNavAgentLocation();
            // A target seen leaving probably kept going the same way.
            if (Memory->LastVisibleTimeSeconds >= 0.0 &&
                Memory->LastSensedTimeSeconds - Memory->LastVisibleTimeSeconds < 1.0 &&
                Memory->LastVisibleVelocity.SizeSquared2D() > FMath::Square(80.0f))
            {
                Heading = Memory->LastVisibleVelocity;
            }
            Heading = Heading.GetSafeNormal2D();
            Search.Pawn = Body;
            Search.Target = RememberedTarget;
            Search.Observation = Observation;
            Search.ObservationTime = Memory->LastSensedTimeSeconds;
            Search.Heading = Heading.IsNearlyZero() ? FVector::ForwardVector : Heading;
            Search.Deadline = Now + SearchMaximumSeconds;
            Search.NextStepTime = Now + UnrealSearchLookSeconds;
            Search.Searched = {Observation, Body->GetNavAgentLocation()};
            Search.bActive = true;
            ClearUnrealInvestigation();
            return true;
        }
    }
    if (!Search.bActive)
    {
        // A finished search holds its last position while the memory lasts.
        return RememberedTarget != nullptr;
    }
    if (!IsEligibleUnrealCombatTarget(Search.Target.Get()) || Now >= Search.Deadline)
    {
        EndUnrealSearch();
        return RememberedTarget != nullptr;
    }
    if (GetCurrentMoveRequestID().IsValid())
    {
        // Never replace a route that someone else started.
        if (GetCurrentMoveRequestID() != Search.MoveId) { EndUnrealSearch(); }
        return true;
    }
    if (Search.MoveId.IsValid() || Now < Search.NextStepTime) { return true; }

    FVector Destination;
    if (Search.PointsVisited >= SearchMaximumPoints || !FindUnrealSearchPoint(Destination))
    {
        EndUnrealSearch();
        return RememberedTarget != nullptr;
    }
    ++Search.PointsVisited;
    Search.Searched.Add(Destination);
    Search.Destination = Destination;
    Search.Heading = (Destination - Body->GetNavAgentLocation()).GetSafeNormal2D();
    // An immediate result reaches OnMoveCompleted before the ID is known.
    Search.NextStepTime = Now + UnrealSearchLookSeconds;
    FAIMoveRequest Request(Destination);
    Request.SetUsePathfinding(true);
    Request.SetAllowPartialPath(false);
    Request.SetProjectGoalLocation(false);
    Request.SetNavigationFilter(GetDefaultNavigationFilterClass());
    Request.SetAcceptanceRadius(
        FRedFactionAIPipelineProfile::ForPipeline(AIPipeline).MoveAcceptanceRadiusCentimeters);
    Request.SetCanStrafe(false);
    const FPathFollowingRequestResult Result = MoveTo(Request);
    if (Result.Code == EPathFollowingRequestResult::RequestSuccessful &&
        GetCurrentMoveRequestID() == Result.MoveId)
    {
        if (!Search.bActive || Search.Pawn.Get() != Body)
        {
            // An observer retired this search while the route was submitted.
            StopMovement();
            return false;
        }
        Search.MoveId = Result.MoveId;
    }
    return true;
}
