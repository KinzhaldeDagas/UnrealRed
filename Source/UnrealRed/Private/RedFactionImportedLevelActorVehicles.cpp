#include "RedFactionImportedLevelActor.h"

#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCampaign.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionVehicleActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionVehicles, Log, All);

namespace RedFactionLevelVehiclesPrivate
{
    // Vehicles that came along from another level have no entity here.
    constexpr int64 FirstVisitorUid = 0x7F000000;

    FString ReadTable(const UObject* World, const TCHAR* Name)
    {
        const UGameInstance* Instance = UGameplayStatics::GetGameInstance(World);
        auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        TArray<uint8> Bytes;
        FString Error, Table;
        if (Install && Install->ReadVirtualFileBytes(Name, Bytes, Error))
            for (const uint8 Letter : Bytes) Table.AppendChar(static_cast<TCHAR>(Letter));
        return Table;
    }
}

ARedFactionVehicleActor* ARedFactionImportedLevelActor::SpawnImportedVehicle(const FString& ClassName, const int64 Uid,
    const int32 Index, const FTransform& Place, const float Life, const int32 Friendliness, const FString& Weapon)
{
    using namespace RedFactionLevelVehiclesPrivate;
    const FString Entities = ReadTable(this, TEXT("entity.tbl"));
    const FString Weapons = ReadTable(this, TEXT("weapons.tbl"));
    FRedFactionVehicleClass Class;
    if (!ARedFactionVehicleActor::ReadClass(Entities, ClassName, Class))
    {
        UE_LOG(LogRedFactionVehicles, Warning, TEXT("entity.tbl has no vehicle %s"), *ClassName);
        return nullptr;
    }
    FRedFactionVehicleWeapon Primary, Secondary;
    ARedFactionVehicleActor::ReadWeapon(Weapons, Class.bTurret && !Weapon.IsEmpty() ? Weapon : Class.PrimaryWeapon, Primary);
    ARedFactionVehicleActor::ReadWeapon(Weapons, Class.SecondaryWeapon, Secondary);
    FString Error;
    FRedFactionMeshAsset Model;
    if (!URedFactionImportLibrary::LoadVirtualMesh(this, Class.MeshFilename, Model, Error))
    {
        UE_LOG(LogRedFactionVehicles, Warning, TEXT("%s: %s"), *ClassName, *Error);
        return nullptr;
    }
    auto* Vehicle = GetWorld()->SpawnActorDeferred<ARedFactionVehicleActor>(ARedFactionVehicleActor::StaticClass(), Place, this,
        nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Vehicle) return nullptr;
    Vehicle->VirtualMeshFileName = Class.MeshFilename;
    Vehicle->bImportOnBeginPlay = false;
    // The spheres are springs, far smaller than the hull.
    Vehicle->bPreferDecodedCollisionSpheres = false;
    Vehicle->Tags.Add(FName(*ClassName));
    UGameplayStatics::FinishSpawningActor(Vehicle, Place);

    FRedFactionClutterClassDefinition Definition;
    Definition.ClassName = ClassName;
    Definition.MeshFilename = Class.MeshFilename;
    Definition.MaterialName = TEXT("metal");
    Definition.Life = Class.Life;
    Definition.DamageTypeFactors = Class.DamageTypeFactors;
    Definition.ExplodeAnimationName = Class.ExplodeAnimation;
    Definition.ExplodeAnimationRadius = Class.ExplodeRadius;
    Definition.ExplodeDamage = 0.0f;
    Definition.bCollideWeapon = Definition.bCollideObject = true;
    FRedFactionClutterClassDefinition Wreck;
    Wreck.ClassName = ClassName;
    Wreck.MeshFilename = Class.CorpseFilename;
    Wreck.bCollideWeapon = Wreck.bCollideObject = true;
    const bool bWreck = Class.bTurret && !Class.CorpseFilename.IsEmpty();
    if (bWreck) Definition.CorpseClassName = ClassName;
    if (!Vehicle->ConfigureDecodedClutter(Index, Uid, Definition, bWreck ? &Wreck : nullptr, Life > 0.0f ? FMath::Min(Life, Class.Life) : Class.Life,
            false, Definition.MeshFilename, INDEX_NONE, Error) ||
        !Vehicle->BuildFromDecodedMeshAsset(Model, Error))
    {
        UE_LOG(LogRedFactionVehicles, Warning, TEXT("%s uid=%lld was not built: %s"), *ClassName, static_cast<long long>(Uid), *Error);
        Vehicle->Destroy();
        return nullptr;
    }
    Vehicle->Configure(Class, Primary, Secondary, Model, Friendliness);
    Vehicle->PlaceFrame(Place.GetLocation(), Place.GetRotation());
    SpawnedClutterActors.Add(Vehicle);
    RegisterImportedClutterCommonObject(Vehicle);
    return Vehicle;
}

