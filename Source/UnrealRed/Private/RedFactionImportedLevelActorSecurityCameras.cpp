#include "RedFactionImportedLevelActor.h"

#include "Kismet/GameplayStatics.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionSecurityCameraActor.h"
#include "RedFactionSecurityMonitorComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionSecurityCameras, Log, All);

namespace RedFactionSecurityCamerasPrivate
{
    constexpr float DefaultLife = 10.0f;
    constexpr double UndercoverDistance = 400.0;
    constexpr double MonitorUseDistance = 250.0;
}

ARedFactionSecurityCameraActor* ARedFactionImportedLevelActor::FindImportedSecurityCamera(const int64 EntityUid) const
{
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
    {
        auto* Camera = Cast<ARedFactionSecurityCameraActor>(Actor);
        if (IsValid(Camera) && Camera->GetSourceClutterUid() == EntityUid) return Camera;
    }
    return nullptr;
}

void ARedFactionImportedLevelActor::SpawnImportedSecurityCameras()
{
    using namespace RedFactionSecurityCamerasPrivate;
    if (!GetWorld() || !HasAuthority() || GetNetMode() != NM_Standalone) return;

    // entity.tbl gives camera1 and camera2 the same model and the same death.
    FRedFactionClutterClassDefinition Definition;
    Definition.MeshFilename = TEXT("camera1.V3D");
    Definition.MaterialName = TEXT("metal");
    Definition.ExplodeAnimationName = TEXT("yellboom_metal");
    Definition.ExplodeAnimationRadius = 0.4f;
    Definition.ExplodeDamage = 0.0f;
    Definition.bCollideWeapon = Definition.bCollideObject = true;

    FRedFactionMeshAsset Model;
    bool bModelLoaded = false;
    int32 Count = 0;
    for (int32 Index = 0; Index < ImportedLevel.Entities.Num(); ++Index)
    {
        const FRedFactionLevelEntity& Entity = ImportedLevel.Entities[Index];
        if (!ARedFactionSecurityCameraActor::IsCameraClass(Entity.ClassName) || Entity.Position.ContainsNaN() ||
            Entity.Orientation.Rotation.ContainsNaN()) continue;
        // Building the objects again does not repair a camera that was shot.
        const FImportedClutterCommonObject* Former = ImportedClutterCommonObjects.Find(Entity.EntityUid);
        if (Former && Former->LevelGeneration == GetImportedLevelGeneration() &&
            (Former->bRetired || Former->bPendingRemoval)) continue;

        FString Error;
        if (!bModelLoaded && !URedFactionImportLibrary::LoadVirtualMesh(this, Definition.MeshFilename, Model, Error))
        {
            UE_LOG(LogRedFactionSecurityCameras, Warning, TEXT("The security camera model is not available: %s"), *Error);
            return;
        }
        bModelLoaded = true;

        const FTransform Start(Entity.Orientation.Rotation, Entity.Position);
        auto* Camera = GetWorld()->SpawnActorDeferred<ARedFactionSecurityCameraActor>(
            ARedFactionSecurityCameraActor::StaticClass(), Start, this, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Camera) continue;
        Camera->VirtualMeshFileName = Definition.MeshFilename;
        Camera->bImportOnBeginPlay = false;
        Camera->bPreferDecodedCollisionSpheres = true;
        Camera->Tags.Add(FName(*Entity.ClassName));
        UGameplayStatics::FinishSpawningActor(Camera, Start);
        Camera->Place(Entity, GetActorTransform());

        Definition.ClassName = Entity.ClassName;
        Definition.Life = Entity.Life > 0 ? float(Entity.Life) : DefaultLife;
        // The numbers behind the last clutter object belong to the entities.
        if (!Camera->ConfigureDecodedClutter(ImportedLevel.Clutters.Num() + Index, Entity.EntityUid, Definition, nullptr,
                Definition.Life, false, Definition.MeshFilename, INDEX_NONE, Error) ||
            !Camera->BuildFromDecodedMeshAsset(Model, Error))
        {
            UE_LOG(LogRedFactionSecurityCameras, Warning, TEXT("Security camera uid=%lld was not built: %s"),
                static_cast<long long>(Entity.EntityUid), *Error);
            Camera->Destroy();
            continue;
        }
        SpawnedClutterActors.Add(Camera);
        if (const bool* Protected = MissionCommonProtectionOverrides.Find(Entity.EntityUid))
            SetImportedActorProtection(Camera, *Protected);
        RegisterImportedClutterCommonObject(Camera);
        const bool* Inactive = MissionCommonInactiveOverrides.Find(Entity.EntityUid);
        if (Inactive || Entity.bInitialInactive)
            SetImportedActorInactive(Camera, Inactive ? *Inactive : Entity.bInitialInactive);
        ++Count;
    }
    if (Count > 0)
        UE_LOG(LogRedFactionSecurityCameras, Log, TEXT("Placed %d security cameras in %s."), Count, *ImportedLevel.LogicalFileName);
}

