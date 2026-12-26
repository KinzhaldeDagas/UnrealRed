#include "RedFactionAIController.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionWeaponProjectileActor.h"

namespace
{
    constexpr double EvasionScanSeconds = 0.15;
    constexpr double EvasionRetrySeconds = 0.3;
    constexpr double EvasionReactionSeconds = 0.35;
    // Longer than a grenade fuse. A remote charge left lying around is ignored
    // after this, so it cannot pin anyone down for the rest of the level.
    constexpr double EvasionMaximumSeconds = 6.0;
    constexpr float EvasionBlastMargin = 60.0f;
    constexpr float EvasionHearingRadius = 500.0f;
    constexpr float EvasionSightDot = 0.35f;
    constexpr float EvasionMaximumPath = 1800.0f;
    constexpr int32 EvasionMaximumRouteQueries = 5;
}

void ARedFactionAIController::ClearUnrealEvasion()
{
    // AbortMove broadcasts synchronously, so forget the route before stopping.
    const FAIRequestID OwnedRequest = Evasion.MoveId;
    Evasion = FUnrealEvasion();
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

bool ARedFactionAIController::GetUnrealEvasionLookPoint(FVector& OutLookPoint) const
{
    if (!Evasion.bActive) { return false; }
    OutLookPoint = Evasion.MoveId.IsValid() ? Evasion.Destination : Evasion.BlastOrigin;
    return true;
}

bool ARedFactionAIController::GetUnrealEvasionDestination(FVector& OutDestination) const
{
    OutDestination = Evasion.Destination;
    return Evasion.bActive;
}

void ARedFactionAIController::ObserveUnrealExplosives()
{
    UWorld* World = GetWorld();
    const APawn* Body = GetPawn();
    const double Now = World->GetTimeSeconds();
    KnownExplosives.RemoveAllSwap([](const FKnownExplosive& Known) { return !Known.Explosive.IsValid(); });
    if (Now < NextExplosiveScanTime) { return; }
    NextExplosiveScanTime = Now + EvasionScanSeconds;

    FVector Eye;
    FRotator EyeRotation;
    Body->GetActorEyesViewPoint(Eye, EyeRotation);
    for (TActorIterator<ARedFactionWeaponProjectileActor> Iterator(World); Iterator; ++Iterator)
    {
        const ARedFactionWeaponProjectileActor* Explosive = *Iterator;
        FVector Origin;
        float Radius = 0.0f;
        if (!Explosive->GetPendingTimedBlast(Origin, Radius) || Explosive->IsAttachedTo(Body) ||
            FVector::Dist(Body->GetActorLocation(), Origin) > Radius + EvasionBlastMargin ||
            KnownExplosives.ContainsByPredicate([Explosive](const FKnownExplosive& Known)
                { return Known.Explosive == Explosive; }))
        {
            continue;
        }
        if (Explosive->GetOwner() != Body)
        {
            const FVector ToExplosive = Origin - Eye;
            FCollisionQueryParams Sight(SCENE_QUERY_STAT(RedFactionAltAIExplosive), true, Body);
            Sight.AddIgnoredActor(Explosive);
            for (TActorIterator<APawn> Pawn(World); Pawn; ++Pawn) { Sight.AddIgnoredActor(*Pawn); }
            if ((ToExplosive.Size() > EvasionHearingRadius &&
                 FVector::DotProduct(ToExplosive.GetSafeNormal(), EyeRotation.Vector()) < EvasionSightDot) ||
                World->LineTraceTestByChannel(Eye, Origin, ECC_Visibility, Sight))
            {
                continue;
            }
        }
        const auto* Character = Cast<ARedFactionBrowserCharacter>(Body);
        const double Reaction = Character && Character->IsLocalMultiplayerBot()
            ? FMath::Max(EvasionReactionSeconds, static_cast<double>(
                FRedFactionMultiplayerBotSkillProfile::ForSkill(Character->GetLocalMultiplayerBotSkill()).ReactionSeconds))
            : EvasionReactionSeconds;
        FKnownExplosive& Known = KnownExplosives.AddDefaulted_GetRef();
        Known.Explosive = Explosive;
        Known.ReactTime = Now + Reaction;
        Known.IgnoreTime = Known.ReactTime + EvasionMaximumSeconds;
    }
}

float ARedFactionAIController::GetUnrealBlastClearance(
    const FVector& BodyLocation, const TConstArrayView<FKnownBlast> Blasts, const FCollisionQueryParams& Query) const
{
    float Clearance = TNumericLimits<float>::Max();
    for (const FKnownBlast& Blast : Blasts)
    {
        const float Distance = static_cast<float>(FVector::Dist(BodyLocation, Blast.Origin)) - Blast.Radius - EvasionBlastMargin;
        if (Distance < Clearance && (Distance >= 0.0f ||
            !ARedFactionWeaponProjectileActor::IsBlastOccluded(GetWorld(), Blast.Origin, BodyLocation, Query)))
        {
            Clearance = Distance;
        }
    }
    return Clearance;
}

bool ARedFactionAIController::FindUnrealEvasionPoint(
    const TConstArrayView<FKnownBlast> Blasts, const FCollisionQueryParams& Query, FVector& OutDestination) const
{
    UWorld* World = GetWorld();
    const APawn* Body = GetPawn();
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
    if (!Body || !Navigation) { return false; }
    const FVector Feet = Body->GetNavAgentLocation();
    const FVector BodyOffset = Body->GetActorLocation() - Feet;
    const ANavigationData* NavData = Navigation->GetNavDataForProps(Body->GetNavAgentPropertiesRef(), Feet);
    if (!NavData) { return false; }
    const FSharedConstNavQueryFilter Filter = UNavigationQueryFilter::GetQueryFilter(
        *NavData, this, GetDefaultNavigationFilterClass());
    TArray<FVector, TInlineAllocator<16>> PeerLocations;
    for (TActorIterator<ARedFactionBrowserCharacter> Iterator(World); Iterator; ++Iterator)
    {
        const auto* PeerController = Cast<ARedFactionAIController>(Iterator->GetController());
        FVector Destination;
        if (*Iterator != Body && PeerController && PeerController->GetUnrealEvasionDestination(Destination))
        {
            PeerLocations.Add(Destination);
        }
    }

    TArray<FRedFactionAltAIEvasionCandidate, TInlineAllocator<32>> Candidates;
    TArray<FVector, TInlineAllocator<32>> Locations;
    for (const float Radius : {300.0f, 600.0f, 900.0f, 1300.0f})
    {
        for (int32 Step = 0; Step < 8; ++Step)
        {
            const FVector Direction = FVector::ForwardVector.RotateAngleAxis(
                Step * 45.0f, FVector::UpVector);
            FNavLocation Projected;
            if (!Navigation->ProjectPointToNavigation(Feet + Direction * Radius, Projected,
                    FVector(80.0f, 80.0f, 200.0f), NavData, Filter))
            {
                continue;
            }
            const FVector BodyThere = Projected.Location + BodyOffset;
            FRedFactionAltAIEvasionCandidate& Candidate = Candidates.AddDefaulted_GetRef();
            Candidate.StableIdentifier = Locations.Add(Projected.Location);
            Candidate.PathLengthCentimeters = static_cast<float>(FVector::Dist(Feet, Projected.Location));
            Candidate.BlastClearanceCentimeters = GetUnrealBlastClearance(BodyThere, Blasts, Query);
            for (const FKnownBlast& Blast : Blasts)
            {
                // Running past the explosive to reach safety is a last resort.
                Candidate.ApproachCentimeters = FMath::Max(Candidate.ApproachCentimeters, static_cast<float>(
                    FVector::Dist(Body->GetActorLocation(), Blast.Origin) -
                    FMath::PointDistToSegment(Blast.Origin, Body->GetActorLocation(), BodyThere)));
            }
            for (const FVector& Peer : PeerLocations)
            {
                Candidate.NearestPeerDistanceCentimeters = FMath::Min(
                    Candidate.NearestPeerDistanceCentimeters, static_cast<float>(FVector::Dist(Projected.Location, Peer)));
            }
        }
    }

    const float CurrentClearance = GetUnrealBlastClearance(Body->GetActorLocation(), Blasts, Query);
    // The straight line only ranks which routes to query. A candidate must win
    // again with its real route length before it is accepted.
    TSet<int32> Routed;
    for (int32 Attempt = 0; Attempt <= EvasionMaximumRouteQueries; ++Attempt)
    {
        if (Attempt == EvasionMaximumRouteQueries)
        {
            // The budget is spent. Take the best place that has a real route.
            for (FRedFactionAltAIEvasionCandidate& Candidate : Candidates)
            {
                if (!Routed.Contains(Candidate.StableIdentifier)) { Candidate.StableIdentifier = INDEX_NONE; }
            }
        }
        const int32 Selected = FRedFactionAltAIEvasionSelection::Select(
            Candidates, EvasionMaximumPath, CurrentClearance).StableIdentifier;
        if (!Locations.IsValidIndex(Selected)) { return false; }
        if (Routed.Contains(Selected))
        {
            OutDestination = Locations[Selected];
            return true;
        }
        Routed.Add(Selected);
        const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
            World, Feet, Locations[Selected], const_cast<ARedFactionAIController*>(this),
            GetDefaultNavigationFilterClass());
        FRedFactionAltAIEvasionCandidate& Candidate = Candidates[Selected];
        if (Path && Path->IsValid() && !Path->IsPartial())
        {
            Candidate.PathLengthCentimeters = static_cast<float>(Path->GetPathLength());
        }
        else
        {
            Candidate.StableIdentifier = INDEX_NONE;
        }
    }
    return false;
}

