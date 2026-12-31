#include "RedFactionAIController.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionAutonomy.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCaptureTheFlag.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionPathGrid.h"

// How the Unreal AI uses the path grid: walks with a purpose, flanks out of
// sight, and finds cover nearby. Original AI does not come here.
namespace RedFactionAIPathGridPrivate
{
    constexpr float GuardWalk = 900.0f, GuardMaximumWalk = 2200.0f;
    constexpr float RoamWalk = 2600.0f, RoamMaximumWalk = 6500.0f;
    constexpr float MinimumWalk = 350.0f;
    constexpr double PatrolMemorySeconds = 300.0;
    constexpr double PatrolSharedSeconds = 15.0;

    constexpr float FlankMinimumDistance = 500.0f;
    constexpr float FlankMinimumWalk = 500.0f;
    constexpr float FlankMaximumCost = 3500.0f;
    constexpr float FlankExposedCost = 2.5f;
    constexpr float FlankMinimumHidden = 0.35f;
    constexpr float FlankMaximumDot = 0.77f; // At least 40 degrees round the target.
    constexpr int32 FlankMaximumTraces = 90;
    constexpr double FlankMaximumSeconds = 10.0;
    constexpr double FlankPauseSeconds = 6.0;
    constexpr double FlankRetrySeconds = 1.2;
    constexpr float FlankCornerDistance = 110.0f;

    constexpr double SidestepDistance = 220.0;
    constexpr double SidestepMargin = 60.0;

    constexpr double FlightMinimumRise = 300.0;
    constexpr double FlightMaximumDistance = 1600.0;

    constexpr float CoverMaximumWalk = 1500.0f;
    constexpr int32 CoverMaximumTests = 30;
    constexpr int32 CoverMaximumPlaces = 5;

    constexpr double RetreatSeconds = 9.0;
    constexpr double RetreatDecisionSeconds = 5.0;
    constexpr float RetreatWalk = 2600.0f;
    constexpr float RetreatMaximumCost = 7000.0f;

    TArray<FVector> SimplifyRoute(UWorld* World, const FRedFactionPathGrid& Grid,
        const FRedFactionPathGrid::FReach& Reach, const int32 Goal, const FVector& Feet)
    {
        // Leave out places on a straight way, but keep the way round.
        const auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        const auto* Mesh = Navigation ? Cast<ARecastNavMesh>(Navigation->GetDefaultNavDataInstance()) : nullptr;
        TArray<FVector> Way{Feet};
        for (const int32 Node : Grid.GetRoute(Reach, Goal)) Way.Add(Grid.Nodes[Node].Location);
        TArray<FVector> Points;
        for (int32 From = 0; From + 1 < Way.Num();)
        {
            int32 To = From + 1;
            for (int32 Far = From + 2; Far < Way.Num(); ++Far)
            {
                FVector Hit;
                bool bStraight = Mesh && !ARecastNavMesh::NavMeshRaycast(Mesh, Way[From], Way[Far], Hit, Mesh->GetDefaultQueryFilter());
                for (int32 Between = From + 1; bStraight && Between < Far; ++Between)
                    bStraight = FMath::PointDistToSegment(Way[Between], Way[From], Way[Far]) < 120.0;
                if (!bStraight) break;
                To = Far;
            }
            Points.Add(Way[To]);
            From = To;
        }
        return Points;
    }
}

