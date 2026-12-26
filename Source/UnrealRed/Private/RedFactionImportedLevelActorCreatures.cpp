#include "RedFactionImportedLevelActor.h"

#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionCampaign.h"
#include "RedFactionCreatureActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionCreatures, Log, All);

void ARedFactionImportedLevelActor::SpawnImportedCreatures()
{
    if (!GetWorld() || !HasAuthority() || GetNetMode() != NM_Standalone ||
        !ImportedLevel.Entities.ContainsByPredicate([](const auto& Entity) { return ARedFactionCreatureActor::IsCreatureClass(Entity.ClassName); })) return;
    auto* Install = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const auto ReadTable = [Install](const TCHAR* Name)
    {
        TArray<uint8> Bytes;
        FString Error, Table;
        if (Install && Install->ReadVirtualFileBytes(Name, Bytes, Error))
        {
            Table.Reserve(Bytes.Num());
            for (const uint8 Letter : Bytes) Table.AppendChar(static_cast<TCHAR>(Letter));
        }
        return Table;
    };
    const FString Entities = ReadTable(TEXT("entity.tbl"));
    const FString Weapons = ReadTable(TEXT("weapons.tbl"));
    TMap<FString, TSharedPtr<FRedFactionCreatureModel>> Models;
    TMap<FString, FRedFactionVehicleWeapon> KnownWeapons;
    const auto ReadModel = [&](const FString& ClassName) -> TSharedPtr<FRedFactionCreatureModel>
    {
        const FString Key = ClassName.ToLower();
        if (const TSharedPtr<FRedFactionCreatureModel>* Known = Models.Find(Key)) return *Known;
        TSharedPtr<FRedFactionCreatureModel> Model = MakeShared<FRedFactionCreatureModel>();
        FString Error;
        if (!ARedFactionCreatureActor::ReadClass(Entities, ClassName, Model->Class) ||
            !URedFactionImportLibrary::LoadVirtualMesh(this, Model->Class.MeshFilename, Model->Mesh, Error))
        {
            UE_LOG(LogRedFactionCreatures, Warning, TEXT("No %s: %s"), *ClassName, *Error);
            return Models.Add(Key, nullptr);
        }
        Model->bSkinned = Model->Mesh.Bones.Num() > 0 && URedFactionImportLibrary::BuildFaithfulBoneSystem(Model->Mesh, Model->Bones, Error);
        FRedFactionCreatureClass Head;
        if (Model->Class.bTurretHead && ARedFactionCreatureActor::ReadClass(Entities, TEXT("Auto Turret Head"), Head))
        {
            Model->Class.PrimaryWeapon = Head.PrimaryWeapon;
            URedFactionImportLibrary::LoadVirtualMesh(this, Head.MeshFilename, Model->Head, Error);
        }
        return Models.Add(Key, Model);
    };
    const auto ReadWeapon = [&](const FString& Placed, const FString& Usual, const bool bTurretHead)
    {
        // An empty line leaves the weapon of the class; "none" takes it away.
        const FString Name = bTurretHead || Placed.IsEmpty() ? Usual : Placed;
        if (Name.IsEmpty() || Name.Equals(TEXT("none"), ESearchCase::IgnoreCase)) return FRedFactionVehicleWeapon();
        if (const FRedFactionVehicleWeapon* Known = KnownWeapons.Find(Name)) return *Known;
        FRedFactionVehicleWeapon Weapon;
        // One creature asks for a weapon the game never had.
        if (!ARedFactionVehicleActor::ReadWeapon(Weapons, Name, Weapon)) ARedFactionVehicleActor::ReadWeapon(Weapons, Usual, Weapon);
        return KnownWeapons.Add(Name, Weapon);
    };

    int32 Count = 0;
    for (int32 Index = 0; Index < ImportedLevel.Entities.Num(); ++Index)
    {
        const FRedFactionLevelEntity Entity = ImportedLevel.Entities[Index];
        if (!ARedFactionCreatureActor::IsCreatureClass(Entity.ClassName) || Entity.Position.ContainsNaN() ||
            Entity.Orientation.Rotation.ContainsNaN()) continue;
        const FImportedClutterCommonObject* Former = ImportedClutterCommonObjects.Find(Entity.EntityUid);
        if (Former && Former->LevelGeneration == GetImportedLevelGeneration() && (Former->bRetired || Former->bPendingRemoval)) continue;
        const TSharedPtr<FRedFactionCreatureModel> Model = ReadModel(Entity.ClassName);
        if (!Model.IsValid()) continue;
        const FRedFactionCreatureClass& Class = Model->Class;
        const FTransform Place = FTransform(Entity.Orientation.Rotation, Entity.Position) * GetActorTransform();
        auto* Creature = GetWorld()->SpawnActorDeferred<ARedFactionCreatureActor>(ARedFactionCreatureActor::StaticClass(), Place, this,
            nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Creature) continue;
        Creature->VirtualMeshFileName = Class.MeshFilename;
        Creature->bImportOnBeginPlay = false;
        Creature->bPreferDecodedCollisionSpheres = true;
        // The drawn shape does not follow the bones, so it stops no shots.
        Creature->bCreateCollision = Class.bCollides && (Model->Mesh.CollisionSpheres.Num() > 0 || Class.bTurretHead);
        Creature->Tags.Add(FName(*Class.ClassName));
        UGameplayStatics::FinishSpawningActor(Creature, Place);

        const bool bDead = Entity.Life == 0.0f;
        FRedFactionClutterClassDefinition Definition;
        Definition.ClassName = Class.ClassName;
        Definition.MeshFilename = Class.MeshFilename;
        Definition.MaterialName = Class.MaterialName.IsEmpty() ? TEXT("metal") : Class.MaterialName;
        Definition.Life = Entity.Life > 0.0f ? Entity.Life : Class.Life;
        Definition.DamageTypeFactors = Class.DamageTypeFactors;
        Definition.Skins = Class.Skins;
        Definition.ExplodeAnimationName = Class.ExplodeAnimation;
        Definition.ExplodeAnimationRadius = Class.ExplodeRadius;
        Definition.ExplodeDamage = 0.0f;
        Definition.bCollideWeapon = Class.bCollides;
        Definition.bCollideObject = Class.bCollidesWithPlayer;
        const int32 Skin = Class.Skins.IndexOfByPredicate([&Entity](const auto& Row) { return Row.SkinName.Equals(Entity.SkinName, ESearchCase::IgnoreCase); });
        FString Error;
        if (!Creature->ConfigureDecodedClutter(ImportedLevel.Clutters.Num() + Index, Entity.EntityUid, Definition, nullptr, Definition.Life,
                false, Definition.MeshFilename, Skin, Error) ||
            !Creature->BuildFromDecodedMeshAsset(Model->Mesh, Error))
        {
            UE_LOG(LogRedFactionCreatures, Warning, TEXT("%s uid=%lld was not built: %s"), *Class.ClassName, static_cast<long long>(Entity.EntityUid), *Error);
            Creature->Destroy();
            continue;
        }
        const int32 Mode = Entity.RawAIModeOption;
        Creature->Configure(Model.ToSharedRef(), ReadWeapon(Entity.PrimaryWeapon, Class.PrimaryWeapon, Class.bTurretHead),
            ReadWeapon(Entity.SecondaryWeapon, Class.SecondaryWeapon, false), ReadWeapon(FString(), Class.MeleeWeapon, false),
            Entity.FriendlinessCode, Mode, static_cast<float>(Entity.FieldOfViewDegrees));
        Creature->PlaceFrame(Place.GetLocation(), Place.GetRotation());
        SpawnedClutterActors.Add(Creature);
        RegisterImportedClutterCommonObject(Creature);
        FRedFactionMissionOrder Route;
        if (Mode == 2 && FillImportedWaypoints(Entity.WaypointListName, Entity.WaypointMethod, Route))
        {
            Route.bRun = Entity.bRunsWaypoints;
            Creature->GiveOrder(MoveTemp(Route));
        }
        if (!Entity.StateAnimation.IsEmpty() && !Entity.StateAnimation.Equals(TEXT("none"), ESearchCase::IgnoreCase))
            Creature->PlayMissionAnimation(Entity.StateAnimation, false, FString(), false);
        if (bDead) Creature->LieDead();
        if (const bool* Protected = MissionCommonProtectionOverrides.Find(Entity.EntityUid)) SetImportedActorProtection(Creature, *Protected);
        const bool* Inactive = MissionCommonInactiveOverrides.Find(Entity.EntityUid);
        if (Inactive || Entity.bInitialInactive) SetImportedActorInactive(Creature, Inactive ? *Inactive : Entity.bInitialInactive);
        ++Count;
        UE_LOG(LogRedFactionCreatures, Log, TEXT("%s: %s uid=%lld friendliness=%d mode=%d hidden=%d state=%s"), *ImportedLevel.LogicalFileName,
            *Class.ClassName, static_cast<long long>(Entity.EntityUid), Entity.FriendlinessCode, Mode, Creature->IsMissionInactive(), *Entity.StateAnimation);
    }
    if (Count > 0) UE_LOG(LogRedFactionCreatures, Log, TEXT("Placed %d creatures and turrets in %s"), Count, *ImportedLevel.LogicalFileName);
}

