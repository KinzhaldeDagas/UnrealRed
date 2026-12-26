#include "RedFactionImportedLevelActor.h"

#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMissionOrder.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionCreatureActor.h"
#include "RedFactionVehicleActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionVehicleOrders, Log, All);

// What the level's movers carry, who sits in its vehicles, and the events that
// act on both.

void ARedFactionImportedLevelActor::ResetImportedRiders()
{
    ImportedRiders.Reset();
    DetachedRiderUids.Reset();
    ImportedRiderGeneration = INDEX_NONE;
    SecondsUntilCrewLook = 0.0f;
}

void ARedFactionImportedLevelActor::UpdateImportedRiders(const float DeltaSeconds)
{
    if (!HasAuthority() || GetNetMode() != NM_Standalone) return;
    const int64 Generation = GetImportedLevelGeneration();
    if (MovingGeometryActor && MovingGeometryActor->AreChildrenBound())
    {
        if (ImportedRiderGeneration != Generation)
        {
            ImportedRiders.Reset();
            ImportedRiderGeneration = Generation;
            for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
                if ((ARedFactionVehicleActor::IsVehicleClass(Entity.ClassName) || ARedFactionCreatureActor::IsCreatureClass(Entity.ClassName)) &&
                    MovingGeometryActor->CarriesObject(Entity.EntityUid))
                    ImportedRiders.Add(Entity.EntityUid).Record = FTransform(Entity.Orientation.Rotation, Entity.Position);
            for (const FRedFactionLevelClutter& Clutter : ImportedLevel.Clutters)
                if (MovingGeometryActor->CarriesObject(Clutter.ClutterUid))
                    ImportedRiders.Add(Clutter.ClutterUid).Record = FTransform(Clutter.Orientation.Rotation, Clutter.Position);
            for (auto& Rider : ImportedRiders) Rider.Value.Pose = Rider.Value.Record;
        }
        for (auto& Rider : ImportedRiders)
        {
            if (DetachedRiderUids.Contains(Rider.Key)) continue;
            FTransform Pose;
            if (!MovingGeometryActor->ComposeRiderPose(Rider.Key, Rider.Value.Record, Pose)) continue;
            ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Rider.Key);
            if (Vehicle) Vehicle->SetCarried(true);
            if (Pose.Equals(Rider.Value.Pose, 0.001)) continue;
            AActor* Actor = Vehicle ? Vehicle : ResolveImportedMissionActor(Rider.Key);
            if (!IsValid(Actor)) continue;
            Rider.Value.Pose = Pose;
            const FTransform World = Pose * GetActorTransform();
            if (Vehicle) Vehicle->PlaceFrame(World.GetLocation(), World.GetRotation());
            else if (auto* Creature = Cast<ARedFactionCreatureActor>(Actor)) Creature->PlaceFrame(World.GetLocation(), World.GetRotation());
            // Placements face +X, models -Y.
            else Actor->SetActorLocationAndRotation(World.GetLocation(), World.GetRotation() * FRotator(0.0, 90.0, 0.0).Quaternion(),
                false, nullptr, ETeleportType::TeleportPhysics);
        }
    }
    if ((SecondsUntilCrewLook -= DeltaSeconds) <= 0.0f)
    {
        SecondsUntilCrewLook = 0.5f;
        SeatImportedVehicleCrews();
    }
}

void ARedFactionImportedLevelActor::SeatImportedVehicleCrews()
{
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
    {
        auto* Vehicle = Cast<ARedFactionVehicleActor>(Actor);
        if (!IsValid(Vehicle) || !Vehicle->HasGunnerSeat() || Vehicle->GetDriver() || Vehicle->HasDriverLeft() ||
            Vehicle->IsClutterDestroyed() || Vehicle->IsMissionInactive() || (Vehicle->GetRider() && !Vehicle->IsRiderGunner())) continue;
        const int64 Uid = Vehicle->GetSourceClutterUid();
        const FRedFactionLevelEntity* Own = ImportedLevel.Entities.FindByPredicate([Uid](const auto& Entity) { return Entity.EntityUid == Uid; });
        if (!Own) continue;
        // The author of the level puts the driver into the jeep. Somebody who
        // only walks past a parked one has nothing to do with it.
        for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
        {
            if (Entity.EntityUid == Uid || ARedFactionVehicleActor::IsVehicleClass(Entity.ClassName) ||
                FVector::Dist(Entity.Position, Own->Position) > 320.0) continue;
            ARedFactionBrowserCharacter* Body = ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid);
            if (!Body || Body->IsCombatDead() || Body->IsMissionInactive()) continue;
            Vehicle->SetDriver(Body);
            break;
        }
    }
}