void ARedFactionImportedLevelActor::SpawnImportedVehicles()
{
    if (!GetWorld() || !HasAuthority() || GetNetMode() != NM_Standalone) return;
    int32 Count = 0;
    for (int32 Index = 0; Index < ImportedLevel.Entities.Num(); ++Index)
    {
        const FRedFactionLevelEntity Entity = ImportedLevel.Entities[Index];
        if (!ARedFactionVehicleActor::IsVehicleClass(Entity.ClassName) || Entity.Position.ContainsNaN() ||
            Entity.Orientation.Rotation.ContainsNaN()) continue;
        const FImportedClutterCommonObject* Former = ImportedClutterCommonObjects.Find(Entity.EntityUid);
        if (Former && Former->LevelGeneration == GetImportedLevelGeneration() && (Former->bRetired || Former->bPendingRemoval)) continue;
        ARedFactionVehicleActor* Vehicle = SpawnImportedVehicle(Entity.ClassName, Entity.EntityUid, ImportedLevel.Clutters.Num() + Index,
            FTransform(Entity.Orientation.Rotation, Entity.Position) * GetActorTransform(), static_cast<float>(Entity.Life), Entity.FriendlinessCode, Entity.PrimaryWeapon);
        if (!Vehicle) continue;
        Vehicle->SetOccupied(Entity.bInitialRuntimeAIEnabled);
        FRedFactionMissionOrder Route;
        if (FillImportedWaypoints(Entity.WaypointListName, Entity.WaypointMethod, Route)) Vehicle->GiveOrder(MoveTemp(Route));
        if (const bool* Protected = MissionCommonProtectionOverrides.Find(Entity.EntityUid)) SetImportedActorProtection(Vehicle, *Protected);
        const bool* Inactive = MissionCommonInactiveOverrides.Find(Entity.EntityUid);
        if (Inactive || Entity.bInitialInactive) SetImportedActorInactive(Vehicle, Inactive ? *Inactive : Entity.bInitialInactive);
        ++Count;
        UE_LOG(LogRedFactionVehicles, Log, TEXT("%s: %s uid=%lld friendliness=%d occupied=%d hidden=%d"), *ImportedLevel.LogicalFileName, *Entity.ClassName,
            static_cast<long long>(Entity.EntityUid), Entity.FriendlinessCode, Vehicle->IsOccupied(), Vehicle->IsMissionInactive());
    }
    if (Count > 0) UE_LOG(LogRedFactionVehicles, Log, TEXT("Placed %d vehicles in %s"), Count, *ImportedLevel.LogicalFileName);
}

ARedFactionVehicleActor* ARedFactionImportedLevelActor::FindImportedVehicle(const int64 Uid) const
{
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
        if (auto* Vehicle = Cast<ARedFactionVehicleActor>(Actor); IsValid(Vehicle) && Vehicle->GetSourceClutterUid() == Uid) return Vehicle;
    return nullptr;
}