bool ARedFactionAIController::ChooseUnrealPatrolPoint(
    const FVector& Home, const float HomeRadius, FVector& OutDestination)
{
    using namespace RedFactionAIPathGridPrivate;
    PatrolLength = 0.0f;
    const APawn* Body = GetPawn();
    auto* Paths = URedFactionPathGridSubsystem::Find(this);
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !Body || !Paths) return false;
    const TSharedPtr<const FRedFactionPathGrid> Grid = Paths->Request();
    if (!Grid) return false;
    const FVector Feet = Body->GetNavAgentLocation();
    const bool bGuards = HomeRadius > 0.0f;
    const float MaximumWalk = bGuards ? GuardMaximumWalk : RoamMaximumWalk;
    FRedFactionPathGrid::FReach Reach;
    Grid->FindReach(Paths->FindStart(*Grid, Feet), MaximumWalk, Reach);

    const double Now = GetWorld()->GetTimeSeconds();
    // Whoever is on the same side leaves places to the others.
    TArray<FVector, TInlineAllocator<16>> Peers;
    for (TActorIterator<ARedFactionAIController> Iterator(GetWorld()); Iterator; ++Iterator)
    {
        const APawn* Peer = Iterator->GetPawn();
        if (*Iterator == this || !Peer || RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Body, Peer)) continue;
        Peers.Add(Peer->GetNavAgentLocation());
        if (Now - Iterator->PatrolTime < PatrolSharedSeconds) Peers.Add(Iterator->PatrolDestination);
    }
    const FVector Heading = Body->GetActorForwardVector().GetSafeNormal2D();
    TArray<FRedFactionAltAIPatrolCandidate> Candidates;
    for (const int32 Node : Reach.Order)
    {
        const FRedFactionPathGridNode& Place = Grid->Nodes[Node];
        if (Reach.Length[Node] < MinimumWalk ||
            (bGuards && FVector::DistSquared(Place.Location, Home) > FMath::Square(HomeRadius))) continue;
        FRedFactionAltAIPatrolCandidate& Candidate = Candidates.AddDefaulted_GetRef();
        Candidate.StableIdentifier = Node;
        Candidate.PathLengthCentimeters = Reach.Length[Node];
        if (const double* Visit = PatrolVisits.Find(Place.Key)) Candidate.SecondsSinceVisit = FMath::Max(Now - *Visit, 0.0);
        Candidate.HeadingDot = FVector::DotProduct((Place.Location - Feet).GetSafeNormal2D(), Heading);
        Candidate.Openness = Place.Links.Num() / 8.0f;
        Candidate.Bias = (HashCombine(GetTypeHash(Place.Key), Body->GetUniqueID()) % 100u) * 0.003f;
        for (const FVector& Peer : Peers)
        {
            Candidate.NearestPeerDistanceCentimeters = FMath::Min(
                Candidate.NearestPeerDistanceCentimeters, static_cast<float>(FVector::Dist(Place.Location, Peer)));
        }
    }
    // First what the character remembers, then the general rules for a walk.
    auto* Autonomy = URedFactionAutonomySubsystem::Find(this);
    int32 Goal = Autonomy ? Autonomy->Choose(*this, *Grid, Feet, Candidates) : INDEX_NONE;
    if (Goal == INDEX_NONE)
    {
        Goal = FRedFactionAltAIPatrolSelection::Select(
            Candidates, bGuards ? GuardWalk : RoamWalk, MaximumWalk).StableIdentifier;
    }
    if (Goal == INDEX_NONE) return false;

    if (PatrolVisits.Num() > 4000)
    {
        for (auto Visit = PatrolVisits.CreateIterator(); Visit; ++Visit)
            if (Now - Visit->Value > PatrolMemorySeconds) Visit.RemoveCurrent();
    }
    // The places on the way, and those beside it, count as visited as well. A
    // goal that turns out to be blocked is then not chosen again at once.
    for (const int32 Node : Grid->GetRoute(Reach, Goal))
    {
        PatrolVisits.Add(Grid->Nodes[Node].Key, Now);
        for (const FRedFactionPathGridLink& Link : Grid->Nodes[Node].Links) PatrolVisits.Add(Grid->Nodes[Link.Node].Key, Now);
    }
    PatrolDestination = OutDestination = Grid->Nodes[Goal].Location;
    PatrolLength = Reach.Length[Goal];
    PatrolTime = Now;
    return true;
}

