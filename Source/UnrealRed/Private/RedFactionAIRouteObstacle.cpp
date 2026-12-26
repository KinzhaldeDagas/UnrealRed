#include "RedFactionAIRouteObstacle.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "RedFactionMovingGeometryActor.h"

namespace
{
constexpr float ObstacleProbeDistance = 60.0f;
constexpr float DoorLifetimeSeconds = 60.0f; // It also ends when the door moves.
constexpr float PropLifetimeSeconds = 10.0f;
constexpr float MaximumWholeBlockerHalfWidth = 150.0f;
constexpr float MaximumWholeDoorHalfWidth = 600.0f; // Only while it is thin.
constexpr int32 MaximumObstacles = 32;
}

URedFactionAltAINavigationFilter::URedFactionAltAINavigationFilter()
{
    FNavigationFilterArea& Blocked = Areas.AddDefaulted_GetRef();
    Blocked.AreaClass = URedFactionNavAreaBlockedRoute::StaticClass();
    Blocked.bIsExcluded = true;
}

ARedFactionAIRouteObstacle::ARedFactionAIRouteObstacle()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.25f;
    SetReplicates(false);
    Box = CreateDefaultSubobject<UBoxComponent>(TEXT("BlockedRoute"));
    SetRootComponent(Box);
    Box->SetMobility(EComponentMobility::Movable);
    Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Box->SetGenerateOverlapEvents(false);
    Box->SetCanEverAffectNavigation(false); // Until Report has given it its size.
    Box->bDynamicObstacle = true;
    Box->SetAreaClassOverride(URedFactionNavAreaBlockedRoute::StaticClass());
}

ARedFactionAIRouteObstacle* ARedFactionAIRouteObstacle::Report(const ACharacter& Body, const FVector& NextRoutePoint)
{
    UWorld* World = Body.GetWorld();
    const UCapsuleComponent* Capsule = Body.GetCapsuleComponent();
    const FVector Start = Body.GetActorLocation() + FVector(0, 0, 3);
    const FVector Direction = (NextRoutePoint - Start).GetSafeNormal2D();
    if (!World || World->bIsTearingDown || !Capsule || Start.ContainsNaN() || Direction.IsNearlyZero()) { return nullptr; }

    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIBlockedRoute), false, &Body);
    if (!World->SweepSingleByChannel(Hit, Start, Start + Direction * ObstacleProbeDistance, FQuat::Identity,
            Capsule->GetCollisionObjectType(), Capsule->GetCollisionShape(), Query,
            FCollisionResponseParams(Capsule->GetCollisionResponseToChannels())))
    {
        return nullptr;
    }
    UPrimitiveComponent* Blocker = Hit.GetComponent();
    if (!Blocker || Cast<APawn>(Hit.GetActor())) { return nullptr; } // Characters move away by themselves.

    const bool bDoor = Cast<ARedFactionMovingGeometryActor>(Hit.GetActor()) != nullptr;
    const float Lifetime = bDoor ? DoorLifetimeSeconds : PropLifetimeSeconds;
    const FBox Local = Blocker->CalcBounds(FTransform::Identity).GetBox();
    const FVector HalfSize = Local.GetExtent() * Blocker->GetComponentScale().GetAbs();
    const bool bCoversBlocker = Local.IsValid && !HalfSize.ContainsNaN() &&
        FMath::Min(HalfSize.X, HalfSize.Y) <= MaximumWholeBlockerHalfWidth &&
        FMath::Max(HalfSize.X, HalfSize.Y) <= (bDoor ? MaximumWholeDoorHalfWidth : MaximumWholeBlockerHalfWidth);
    const FTransform Placement = bCoversBlocker
        ? FTransform(Blocker->GetComponentQuat(), Blocker->GetComponentTransform().TransformPosition(Local.GetCenter()))
        : FTransform(Direction.ToOrientationQuat(),
            Start + Direction * (Capsule->GetScaledCapsuleRadius() + FMath::Max(Hit.Distance, 0.0f) + 20.0f));

    int32 Existing = 0;
    for (TActorIterator<ARedFactionAIRouteObstacle> It(World); It; ++It)
    {
        if (It->IsActorBeingDestroyed()) { continue; }
        ++Existing;
        if (It->Blocker.Get() == Blocker && (It->bCoversBlocker ||
                FVector::DistSquared(It->GetActorLocation(), Placement.GetLocation()) < FMath::Square(60.0)))
        {
            It->SetLifeSpan(Lifetime);
            return *It;
        }
    }
    if (Existing >= MaximumObstacles) { return nullptr; }

    auto* Obstacle = World->SpawnActorDeferred<ARedFactionAIRouteObstacle>(StaticClass(), Placement, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Obstacle) { return nullptr; }
    Obstacle->Blocker = Blocker;
    Obstacle->BlockerTransform = Blocker->GetComponentTransform();
    Obstacle->bCoversBlocker = bCoversBlocker;
    Obstacle->Box->SetBoxExtent(bCoversBlocker ? HalfSize
        : FVector(20.0f, 60.0f, Capsule->GetScaledCapsuleHalfHeight()), false);
    Obstacle->FinishSpawning(Placement);
    Obstacle->Box->SetCanEverAffectNavigation(true);
    Obstacle->SetLifeSpan(Lifetime);
    return Obstacle;
}

void ARedFactionAIRouteObstacle::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const UPrimitiveComponent* Thing = Blocker.Get();
    if (!Thing || !Thing->IsRegistered() || !Thing->IsCollisionEnabled() ||
        !Thing->GetComponentTransform().Equals(BlockerTransform, 5.0f))
    {
        Destroy();
    }
}

void URedFactionPathFollowingComponent::SetAltAIBlockDetection(const bool bEnabled)
{
    if (bAltAIBlockDetection == bEnabled) { return; }
    bAltAIBlockDetection = bEnabled;
    const auto* Defaults = GetDefault<URedFactionPathFollowingComponent>();
    if (bEnabled) { SetBlockDetection(25.0f, 0.25f, 6); }
    else
    {
        SetBlockDetection(Defaults->BlockDetectionDistance, Defaults->BlockDetectionInterval,
            Defaults->BlockDetectionSampleCount);
    }
}

void URedFactionPathFollowingComponent::OnPathFinished(const FPathFollowingResult& Result)
{
    if (bAltAIBlockDetection && Result.Code == EPathFollowingResult::Blocked)
    {
        // The route is gone once observers hear about this, so look first.
        const AController* Controller = Cast<AController>(GetOwner());
        const ACharacter* Body = Controller ? Cast<ACharacter>(Controller->GetPawn()) : nullptr;
        if (Body) { ARedFactionAIRouteObstacle::Report(*Body, GetCurrentTargetLocation()); }
    }
    Super::OnPathFinished(Result);
}
