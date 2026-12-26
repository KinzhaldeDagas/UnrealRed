#include "RedFactionCaptureTheFlag.h"

#include "Engine/World.h"
#include "NavigationSystem.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Null.h"
#include "NavModifierComponent.h"
#include "Navigation/NavLinkProxy.h"
#include "NavMesh/RecastNavMesh.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionPushRegion.h"

// The bases of ctf01, ctf03 and ctf05 are connected by jump pads and drops
// only. The walking map knows neither, so a match adds both for its bots.
namespace RedFactionCTFRoutesPrivate
{
    constexpr double Step = 1.0 / 30.0;
    constexpr double Speed = 600.0, Steering = 630.0; // A bot's run and its air control.
    const FCollisionShape Body = FCollisionShape::MakeCapsule(42.0f, 96.0f);

    bool Sweep(const UWorld& World, const FVector& From, const FVector& To, FHitResult& Hit)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionBotFlight), false);
        FCollisionResponseParams Response;
        Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
        return World.SweepSingleByChannel(Hit, From, To, FQuat::Identity, ECC_Pawn, Body, Query, Response);
    }

    // Flies like a bot that steers to Target; true with the place of landing.
    bool Fly(const UWorld& World, const ARedFactionImportedLevelActor& Level, const FVector& Start, const FVector& Target, FVector& OutLanding)
    {
        const FTransform Frame = Level.GetActorTransform();
        FVector Place = Start, Velocity = FVector::ZeroVector;
        bool bGrounded = true;
        for (double Time = 0.0; Time < 6.0; Time += Step)
        {
            const FVector Local = Frame.InverseTransformPosition(Place);
            const auto* Pad = FindRedFactionJumpPadAtPoint(Level.ImportedLevel.PushRegions, Local);
            const FVector Push = Pad ? Frame.TransformVectorNoScale(ResolveRedFactionJumpPadVelocity(*Pad, Local, false, bGrounded)) : FVector::ZeroVector;
            if (!Push.IsNearlyZero()) Velocity = Push;
            else if (bGrounded) return false;
            else
            {
                Velocity += ARedFactionCaptureTheFlagMatch::GetAirSteering(Target - Place, Velocity, Speed) * Steering * Step;
                Velocity.Z += World.GetGravityZ() * Step;
            }
            bGrounded = false;
            FHitResult Hit;
            const FVector Next = Place + Velocity * Step;
            if (!Sweep(World, Place, Next, Hit)) { Place = Next; continue; }
            if (Hit.bStartPenetrating) return false;
            Place = Hit.Location + Hit.ImpactNormal * 0.5;
            if (Hit.ImpactNormal.Z > 0.7 && Velocity.Z <= 0.0) { OutLanding = Place; return true; }
            Velocity = FVector::VectorPlaneProject(Velocity, Hit.ImpactNormal);
        }
        return false;
    }
}

FVector ARedFactionCaptureTheFlagMatch::GetAirSteering(const FVector& Offset, const FVector& Velocity, const double Speed)
{
    // Slows down in time, so that the flight ends above the target.
    const FVector Flat(Offset.X, Offset.Y, 0.0);
    const FVector Wanted = Flat.GetSafeNormal() * FMath::Min(FMath::Sqrt(1000.0 * Flat.Size()), Speed);
    return ((Wanted - FVector(Velocity.X, Velocity.Y, 0.0)) / 60.0).GetClampedToMaxSize(1.0);
}