bool ARedFactionAIController::GetUnrealReturnDirection(FVector& OutDirection) const
{
    const APawn* Body = GetPawn();
    const auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!Body || !Navigation) return false;
    const FVector Feet = Body->GetNavAgentLocation();
    FNavLocation OnMesh;
    if (Navigation->ProjectPointToNavigation(Feet, OnMesh, FVector(50.0, 50.0, 100.0))) return false;
    OutDirection = FRotator(0.0, FMath::FRandRange(0.0, 360.0), 0.0).Vector();
    auto* Paths = URedFactionPathGridSubsystem::Find(this);
    if (const TSharedPtr<const FRedFactionPathGrid> Grid = Paths ? Paths->Request() : nullptr)
    {
        TArray<int32> Near;
        Grid->FindNear(Feet, 700.0f, Near);
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIReturn), false, Body);
        for (int32 Index = 0; Index < FMath::Min(Near.Num(), 8); ++Index)
        {
            const FVector Place = Grid->Nodes[Near[Index]].Location;
            if (GetWorld()->LineTraceTestByChannel(Body->GetActorLocation(),
                    FVector(Place.X, Place.Y, Body->GetActorLocation().Z), ECC_Visibility, Query)) continue;
            OutDirection = (Place - Feet).GetSafeNormal2D();
            break;
        }
    }
    return !OutDirection.IsNearlyZero();
}

bool ARedFactionAIController::GetUnrealSidestep(
    const FVector& ThreatLocation, const AActor* ThreatActor, FVector& OutDirection)
{
    using namespace RedFactionAIPathGridPrivate;
    const APawn* Body = GetPawn();
    const auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    const ANavigationData* Mesh = Body && Navigation
        ? Navigation->GetNavDataForProps(Body->GetNavAgentPropertiesRef(), Body->GetNavAgentLocation()) : nullptr;
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !Mesh) return false;
    const FVector Feet = Body->GetNavAgentLocation();
    const FVector Side = FVector::CrossProduct(FVector::UpVector, (ThreatLocation - Feet).GetSafeNormal2D());
    if (Side.IsNearlyZero()) return false;
    const auto HasRoom = [&](const int32 Direction, const double Distance)
    {
        FNavLocation Start;
        FVector Hit;
        return Mesh->ProjectPoint(Feet, Start, FVector(50.0, 50.0, 100.0)) &&
            !Mesh->Raycast(Start.Location, Start.Location + Side * (Direction * Distance), Hit, Mesh->GetDefaultQueryFilter());
    };
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now >= SidestepUntil || (SidestepSide != 0 && !HasRoom(SidestepSide, SidestepMargin)))
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAISidestep), false, Body);
        Query.AddIgnoredActor(ThreatActor);
        const FVector Eyes = Body->GetPawnViewLocation();
        const int32 First = SidestepSide != 0 ? -SidestepSide : (FMath::RandBool() ? 1 : -1);
        SidestepSide = 0;
        for (const int32 Direction : {First, -First})
        {
            if (!HasRoom(Direction, SidestepDistance) || GetWorld()->LineTraceTestByChannel(
                    Eyes + Side * (Direction * SidestepDistance), ThreatLocation, ECC_Visibility, Query)) continue;
            SidestepSide = Direction;
            break;
        }
        SidestepUntil = Now + FMath::FRandRange(0.55, 1.2);
    }
    OutDirection = Side * SidestepSide;
    return SidestepSide != 0;
}