bool ARedFactionAIController::UpdateUnrealEvasion()
{
    const TWeakObjectPtr<APawn> Body = GetPawn();
    if (!IsUnrealInvestigationPawnAvailable(Body.Get()) || Body->GetWorld() != GetWorld())
    {
        ClearUnrealEvasion();
        return false;
    }
    ObserveUnrealExplosives();
    const double Now = GetWorld()->GetTimeSeconds();
    TArray<FKnownBlast, TInlineAllocator<4>> Blasts;
    for (const FKnownExplosive& Known : KnownExplosives)
    {
        FKnownBlast Blast;
        if (Now >= Known.ReactTime && Now < Known.IgnoreTime &&
            Known.Explosive->GetPendingTimedBlast(Blast.Origin, Blast.Radius))
        {
            Blasts.Add(Blast);
        }
    }
    if (Blasts.IsEmpty())
    {
        ClearUnrealEvasion();
        return false;
    }

    // Characters cannot be relied on as shelter: they move.
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIBlast), true);
    for (TActorIterator<APawn> Iterator(GetWorld()); Iterator; ++Iterator) { Query.AddIgnoredActor(*Iterator); }
    for (const FKnownExplosive& Known : KnownExplosives) { Query.AddIgnoredActor(Known.Explosive.Get()); }

    const bool bMoving = Evasion.MoveId.IsValid() && GetCurrentMoveRequestID() == Evasion.MoveId;
    const FVector CheckedLocation = bMoving
        ? Evasion.Destination + Body->GetActorLocation() - Body->GetNavAgentLocation()
        : Body->GetActorLocation();
    const float Clearance = GetUnrealBlastClearance(CheckedLocation, Blasts, Query);
    if (Clearance >= 0.0f)
    {
        // Safe, or on the way to safety. Whoever ran stays until it goes off;
        // whoever was never in danger carries on.
        return Evasion.bActive;
    }
    if (Now < Evasion.NextQueryTime) { return Evasion.bActive; }

    FVector Destination;
    const bool bFound = FindUnrealEvasionPoint(Blasts, Query, Destination);
    Evasion.NextQueryTime = Now + EvasionRetrySeconds;
    if (!bFound)
    {
        // Nowhere better to go: keep any route in progress, else keep fighting.
        if (!bMoving) { Evasion.bActive = false; }
        return bMoving;
    }

    // Survival outranks cover, search, investigation and pickups. Each of
    // these can run observers that end this body's control.
    ClearUnrealCoverMove();
    ClearUnrealWeaponScavenging();
    ClearUnrealInvestigation();
    ClearUnrealSearch();
    ClearUnrealFlank();
    ClearUnrealEvasion();
    if (!Body.IsValid() || GetPawn() != Body.Get() || !IsUnrealInvestigationPawnAvailable(Body.Get())) { return false; }
    Evasion.NextQueryTime = Now + EvasionRetrySeconds;
    Evasion.Destination = Destination;
    Evasion.BlastOrigin = Blasts[0].Origin;
    Evasion.bActive = true;

    FAIMoveRequest Request(Destination);
    Request.SetUsePathfinding(true);
    Request.SetAllowPartialPath(false);
    Request.SetProjectGoalLocation(false);
    Request.SetNavigationFilter(GetDefaultNavigationFilterClass());
    Request.SetAcceptanceRadius(30.0f);
    Request.SetReachTestIncludesAgentRadius(false);
    Request.SetCanStrafe(true);
    const FPathFollowingRequestResult Result = MoveTo(Request);
    if (Result.Code == EPathFollowingRequestResult::RequestSuccessful && GetCurrentMoveRequestID() == Result.MoveId)
    {
        if (!Evasion.bActive)
        {
            // An observer retired this decision while the route was submitted.
            StopMovement();
            return false;
        }
        Evasion.MoveId = Result.MoveId;
    }
    return Evasion.bActive;
}