void ARedFactionImportedLevelActor::UpdateImportedSecurityCameras(const float DeltaSeconds)
{
    using namespace RedFactionSecurityCamerasPrivate;
    if (!HasAuthority() || GetNetMode() != NM_Standalone) return;
    TArray<TWeakObjectPtr<ARedFactionSecurityCameraActor>> Cameras;
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
        if (auto* Camera = Cast<ARedFactionSecurityCameraActor>(Actor); IsValid(Camera)) Cameras.Add(Camera);
    if (Cameras.IsEmpty()) return;

    const int64 Generation = GetImportedLevelGeneration();
    ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer();
    const bool bPlayerAlive = IsValid(Player) && !Player->IsCombatDead() && !Player->IsMissionInactive();
    int32 ScanMilliseconds = 600;
    TryReadNativeAIAcquisitionCadence(ScanMilliseconds);
    uint8 IgnorePlayer = 0;
    TryReadNativeAIIgnorePlayerByte(IgnorePlayer);
    bool bUndercover = false, bAlarm = false;
    TryReadNativeUndercover(bUndercover);
    TryReadNativeAlarm(bAlarm);

    for (const TWeakObjectPtr<ARedFactionSecurityCameraActor>& WeakCamera : Cameras)
    {
        ARedFactionSecurityCameraActor* Camera = WeakCamera.Get();
        if (!IsValid(Camera)) continue;
        FString Error;
        if (Camera->ConsumeDeath() && IsValid(Player))
            Player->PlayStreamedFoleySoundSetAtLocation(TEXT("Monitor Break"), Camera->GetActorLocation(), Error);
        if (Camera->IsClutterDestroyed() || Camera->IsMissionInactive() || !Camera->IsLinked()) continue;

        if (!bPlayerAlive || Camera->GetTarget() != Player) Camera->SetTarget(nullptr);
        const bool bScan = Camera->AdvanceScan(DeltaSeconds, ScanMilliseconds * 0.001f);
        if (bScan && bPlayerAlive && IgnorePlayer != 1 && !Camera->GetTarget() && Camera->GetFriendliness() != 1 &&
            Camera->CanSee(*Player))
        {
            // Someone in disguise with a hidden weapon passes unless they come close.
            const bool bDisguised = bUndercover && !bAlarm && Player->IsPlayerWeaponHolstered() &&
                FVector::Dist(Player->GetActorLocation(), Camera->GetActorLocation()) > UndercoverDistance;
            if (!bDisguised)
            {
                Camera->SetTarget(Player);
                RaiseImportedSecurityCameraAlert(*Camera, *Player);
                if (Generation != GetImportedLevelGeneration() || IsActorBeingDestroyed()) return;
                if (!IsValid(Camera)) continue;
            }
        }
        Camera->Turn(DeltaSeconds);
    }
}

void ARedFactionImportedLevelActor::RaiseImportedSecurityCameraAlert(
    ARedFactionSecurityCameraActor& Camera, ARedFactionBrowserCharacter& Player)
{
    const int64 Uid = Camera.GetSourceClutterUid();
    UE_LOG(LogRedFactionSecurityCameras, Log, TEXT("Security camera uid=%lld saw the player."), static_cast<long long>(Uid));
    FString Error;
    Player.PlayStreamedFoleySoundSetAtLocation(TEXT("Alarm 1"), Camera.GetActorLocation(), Error);

    // The guards that watch this camera.
    for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
    {
        if (Entity.AlertCameraUid != Uid) continue;
        if (ARedFactionBrowserCharacter* Guard = ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid))
            Guard->ReceiveSecurityCameraAlert(&Player);
    }

    const FRedFactionLevelEntity* Source = ImportedLevel.Entities.FindByPredicate(
        [Uid](const FRedFactionLevelEntity& Entity) { return Entity.EntityUid == Uid; });
    const int64 AlarmUid = Source ? Source->AlarmEventUid : INDEX_NONE;
    if (AlarmUid > 0 && ImportedLevel.Events.ContainsByPredicate([AlarmUid](const FRedFactionLevelEvent& Event)
        { return Event.EventUid == AlarmUid && Event.Kind == ERedFactionLevelEventKind::Alarm; }))
        ActivateImportedMissionEvent(AlarmUid); // Can start another level.
}

URedFactionSecurityMonitorComponent* ARedFactionImportedLevelActor::FindUsableSecurityMonitor(
    const FVector& Eye, const FVector& Direction) const
{
    using namespace RedFactionSecurityCamerasPrivate;
    URedFactionSecurityMonitorComponent* Best = nullptr;
    double BestDot = 0.75;
    for (const ARedFactionImportedMeshActor* Screen : SpawnedClutterActors)
    {
        if (!IsValid(Screen) || Screen->IsClutterDestroyed() || Screen->IsMissionInactive()) continue;
        auto* Monitor = Screen->FindComponentByClass<URedFactionSecurityMonitorComponent>();
        if (!Monitor || !Monitor->IsUsable() || Monitor->GetMode() != URedFactionSecurityMonitorComponent::CameraMode) continue;
        const ARedFactionSecurityCameraActor* Camera = FindImportedSecurityCamera(Monitor->GetSelectedCamera());
        if (!Camera || Camera->IsClutterDestroyed()) continue;
        const FVector Offset = Screen->GetActorLocation() - Eye;
        const double Dot = FVector::DotProduct(Offset.GetSafeNormal(), Direction);
        if (Offset.SizeSquared() > FMath::Square(MonitorUseDistance) || Dot <= BestDot ||
            FVector::DotProduct(Offset, Monitor->GetScreenDirection()) > 0.0) continue;
        BestDot = Dot;
        Best = Monitor;
    }
    return Best;
}