bool ARedFactionAIController::SteerUnrealFlight()
{
    using namespace RedFactionAIPathGridPrivate;
    auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    const auto* Movement = Body ? Body->GetCharacterMovement() : nullptr;
    if (!Movement || !Movement->IsFalling() || AIPipeline != ERedFactionAIPipeline::Unreal)
    {
        bFlying = false;
        return false;
    }
    const FVector Middle = Body->GetActorLocation();
    if (!bFlying)
    {
        const auto* Level = Body->GetAltAIWeaponRecoveryLevel();
        const double Rise = Body->GetVelocity().Z;
        if (!Level || Rise < FlightMinimumRise || Level->IsInsideJumpPad(Middle)) return false;
        const double Gravity = FMath::Max(-static_cast<double>(Movement->GetGravityZ()), 1.0);
        const double Top = Middle.Z + Rise * Rise / (2.0 * Gravity);
        const double BodyHeight = Middle.Z - Body->GetNavAgentLocation().Z;
        const double Now = GetWorld()->GetTimeSeconds();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIFlight), false, Body);
        // Without anything better, come down beside the pad.
        FlightLanding = Middle + FRotator(0.0, FMath::FRandRange(0.0, 360.0), 0.0).Vector() * 350.0;
        double BestScore = -1.0e9;
        auto* Paths = URedFactionPathGridSubsystem::Find(this);
        const TSharedPtr<const FRedFactionPathGrid> Grid = Paths ? Paths->Request() : nullptr;
        for (int32 Index = 0; Grid && Index < Grid->Nodes.Num(); ++Index)
        {
            const FRedFactionPathGridNode& Place = Grid->Nodes[Index];
            const double Fall = Top - (Place.Location.Z + BodyHeight);
            const double Distance = FVector::Dist2D(Place.Location, Middle);
            if (Fall < 40.0 || Distance < 180.0 || Distance > FlightMaximumDistance) continue;
            const double Time = Rise / Gravity + FMath::Sqrt(2.0 * Fall / Gravity);
            const double Reach = FMath::Min(140.0 * Time * Time, 380.0 * Time);
            if (Distance > Reach || Level->IsInsideJumpPad(Place.Location + FVector(0, 0, BodyHeight))) continue;
            const double* Visit = PatrolVisits.Find(Place.Key);
            const double Score = (Visit ? FMath::Min((Now - *Visit) / 120.0, 1.0) : 1.0) +
                (Place.Location.Z > Middle.Z - BodyHeight - 100.0 ? 0.8 : 0.0) - Distance / Reach * 0.5 + FMath::FRandRange(0.0, 0.4);
            if (Score <= BestScore || GetWorld()->LineTraceTestByChannel(FVector(Middle.X, Middle.Y, Top - 30.0),
                    Place.Location + FVector(0, 0, BodyHeight), ECC_Visibility, Query)) continue;
            BestScore = Score;
            FlightLanding = Place.Location + FVector(0, 0, BodyHeight);
        }
        bFlying = true;
        // The way that led over the pad is of no use up here.
        StopMovement();
        if (GetPawn() != Body) return false;
    }
    Body->AddMovementInput(ARedFactionCaptureTheFlagMatch::GetAirSteering(
        FlightLanding - Middle, Body->GetVelocity(), Movement->MaxWalkSpeed));
    return true;
}

void ARedFactionAIController::FindUnrealGridCover(const FVector& ThreatLocation, const AActor* ThreatActor,
    const FCollisionQueryParams& Query, TArray<FVector>& OutPlaces) const
{
    using namespace RedFactionAIPathGridPrivate;
    const APawn* Body = GetPawn();
    auto* Paths = URedFactionPathGridSubsystem::Find(this);
    const TSharedPtr<const FRedFactionPathGrid> Grid = Body && Paths ? Paths->Request() : nullptr;
    if (!Grid) return;
    const FVector Feet = Body->GetNavAgentLocation();
    // Cover behind the enemy's back is no cover.
    const double Nearest = FMath::Min(FVector::Dist2D(Feet, ThreatLocation) * 0.7, 400.0);
    FRedFactionPathGrid::FReach Reach;
    Grid->FindReach(Paths->FindStart(*Grid, Feet), CoverMaximumWalk, Reach);
    int32 Tests = 0;
    for (int32 Index = 1; Index < Reach.Order.Num() && Tests < CoverMaximumTests && OutPlaces.Num() < CoverMaximumPlaces; ++Index)
    {
        const FVector& Place = Grid->Nodes[Reach.Order[Index]].Location;
        if (FVector::Dist2D(Place, ThreatLocation) < Nearest) continue;
        ++Tests;
        if (IsUnrealTacticalCover(Place, ThreatLocation, ThreatActor, &Query)) OutPlaces.Add(Place);
    }
}