ARedFactionVehicleActor* ARedFactionImportedLevelActor::FindUsableVehicle(const FVector& Eye, const FVector& Direction) const
{
    ARedFactionVehicleActor* Best = nullptr;
    double BestDistance = TNumericLimits<double>::Max();
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
    {
        auto* Vehicle = Cast<ARedFactionVehicleActor>(Actor);
        if (!IsValid(Vehicle) || Vehicle->IsClutterDestroyed() || Vehicle->IsMissionInactive() || Vehicle->GetRider() ||
            // Next to a friendly driver there is a gun to man.
            ((Vehicle->IsOccupied() || Vehicle->GetDriver()) && !(Vehicle->HasGunnerSeat() && Vehicle->GetFriendliness() != 0))) continue;
        const FVector Middle = Vehicle->GetFrame().TransformPosition(Vehicle->GetModelBox().GetCenter());
        const FVector Local = Vehicle->GetFrame().InverseTransformPosition(Eye);
        const double ToHull = FMath::Sqrt(Vehicle->GetModelBox().ComputeSquaredDistanceToPoint(Local));
        const double Distance = FVector::Dist(Eye, Middle);
        if (Distance > Vehicle->GetVehicleClass().UseRadius || ToHull > 220.0 || Distance >= BestDistance ||
            (ToHull > 120.0 && FVector::DotProduct((Middle - Eye).GetSafeNormal(), Direction) < 0.5)) continue;
        BestDistance = Distance;
        Best = Vehicle;
    }
    return Best;
}

void ARedFactionImportedLevelActor::DispatchImportedVehicleEvents(const ERedFactionLevelEventKind Kind)
{
    const int64 Generation = GetImportedLevelGeneration();
    for (int32 Index = 0; Index < ImportedLevel.Events.Num(); ++Index)
    {
        if (ImportedLevel.Events[Index].Kind != Kind || RemovedImportedEventUids.Contains(ImportedLevel.Events[Index].EventUid)) continue;
        DispatchImportedMissionEventFromUpdate(Index);
        if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return;
    }
}

bool ARedFactionImportedLevelActor::MayLeaveImportedVehicle()
{
    const int64 Generation = GetImportedLevelGeneration();
    DispatchImportedVehicleEvents(ERedFactionLevelEventKind::WhenTryExitVehicle);
    if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return false;
    return !ImportedLevel.Events.ContainsByPredicate([this](const FRedFactionLevelEvent& Event)
    {
        const bool* Set = MissionSwitches.Find(Event.EventUid);
        return Event.Kind == ERedFactionLevelEventKind::NeverLeaveVehicle && Set && *Set;
    });
}

bool ARedFactionImportedLevelActor::BoardImportedVehicle(ARedFactionBrowserCharacter& Player, ARedFactionVehicleActor& Vehicle)
{
    if (!Player.EnterVehicle(Vehicle)) return false;
    if (Vehicle.IsTurret()) return true;
    DispatchImportedVehicleEvents(ERedFactionLevelEventKind::WhenEnterVehicle);
    return true;
}

void ARedFactionImportedLevelActor::BringImportedVehicle(ARedFactionBrowserCharacter& Player, const FString& ClassName, const float Life)
{
    using namespace RedFactionLevelVehiclesPrivate;
    // The next level often has the same one waiting where the player arrives.
    ARedFactionVehicleActor* Vehicle = nullptr;
    double Nearest = 1500.0;
    int32 Visitors = 0;
    SeatImportedVehicleCrews();
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
    {
        auto* Candidate = Cast<ARedFactionVehicleActor>(Actor);
        if (!IsValid(Candidate)) continue;
        if (Candidate->GetSourceClutterUid() >= FirstVisitorUid) ++Visitors;
        if (Candidate->GetVehicleClass().ClassName.Equals(ClassName, ESearchCase::IgnoreCase) && !Candidate->IsClutterDestroyed() &&
            !Candidate->IsMissionInactive() && !Candidate->GetRider() && (!Candidate->IsOccupied() || Candidate->GetDriver()))
        {
            const double Distance = FVector::Dist(Candidate->GetFrame().GetLocation(), Player.GetActorLocation());
            if (Distance >= Nearest) continue;
            Nearest = Distance;
            Vehicle = Candidate;
        }
    }
    if (!Vehicle)
        Vehicle = SpawnImportedVehicle(ClassName, FirstVisitorUid + Visitors, ImportedLevel.Clutters.Num() + ImportedLevel.Entities.Num() + Visitors,
            FTransform(Player.GetActorRotation(), Player.GetActorLocation()), Life, 2);
    // One from a saved game is where the player sat in it.
    else if (Nearest > 400.0) Vehicle->PlaceFrame(Player.GetActorLocation(), Player.GetActorQuat());
    if (!Vehicle) return;
    if (Life > 0.0f) Vehicle->RestoreLife(Life);
    const bool bIn = Player.EnterVehicle(*Vehicle);
    UE_LOG(LogRedFactionVehicles, Log, TEXT("%s came along into %s: %d"), *ClassName, *ImportedLevel.LogicalFileName, bIn);
}