void ARedFactionImportedLevelActor::DetachImportedRider(const int64 Uid)
{
    DetachedRiderUids.Add(Uid);
    if (ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Uid)) Vehicle->SetCarried(false);
}

bool ARedFactionImportedLevelActor::OrderImportedVehicle(const int64 Uid, FRedFactionMissionOrder&& Order)
{
    ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Uid);
    if (!Vehicle || Vehicle->IsClutterDestroyed()) return false;
    UE_LOG(LogRedFactionVehicleOrders, Verbose, TEXT("Vehicle %lld at %s is on its way: %d points, first %s"), Uid,
        *Vehicle->GetActorLocation().ToCompactString(), Order.Points.Num(), Order.Points.IsEmpty() ? TEXT("-") : *Order.Points[0].ToCompactString());
    Vehicle->GiveOrder(MoveTemp(Order));
    return true;
}

bool ARedFactionImportedLevelActor::FillImportedWaypoints(const FString& ListName, const FString& Method, FRedFactionMissionOrder& Order) const
{
    const FRedFactionWaypointList* List = ImportedLevel.WaypointLists.FindByPredicate(
        [&ListName](const FRedFactionWaypointList& Row) { return Row.Name.Equals(ListName, ESearchCase::IgnoreCase); });
    if (!List || ListName.IsEmpty()) return false;
    Order.Kind = ERedFactionMissionOrder::Waypoints;
    Order.Method = Method.Equals(TEXT("Loop"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::Loop
        : Method.Equals(TEXT("Ping Pong"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::PingPong
        : Method.Equals(TEXT("Wander"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::Wander
        : ERedFactionWaypointMethod::OneWay;
    for (const int32 Index : List->PointIndices)
        if (ImportedLevel.NavigationPoints.IsValidIndex(Index))
            Order.Points.Add(GetActorTransform().TransformPosition(ImportedLevel.NavigationPoints[Index].Position));
    return !Order.Points.IsEmpty();
}

void ARedFactionImportedLevelActor::ApplyImportedObjectEffect(const FRedFactionLevelEvent& Event, const bool bForward)
{
    using EKind = ERedFactionLevelEventKind;
    ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer();
    switch (Event.Kind)
    {
    case EKind::Detach:
        if (bForward) for (const int64 Uid : Event.TargetUids) DetachImportedRider(Uid);
        break;

    case EKind::HeadlampState:
        for (const int64 Uid : Event.TargetUids)
        {
            ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Uid);
            if (!Vehicle || Vehicle->IsClutterDestroyed() || Vehicle->AreHeadlampsOn() == bForward) continue;
            Vehicle->SetHeadlamps(bForward);
            FString Error;
            if (Player) Player->PlayStreamedFoleySoundSetAtLocation(TEXT("Headlamp On"), Vehicle->GetEye(), Error);
        }
        break;

    case EKind::ActivateCapekShield:
        for (const int64 Uid : Event.TargetUids)
            if (ARedFactionBrowserCharacter* Body = ResolveRuntimeCharacterForImportedEntity(Uid)) Body->SetMissionShield(bForward);
        break;

    case EKind::GoUndercover:
        if (auto* Globals = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr)
            Globals->SetNativeUndercover(this, bForward);
        if (Player) Player->WearUndercover(bForward ? (Event.RawState == 1 ? TEXT("parker_sci") : TEXT("parker_suit")) : TEXT(""), true);
        break;

    default:
        break;
    }
}