void ARedFactionAIController::EndUnrealFlank()
{
    const FAIRequestID OwnedRequest = Flank.MoveId;
    const bool bWasActive = Flank.bActive;
    Flank = FUnrealFlank();
    if (bWasActive && GetWorld()) NextFlankTime = GetWorld()->GetTimeSeconds() + RedFactionAIPathGridPrivate::FlankPauseSeconds;
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest) StopMovement();
}

void ARedFactionAIController::ClearUnrealFlank()
{
    EndUnrealFlank();
}

bool ARedFactionAIController::GetUnrealFlankLookPoint(FVector& OutLookPoint) const
{
    const APawn* Body = GetPawn();
    if (!Flank.bActive || !Body || !Flank.Points.IsValidIndex(Flank.Next)) return false;
    // Look ahead on the way round, and at the target before the last corner.
    OutLookPoint = Flank.Next + 1 < Flank.Points.Num()
        ? Flank.Points[Flank.Next] + Body->GetActorLocation() - Body->GetNavAgentLocation()
        : Flank.ThreatLocation;
    return true;
}

bool ARedFactionAIController::GetUnrealPathGridRoute(TArray<FVector>& OutPoints) const
{
    OutPoints.Reset();
    const UPathFollowingComponent* Following = GetPathFollowingComponent();
    if (Flank.bActive) for (int32 Index = Flank.Next; Index < Flank.Points.Num(); ++Index) OutPoints.Add(Flank.Points[Index]);
    else if (PatrolLength > 0.0f && Following && Following->HasValidPath() &&
        Following->GetPathDestination().Equals(PatrolDestination, 50.0)) OutPoints.Add(PatrolDestination);
    return !OutPoints.IsEmpty();
}