ARedFactionCreatureActor* ARedFactionImportedLevelActor::FindImportedCreature(const int64 Uid) const
{
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
        if (auto* Creature = Cast<ARedFactionCreatureActor>(Actor); IsValid(Creature) && Creature->GetSourceClutterUid() == Uid) return Creature;
    return nullptr;
}

bool ARedFactionImportedLevelActor::FindLiquidSurface(const FVector& WorldPoint, double& OutSurface) const
{
    int32 Room = INDEX_NONE;
    if (!FindImportedGeometryRoom(WorldPoint, Room) || !ImportedLevel.Rooms.IsValidIndex(Room) || !ImportedLevel.Rooms[Room].bLiquidRoom) return false;
    OutSurface = GetActorLocation().Z + ImportedLevel.Rooms[Room].BoundsMin.Z + ImportedLevel.Rooms[Room].LiquidDepth;
    return WorldPoint.Z < OutSurface;
}

bool ARedFactionImportedLevelActor::FindImportedRoute(const FVector& From, const FVector& To, const float Radius, TArray<FVector>& OutPoints) const
{
    OutPoints.Reset();
    const TArray<FRedFactionNavigationPoint>& Points = ImportedLevel.NavigationPoints;
    const FTransform Frame = GetActorTransform();
    FCollisionQueryParams Params(TEXT("RedFactionRoute"), false, this);
    Params.ClearIgnoredSourceObjects();
    // The nearest point that can be reached from there without a detour.
    const auto Enter = [&](const FVector& Place)
    {
        TArray<TPair<double, int32>> Near;
        for (int32 Index = 0; Index < Points.Num(); ++Index)
            Near.Emplace(FVector::DistSquared(Place, Frame.TransformPosition(Points[Index].Position)), Index);
        Near.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
        for (int32 Index = 0; Index < FMath::Min(Near.Num(), 8); ++Index)
        {
            const FVector Point = Frame.TransformPosition(Points[Near[Index].Value].Position);
            FHitResult Hit;
            // Only the level itself blocks the way; everything else moves.
            if (!GetWorld()->SweepSingleByObjectType(Hit, Place, Point, FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldStatic),
                    FCollisionShape::MakeSphere(FMath::Max(Radius * 0.5f, 5.0f)))) return Near[Index].Value;
        }
        return static_cast<int32>(INDEX_NONE);
    };
    const int32 Start = Enter(From);
    const int32 Goal = Start == INDEX_NONE ? INDEX_NONE : Enter(To);
    if (Goal == INDEX_NONE) return false;
    TArray<double> Cost;
    TArray<int32> Before;
    TBitArray<> Done(false, Points.Num());
    Cost.Init(TNumericLimits<double>::Max(), Points.Num());
    Before.Init(INDEX_NONE, Points.Num());
    Cost[Start] = 0.0;
    TArray<TPair<double, int32>> Open;
    const auto Cheaper = [](const auto& A, const auto& B) { return A.Key < B.Key; };
    Open.HeapPush(TPair<double, int32>(0.0, Start), Cheaper);
    while (!Open.IsEmpty())
    {
        TPair<double, int32> Next;
        Open.HeapPop(Next, Cheaper);
        if (Done[Next.Value]) continue;
        Done[Next.Value] = true;
        if (Next.Value == Goal) break;
        for (const int32 Link : Points[Next.Value].LinkedPointIndices)
        {
            if (!Points.IsValidIndex(Link) || Done[Link]) continue;
            const double Total = Cost[Next.Value] + FVector::Dist(Points[Next.Value].Position, Points[Link].Position);
            if (Total >= Cost[Link]) continue;
            Cost[Link] = Total;
            Before[Link] = Next.Value;
            Open.HeapPush(TPair<double, int32>(Total, Link), Cheaper);
        }
    }
    if (!Done[Goal]) return false;
    for (int32 Index = Goal; Index != INDEX_NONE; Index = Before[Index]) OutPoints.Insert(Frame.TransformPosition(Points[Index].Position), 0);
    OutPoints.Add(To);
    return true;
}