void ARedFactionCaptureTheFlagMatch::PrepareBotRoutes()
{
    using namespace RedFactionCTFRoutesPrivate;
    UWorld* World = GetWorld();
    auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    auto* Map = Navigation ? Cast<ARecastNavMesh>(Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
    if (!Map || Navigation->IsNavigationBuildInProgress()) return;
    if (!bDropsReady)
    {
        bDropsReady = true;
        // Settings of the engine that only its configuration files reach otherwise.
        const auto* Property = FindFProperty<FArrayProperty>(ARecastNavMesh::StaticClass(), TEXT("NavLinkJumpConfigs"));
        if (Property && !Map->bGenerateNavLinks)
        {
            TArray<FNavLinkGenerationJumpConfig> Drops;
            // The engine looks for ground at one depth only, so there is a kind per depth.
            const auto Add = [&Drops](const float Length, const float Depth, const float Height)
            {
                FNavLinkGenerationJumpConfig& Drop = Drops.AddDefaulted_GetRef();
                Drop.Name = TEXT("RedFactionDrop");
                Drop.JumpLength = Length;
                Drop.JumpMaxDepth = Depth;
                Drop.JumpHeight = Height;
                Drop.JumpEndsHeightTolerance = 90.0f;
                Drop.DownDirectionAreaClass = UNavArea_Default::StaticClass();
                Drop.UpDirectionAreaClass = nullptr;
            };
            for (float Depth = 130.0f; Depth < 1300.0f; Depth += 160.0f) Add(170.0f, Depth, 20.0f);
            // Over a lip or a gap, with a jump.
            for (float Depth = 130.0f; Depth < 700.0f; Depth += 160.0f)
                for (const float Length : {170.0f, 300.0f}) Add(Length, Depth, 70.0f);
            *Property->ContainerPtrToValuePtr<TArray<FNavLinkGenerationJumpConfig>>(Map) = Drops;
            Map->bGenerateNavLinks = true;
            // The longest routes of ctf06 exceed the usual limit with them.
            if (Map->GetDefaultQueryFilter().IsValid())
                const_cast<FNavigationQueryFilter*>(Map->GetDefaultQueryFilter().Get())->SetMaxSearchNodes(16384);
            Map->RebuildAll();
        }
        return;
    }

    const TArray<FRedFactionLevelPushRegion>& Regions = Level->ImportedLevel.PushRegions;
    while (NextPad < Regions.Num() && (!Regions[NextPad].bEnabled || !(Regions[NextPad].RawFlags & 0x40))) ++NextPad;
    if (NextPad < Regions.Num())
    {
        const FVector Center = Level->GetActorTransform().TransformPosition(Regions[NextPad++].Position);
        // The place to stand on the pad, closest to its middle.
        FVector Start = FVector::ZeroVector;
        double Best = MAX_dbl;
        for (int32 X = -2; X <= 2; ++X)
            for (int32 Y = -2; Y <= 2; ++Y)
            {
                const FVector Above = Center + FVector(X * 50.0, Y * 50.0, 100.0);
                FHitResult Floor;
                if (X * X + Y * Y >= Best || !Sweep(*World, Above, Above - FVector(0, 0, 600), Floor) || Floor.bStartPenetrating ||
                    !Level->IsInsideJumpPad(Floor.Location)) continue;
                Best = X * X + Y * Y;
                Start = Floor.Location + FVector(0, 0, 0.5);
            }
        if (Best == MAX_dbl) return;
        const FVector Feet(0, 0, 96);
        TArray<FVector> Landings;
        for (const double Distance : {0.0, 300.0, 600.0, 1000.0, 1500.0, 2200.0})
            for (int32 Turn = 0; Turn < (Distance > 0.0 ? 16 : 1); ++Turn)
            {
                const FVector Target = Start + FRotator(0, Turn * 22.5, 0).Vector() * Distance;
                FVector Landing;
                FNavLocation OnMap;
                // A flight that ends early counts if steering to its end leads there too.
                FVector Checked;
                if (!Fly(*World, *Level, Start, Target, Landing) ||
                    (Distance > 0.0 && FVector::Dist2D(Landing, Target) > 100.0 &&
                        (!Fly(*World, *Level, Start, Landing, Checked) || FVector::Dist(Checked, Landing) > 150.0)) ||
                    (FMath::Abs(Landing.Z - Start.Z) < 100.0 && FVector::Dist2D(Landing, Start) < 400.0) ||
                    Landings.ContainsByPredicate([&Landing](const FVector& Other) { return FVector::DistSquared(Other, Landing) < FMath::Square(250.0); }) ||
                    !Navigation->ProjectPointToNavigation(Landing - Feet, OnMap, FVector(50, 50, 100))) continue;
                Landings.Add(Landing);
                FNavigationLink& Link = PadLinks.Emplace_GetRef(Start - Feet, OnMap.Location);
                Link.Direction = ENavLinkDirection::LeftToRight;
                Link.SnapRadius = 60.0f;
                Link.bUseSnapHeight = true;
                Link.SnapHeight = 150.0f;
                PadFlights.Emplace(Start - Feet, OnMap.Location);
            }
        return;
    }
    bRoutesReady = true;
    if (!PadLinks.IsEmpty())
    {
        const FTransform Place(PadLinks[0].Left);
        for (FNavigationLink& Link : PadLinks) { Link.Left -= Place.GetLocation(); Link.Right -= Place.GetLocation(); }
        PadRoutes = World->SpawnActorDeferred<ANavLinkProxy>(ANavLinkProxy::StaticClass(), Place, this);
        if (PadRoutes)
        {
            PadRoutes->PointLinks = PadLinks;
            PadRoutes->FinishSpawning(Place);
            UNavigationSystemV1::UpdateActorAndComponentsInNavOctree(*PadRoutes);
        }
    }
    UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_ROUTES pad_flights=%d"), PadLinks.Num());
}

void ARedFactionCaptureTheFlagMatch::RefineRoute(TArray<FVector>& Points) const
{
    // A link begins at the nearest place of the map, which can be beside the pad.
    for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
        for (const TPair<FVector, FVector>& Flight : PadFlights)
            if (FVector::DistSquared(Points[Index], Flight.Key) < FMath::Square(250.0) &&
                FVector::DistSquared(Points[Index + 1], Flight.Value) < FMath::Square(150.0))
            {
                Points[Index] = Flight.Key;
                break;
            }
}

void ARedFactionCaptureTheFlagMatch::CloseRoute(const FVector& Place)
{
    // The engine takes some slots in walls for a way down.
    if (ClosedRoutes.Num() >= 32 || ClosedRoutes.ContainsByPredicate([&Place](const FVector& Other)
        { return FVector::DistSquared(Other, Place) < FMath::Square(80.0); })) return;
    ClosedRoutes.Add(Place);
    FActorSpawnParameters Spawn;
    Spawn.Owner = this;
    AActor* Mark = GetWorld()->SpawnActor<AActor>(Spawn);
    if (!Mark) return;
    auto* Root = NewObject<USceneComponent>(Mark);
    Mark->SetRootComponent(Root);
    Root->RegisterComponent();
    Mark->SetActorLocation(Place);
    auto* Area = NewObject<UNavModifierComponent>(Mark);
    Area->FailsafeExtent = FVector(50.0, 50.0, 100.0);
    Area->AreaClass = UNavArea_Null::StaticClass();
    Mark->AddInstanceComponent(Area);
    Area->RegisterComponent();
    ClosedMarks.Add(Mark);
    UE_LOG(LogRedFactionCTF, Log, TEXT("RF_CTF_ROUTE_CLOSED at=%s"), *Place.ToCompactString());
}