bool ARedFactionAIController::StartUnrealFlank(const FVector& ThreatLocation, const APawn* Target,
    const FRedFactionAltAICombatDecision& Decision)
{
    using namespace RedFactionAIPathGridPrivate;
    const TWeakObjectPtr<APawn> Body = GetPawn();
    auto* Paths = URedFactionPathGridSubsystem::Find(this);
    if (!IsUnrealInvestigationPawnAvailable(Body.Get()) || !IsEligibleUnrealCombatTarget(Target) || !Paths ||
        Flank.bActive || Evasion.bActive || ThreatLocation.ContainsNaN()) return false;
    const TSharedPtr<const FRedFactionPathGrid> Grid = Paths->Request();
    const double Now = GetWorld()->GetTimeSeconds();
    if (!Grid || Now < NextFlankTime) return false;
    NextFlankTime = Now + FlankRetrySeconds;
    const FVector Feet = Body->GetNavAgentLocation();
    const FVector FromThreat = (Feet - ThreatLocation).GetSafeNormal2D();
    if (FVector::Dist2D(Feet, ThreatLocation) < FlankMinimumDistance || FromThreat.IsNearlyZero()) return false;
    const float Range = FMath::Clamp(Decision.PreferredRangeCentimeters, 400.0f, 1800.0f);

    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIFlank), true, Body.Get());
    TArray<FVector, TInlineAllocator<16>> Peers;
    for (TActorIterator<APawn> Iterator(GetWorld()); Iterator; ++Iterator)
    {
        Query.AddIgnoredActor(*Iterator);
        const auto* Peer = Cast<ARedFactionAIController>(Iterator->GetController());
        if (!Peer || Peer == this || RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Body.Get(), *Iterator)) continue;
        Peers.Add(Iterator->GetNavAgentLocation());
        if (Peer->Flank.bActive) Peers.Add(Peer->Flank.Points.Last());
    }
    const FVector Chest(0, 0, Body->GetActorLocation().Z - Feet.Z + 20.0);
    TArray<int8> Seen; // -1 not checked, 0 hidden, 1 seen
    Seen.Init(-1, Grid->Nodes.Num());
    int32 Traces = 0;
    const auto IsSeen = [&](const int32 Node)
    {
        if (Seen[Node] < 0)
        {
            // Without a check left, count on being seen.
            Seen[Node] = ++Traces > FlankMaximumTraces || !GetWorld()->LineTraceTestByChannel(
                ThreatLocation, Grid->Nodes[Node].Location + Chest, ECC_Visibility, Query);
        }
        return Seen[Node] > 0;
    };
    FRedFactionPathGrid::FReach Reach;
    Grid->FindReach(Paths->FindStart(*Grid, Feet), FlankMaximumCost, Reach, [&](const int32 Node)
    {
        const double Distance = FVector::Dist2D(Grid->Nodes[Node].Location, ThreatLocation);
        return Distance < 300.0 ? 12.0f : IsSeen(Node) ? FlankExposedCost : 1.0f;
    });

    TArray<float> Hidden;
    Hidden.Init(0.0f, Grid->Nodes.Num());
    int32 Goal = INDEX_NONE;
    float BestScore = TNumericLimits<float>::Max();
    const double WantedSide = Decision.Intent == ERedFactionAltAITacticalIntent::FlankLeft ? -1.0 : 1.0;
    for (const int32 Node : Reach.Order)
    {
        const int32 Previous = Reach.Previous[Node];
        if (Previous == INDEX_NONE) continue;
        Hidden[Node] = Hidden[Previous] + (Seen[Node] == 0 ? Reach.Length[Node] - Reach.Length[Previous] : 0.0f);
        const FVector Offset = Grid->Nodes[Node].Location - ThreatLocation;
        const double Distance = Offset.Size2D();
        const FVector Direction = Offset.GetSafeNormal2D();
        const double Dot = FVector::DotProduct(Direction, FromThreat);
        if (Seen[Node] != 1 || Reach.Length[Node] < FlankMinimumWalk || Dot > FlankMaximumDot ||
            Distance < FMath::Max(Range * 0.5f, 300.0f) || Distance > Range * 1.15f ||
            Hidden[Node] < Reach.Length[Node] * FlankMinimumHidden) continue;
        float Score = Reach.Cost[Node] + FMath::Abs(Distance - Range) * 0.5f + Dot * 300.0f;
        if (FVector::CrossProduct(FromThreat, Direction).Z * WantedSide < 0.0) Score += 400.0f;
        for (const FVector& Peer : Peers)
            Score += 800.0f * FMath::Max(1.0f - static_cast<float>(FVector::Dist(Grid->Nodes[Node].Location, Peer)) / 500.0f, 0.0f);
        if (Score < BestScore) { BestScore = Score; Goal = Node; }
    }
    if (Goal == INDEX_NONE) return false;

    TArray<FVector> Points = SimplifyRoute(GetWorld(), *Grid, Reach, Goal, Feet);

    ClearUnrealCoverMove();
    ClearUnrealWeaponScavenging();
    ClearUnrealInvestigation();
    ClearUnrealSearch();
    // Each of these can run observers that end this body's control.
    if (!Body.IsValid() || GetPawn() != Body.Get() || !IsUnrealInvestigationPawnAvailable(Body.Get()) || Flank.bActive) return false;
    Flank.Target = Target;
    Flank.ThreatLocation = ThreatLocation;
    Flank.Points = MoveTemp(Points);
    Flank.Deadline = Now + FlankMaximumSeconds;
    Flank.bActive = true;
    return MoveUnrealFlank();
}