void ARedFactionImportedLevelActor::CaptureCreatureMemory(FRedFactionLevelMemory& Out) const
{
    for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
    {
        if (!ARedFactionCreatureActor::IsCreatureClass(Entity.ClassName)) continue;
        FRedFactionVehicleMemory& Memory = Out.Creatures.AddDefaulted_GetRef();
        Memory.Uid = Entity.EntityUid;
        const ARedFactionCreatureActor* Creature = FindImportedCreature(Entity.EntityUid);
        Memory.bGone = !Creature || (Creature->IsClutterDestroyed() && !Creature->LeavesBody());
        if (Memory.bGone) continue;
        Memory.bBody = Creature->IsClutterDestroyed();
        Memory.Location = Creature->GetFrame().GetLocation();
        Memory.Rotation = Creature->GetFrame().GetRotation();
        Memory.Life = Creature->GetCurrentClutterLife();
        Memory.Friendliness = Creature->GetFriendliness();
        Memory.Mode = Creature->GetMode();
        if (const FRedFactionMissionOrder& Route = Creature->GetOrder(); Route.Kind == ERedFactionMissionOrder::Waypoints)
        {
            Memory.RoutePoints = Route.Points;
            Memory.RouteIndex = Route.PointIndex;
            Memory.RouteStep = Route.PointStep;
            Memory.RouteMethod = static_cast<uint8>(Route.Method);
            Memory.bRouteRun = Route.bRun;
        }
    }
}