void ARedFactionImportedLevelActor::CaptureVehicleMemory(FRedFactionLevelMemory& Out) const
{
    for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
    {
        if (!ARedFactionVehicleActor::IsVehicleClass(Entity.ClassName)) continue;
        FRedFactionVehicleMemory& Memory = Out.Vehicles.AddDefaulted_GetRef();
        Memory.Uid = Entity.EntityUid;
        const ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Entity.EntityUid);
        Memory.bGone = !Vehicle || Vehicle->IsClutterDestroyed();
        if (Memory.bGone) continue;
        Memory.Location = Vehicle->GetFrame().GetLocation();
        Memory.Rotation = Vehicle->GetFrame().GetRotation();
        Memory.Life = Vehicle->GetCurrentClutterLife();
        Memory.Friendliness = Vehicle->GetFriendliness();
        Memory.bRidden = Vehicle->GetRider() && !Vehicle->IsTurret();
        Memory.bPhysicsOff = Vehicle->IsPhysicsOff();
        Memory.bHeadlamps = Vehicle->AreHeadlampsOn();
        Memory.bDriverLeft = Vehicle->HasDriverLeft();
        if (const FRedFactionMissionOrder& Route = Vehicle->GetOrder(); Route.Kind == ERedFactionMissionOrder::Waypoints)
        {
            Memory.RoutePoints = Route.Points;
            Memory.RouteIndex = Route.PointIndex;
            Memory.RouteStep = Route.PointStep;
            Memory.RouteMethod = static_cast<uint8>(Route.Method);
            Memory.bRouteRun = Route.bRun;
        }
    }
}

void ARedFactionImportedLevelActor::RestoreVehicleMemory(const FRedFactionLevelMemory& Memory)
{
    for (const FRedFactionVehicleMemory& Row : Memory.Vehicles)
    {
        ARedFactionVehicleActor* Vehicle = FindImportedVehicle(Row.Uid);
        if (!Vehicle || Vehicle->GetRider()) continue;
        if (Row.bGone || (Row.bRidden && !bKeepsRiddenVehicle))
        {
            QueueImportedClutterCommonObjectRemoval(Vehicle, 0.0f);
            Vehicle->SetActorHiddenInGame(true);
            Vehicle->SetActorEnableCollision(false);
            SpawnedClutterActors.Remove(Vehicle);
            Vehicle->Destroy();
            continue;
        }
        Vehicle->PlaceFrame(Row.Location, Row.Rotation);
        Vehicle->RestoreLife(Row.Life);
        Vehicle->SetFriendliness(Row.Friendliness);
        Vehicle->SetPhysicsOff(Row.bPhysicsOff);
        Vehicle->SetHeadlamps(Row.bHeadlamps);
        Vehicle->SetDriverLeft(Row.bDriverLeft);
        Vehicle->ClearOrder();
        if (Row.RoutePoints.IsEmpty()) continue;
        FRedFactionMissionOrder Route;
        Route.Kind = ERedFactionMissionOrder::Waypoints;
        Route.Points = Row.RoutePoints;
        Route.PointIndex = Row.RouteIndex;
        Route.PointStep = Row.RouteStep;
        Route.Method = static_cast<ERedFactionWaypointMethod>(FMath::Min<uint8>(Row.RouteMethod, static_cast<uint8>(ERedFactionWaypointMethod::Wander)));
        Route.bRun = Row.bRouteRun;
        Vehicle->GiveOrder(MoveTemp(Route));
    }
}