bool ARedFactionAIController::MoveUnrealFlank()
{
    // The request in progress is replaced, not given up.
    Flank.MoveId = FAIRequestID::InvalidRequest;
    FAIMoveRequest Request(Flank.Points[Flank.Next]);
    Request.SetUsePathfinding(true);
    Request.SetAllowPartialPath(false);
    Request.SetProjectGoalLocation(false);
    Request.SetNavigationFilter(GetDefaultNavigationFilterClass());
    Request.SetAcceptanceRadius(40.0f);
    Request.SetReachTestIncludesAgentRadius(false);
    Request.SetCanStrafe(true);
    const FPathFollowingRequestResult Result = MoveTo(Request);
    if (Result.Code == EPathFollowingRequestResult::Failed) { EndUnrealFlank(); return false; }
    if (Result.Code == EPathFollowingRequestResult::RequestSuccessful && GetCurrentMoveRequestID() == Result.MoveId)
    {
        if (!Flank.bActive)
        {
            // An observer retired this decision while the route was submitted.
            StopMovement();
            return false;
        }
        Flank.MoveId = Result.MoveId;
    }
    return Flank.bActive;
}

bool ARedFactionAIController::UpdateUnrealFlank()
{
    using namespace RedFactionAIPathGridPrivate;
    if (!Flank.bActive) return false;
    const APawn* Body = GetPawn();
    if (!IsUnrealInvestigationPawnAvailable(Body) || !IsEligibleUnrealCombatTarget(Flank.Target.Get()) ||
        GetWorld()->GetTimeSeconds() >= Flank.Deadline ||
        (GetCurrentMoveRequestID().IsValid() && GetCurrentMoveRequestID() != Flank.MoveId))
    {
        EndUnrealFlank();
        return false;
    }
    const FVector Feet = Body->GetNavAgentLocation();
    FVector Known;
    float Age = 0.0f;
    if (GetUnrealLastKnownTargetLocation(Flank.Target.Get(), Known, Age) &&
        !Flank.bRetreat && (FVector::Dist2D(Known, Flank.ThreatLocation) > 900.0 ||
            (Age < 0.5f && FVector::Dist2D(Known, Feet) < 350.0)))
    {
        // It has gone elsewhere, or come here.
        EndUnrealFlank();
        return false;
    }
    if (FVector::Dist2D(Feet, Flank.Points[Flank.Next]) < FlankCornerDistance)
    {
        if (Flank.Next + 1 < Flank.Points.Num())
        {
            ++Flank.Next;
            return MoveUnrealFlank();
        }
        if (!Flank.MoveId.IsValid())
        {
            EndUnrealFlank();
            return false;
        }
    }
    else if (!Flank.MoveId.IsValid())
    {
        // Blocked on the way.
        EndUnrealFlank();
        return false;
    }
    return true;
}

bool ARedFactionAIController::UpdateUnrealRetreat()
{
    using namespace RedFactionAIPathGridPrivate;
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !Body || !GetWorld() || !Body->IsAltAIItemCollectingBot())
    {
        RetreatUntil = 0.0;
        return false;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    const auto Skill = FRedFactionMultiplayerBotSkillProfile::ForSkill(Body->GetMatchBotSkill());
    const float Health = Body->GetCombatHealthFraction();
    if (Now < RetreatUntil)
    {
        if (Health <= Skill.RetreatHealthFraction + 0.2f) return true;
        RetreatUntil = 0.0; // Well again.
        if (Flank.bRetreat) EndUnrealFlank();
        return false;
    }
    if (Health > Skill.RetreatHealthFraction || !Body->HasVisibleAltAICombatTarget() || Now < NextRetreatDecisionTime) return false;
    NextRetreatDecisionTime = Now + RetreatDecisionSeconds;
    if (FMath::FRand() >= Skill.RetreatChance) return false;
    RetreatThreat = Body->GetAltAICombatTargetLocation();
    NextSupplyScanTime = NextRetreatRouteTime = 0.0;
    if (Flank.bActive) EndUnrealFlank();
    ClearUnrealWeaponScavenging();
    if (GetPawn() != Body) return false;
    RetreatUntil = Now + RetreatSeconds;
    return true;
}