void ARedFactionImportedLevelActor::RestoreCreatureMemory(const FRedFactionLevelMemory& Memory)
{
    for (const FRedFactionVehicleMemory& Row : Memory.Creatures)
    {
        ARedFactionCreatureActor* Creature = FindImportedCreature(Row.Uid);
        if (!Creature) continue;
        if (Row.bGone)
        {
            QueueImportedClutterCommonObjectRemoval(Creature, 0.0f);
            Creature->SetActorHiddenInGame(true);
            Creature->SetActorEnableCollision(false);
            SpawnedClutterActors.Remove(Creature);
            Creature->Destroy();
            continue;
        }
        Creature->PlaceFrame(Row.Location, Row.Rotation);
        if (Row.bBody)
        {
            QueueImportedClutterCommonObjectRemoval(Creature, 0.0f);
            Creature->LieDead();
            continue;
        }
        Creature->RestoreLife(Row.Life);
        Creature->SetMode(Row.Mode);
        Creature->SetFriendliness(Row.Friendliness);
        if (Row.RoutePoints.IsEmpty()) continue;
        FRedFactionMissionOrder Route;
        Route.Kind = ERedFactionMissionOrder::Waypoints;
        Route.Points = Row.RoutePoints;
        Route.PointIndex = Row.RouteIndex;
        Route.PointStep = Row.RouteStep;
        Route.Method = static_cast<ERedFactionWaypointMethod>(FMath::Min<uint8>(Row.RouteMethod, static_cast<uint8>(ERedFactionWaypointMethod::Wander)));
        Route.bRun = Row.bRouteRun;
        Creature->GiveOrder(MoveTemp(Route));
    }
}