bool ARedFactionAIController::StartUnrealRetreat()
{
    using namespace RedFactionAIPathGridPrivate;
    const TWeakObjectPtr<APawn> Body = GetPawn();
    auto* Paths = URedFactionPathGridSubsystem::Find(this);
    if (!IsUnrealInvestigationPawnAvailable(Body.Get()) || !Paths || Flank.bActive || Evasion.bActive) return false;
    const auto* Character = Cast<ARedFactionBrowserCharacter>(Body.Get());
    const APawn* Target = Character ? Character->GetAltAICombatTarget() : nullptr;
    const double Now = GetWorld()->GetTimeSeconds();
    const TSharedPtr<const FRedFactionPathGrid> Grid = Paths->Request();
    if (!Grid || Now < NextRetreatRouteTime || !IsEligibleUnrealCombatTarget(Target)) return false;
    NextRetreatRouteTime = Now + 2.0;
    if (Character->HasVisibleAltAICombatTarget()) RetreatThreat = Character->GetAltAICombatTargetLocation();

    const FVector Feet = Body->GetNavAgentLocation();
    const FVector Chest(0, 0, Body->GetActorLocation().Z - Feet.Z + 20.0);
    const double Distance = FVector::Dist2D(Feet, RetreatThreat);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIRetreat), true, Body.Get());
    for (TActorIterator<APawn> Iterator(GetWorld()); Iterator; ++Iterator) Query.AddIgnoredActor(*Iterator);
    FRedFactionPathGrid::FReach Reach;
    Grid->FindReach(Paths->FindStart(*Grid, Feet), RetreatMaximumCost, Reach, [&](const int32 Node)
    {
        // Going towards the enemy costs most.
        const double Near = FVector::Dist2D(Grid->Nodes[Node].Location, RetreatThreat);
        return Near < 400.0 ? 12.0f : Near < Distance ? 3.0f : 1.0f;
    });
    TArray<TPair<float, int32>> Places;
    for (const int32 Node : Reach.Order)
    {
        const double Away = FVector::Dist2D(Grid->Nodes[Node].Location, RetreatThreat);
        if (Reach.Previous[Node] == INDEX_NONE || Reach.Length[Node] < 700.0f || Away < Distance + 200.0) continue;
        Places.Emplace(FMath::Abs(Reach.Cost[Node] - RetreatWalk) - static_cast<float>(Away) * 0.5f, Node);
    }
    Places.Sort([](const auto& Left, const auto& Right) { return Left.Key < Right.Key; });
    int32 Goal = INDEX_NONE;
    for (int32 Index = 0; Index < Places.Num() && Index < 40 && Goal == INDEX_NONE; ++Index)
    {
        // Compare places in different parts of the level, not forty neighbours.
        const int32 Node = Places[Index * FMath::Max(Places.Num() / 40, 1)].Value;
        if (GetWorld()->LineTraceTestByChannel(RetreatThreat, Grid->Nodes[Node].Location + Chest, ECC_Visibility, Query)) Goal = Node;
    }
    if (Goal == INDEX_NONE) return false;
    TArray<FVector> Points = SimplifyRoute(GetWorld(), *Grid, Reach, Goal, Feet);
    if (Points.IsEmpty()) return false;

    ClearUnrealCoverMove();
    ClearUnrealWeaponScavenging();
    ClearUnrealInvestigation();
    ClearUnrealSearch();
    if (!Body.IsValid() || GetPawn() != Body.Get() || !IsUnrealInvestigationPawnAvailable(Body.Get()) || Flank.bActive) return false;
    Flank.Target = Target;
    Flank.ThreatLocation = RetreatThreat;
    Flank.Points = MoveTemp(Points);
    Flank.Deadline = Now + RetreatSeconds;
    Flank.bActive = Flank.bRetreat = true;
    return MoveUnrealFlank();
}
