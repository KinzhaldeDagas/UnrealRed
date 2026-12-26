#include "RedFactionImportedLevelActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionSecurityMonitorComponent.h"
#include "RedFactionSecurityCameraActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionNativeItemTable.h"
#include "RedFactionNativeMissionGlobalsSubsystem.h"
#include "RedFactionOriginalAIRoute.h"
#include "RedFactionOriginalItemResources.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionCreatureActor.h"
#include "RedFactionVehicleActor.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionWeaponPickupActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "Sound/SoundWaveProcedural.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionMissionEvents, Log, All);

// Level event types that act on the player, on objects and on sound. The
// behaviour follows the handlers in RF.exe; the numbers noted below are theirs.
namespace RedFactionMissionEventsPrivate
{
    constexpr float MetersToCentimeters = 100.0f;
    constexpr float InstantDamage = 10000.0f;   // Continuous_Damage without an amount.
    constexpr float SlayDamage = 100000.0f;     // Slay_Object.
    constexpr int32 LocalPlayerUid = -999;
    constexpr int32 MaxSharedGoals = 64;
    constexpr float MusicCrossfadeSeconds = 1.0f;
    constexpr float DefaultFadeOutSeconds = 1.5f;
    constexpr float DefaultFadeInSeconds = 6.0f;

    const TCHAR* DamageTypeName(const int32 Index)
    {
        static const TCHAR* const Names[] = {TEXT("bash"), TEXT("bullet"), TEXT("armor piercing bullet"),
            TEXT("explosive"), TEXT("fire"), TEXT("energy"), TEXT("electrical"), TEXT("acid"), TEXT("scalding")};
        return Index >= 0 && Index < UE_ARRAY_COUNT(Names) ? Names[Index] : Names[0];
    }

    bool ShakesPlayer(const int32 DamageType)
    {
        return DamageType == 0 || DamageType == 3 || DamageType == 5 || DamageType == 6;
    }

    bool IsMonitor(const ERedFactionLevelEventKind Kind)
    {
        return Kind >= ERedFactionLevelEventKind::CyclicTimer && Kind <= ERedFactionLevelEventKind::WhenHit;
    }

    bool IsPlayerName(const FString& Name) { return Name.Equals(TEXT("player"), ESearchCase::IgnoreCase); }

    TMap<FString, int32>* FindSharedGoals(const ARedFactionImportedLevelActor* Level)
    {
        const UGameInstance* Instance = Level->GetGameInstance();
        auto* Globals = Instance ? Instance->GetSubsystem<URedFactionNativeMissionGlobalsSubsystem>() : nullptr;
        return Globals ? &Globals->SharedMissionGoals : nullptr;
    }

    void RetireVoice(const TWeakObjectPtr<UAudioComponent>& Component)
    {
        if (UAudioComponent* Voice = Component.Get())
        {
            Voice->Stop();
            Voice->DestroyComponent();
        }
    }
}

bool ARedFactionImportedLevelActor::IsImportedMissionEffectSharedInMultiplayer(const ERedFactionLevelEventKind Kind)
{
    // Multiplayer maps carry a music playlist, warning sounds and kill zones.
    // Everything else belongs to the single-player story.
    return Kind == ERedFactionLevelEventKind::MusicStart || Kind == ERedFactionLevelEventKind::MusicStop ||
        Kind == ERedFactionLevelEventKind::PlaySound || Kind == ERedFactionLevelEventKind::ContinuousDamage;
}

ARedFactionBrowserCharacter* ARedFactionImportedLevelActor::GetImportedMissionPlayer() const
{
    return Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
}

AActor* ARedFactionImportedLevelActor::ResolveImportedMissionActor(const int64 Uid) const
{
    if (ARedFactionBrowserCharacter* Character = ResolveRuntimeCharacterForImportedEntity(Uid)) return Character;
    for (ARedFactionImportedMeshActor* Clutter : SpawnedClutterActors)
    {
        if (IsValid(Clutter) && Clutter->GetSourceClutterUid() == Uid) return Clutter;
    }
    return nullptr;
}

bool ARedFactionImportedLevelActor::ResolveImportedMissionPosition(const int64 Uid, FVector& OutWorldPosition) const
{
    if (const AActor* Actor = ResolveImportedMissionActor(Uid))
    {
        OutWorldPosition = Actor->GetActorLocation();
        return true;
    }
    const FTransform Frame = GetActorTransform();
    if (MovingGeometryActor)
    {
        if (const auto* Mover = MovingGeometryActor->FindMover(Uid))
        {
            OutWorldPosition = MovingGeometryActor->GetMoverSoundPosition(*Mover);
            return true;
        }
    }
    const auto FindIn = [&](const auto& Records, const auto UidOf) -> bool
    {
        const auto* Record = Records.FindByPredicate([&](const auto& Candidate) { return Candidate.*UidOf == Uid; });
        if (Record) OutWorldPosition = Frame.TransformPosition(Record->Position);
        return Record != nullptr;
    };
    return Uid != 0 && (FindIn(ImportedLevel.Items, &FRedFactionLevelItem::ItemUid) ||
        FindIn(ImportedLevel.Events, &FRedFactionLevelEvent::EventUid) ||
        FindIn(ImportedLevel.Triggers, &FRedFactionLevelTrigger::TriggerUid) ||
        FindIn(ImportedLevel.TargetMarkers, &FRedFactionLevelTargetMarker::TargetUid));
}

void ARedFactionImportedLevelActor::ForEachImportedMissionActor(
    const FRedFactionLevelEvent& Event, TFunctionRef<void(int64, AActor*)> Visit) const
{
    // An effect can destroy its target or replace the level.
    const int64 Generation = GetImportedLevelGeneration();
    const TArray<int64> TargetUids = Event.TargetUids;
    for (const int64 Uid : TargetUids)
    {
        if (AActor* Actor = ResolveImportedMissionActor(Uid)) Visit(Uid, Actor);
        if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return;
    }
}

void ARedFactionImportedLevelActor::EnsureImportedMissionEffectGeneration()
{
    if (MissionEffectGeneration == GetImportedLevelGeneration()) return;
    ResetImportedMissionEffects();
    MissionEffectGeneration = GetImportedLevelGeneration();
}

void ARedFactionImportedLevelActor::ResetImportedMissionEffects()
{
    using namespace RedFactionMissionEventsPrivate;
    for (const auto& Entry : MissionVoicesByEventUid) RetireVoice(Entry.Value.Component);
    MissionVoicesByEventUid.Reset();
    RetireVoice(MissionMusic);
    MissionMusic.Reset();
    for (const auto& Entry : MissionNavigationPointRadii)
    {
        if (ImportedLevel.NavigationPoints.IsValidIndex(Entry.Key))
            ImportedLevel.NavigationPoints[Entry.Key].RawFloatAfterPosition = Entry.Value;
    }
    MissionNavigationPointRadii.Reset();
    if (MissionPreviousGravityZ.IsSet())
    {
        if (AWorldSettings* Settings = GetWorld() ? GetWorld()->GetWorldSettings() : nullptr)
        {
            Settings->WorldGravityZ = MissionPreviousGravityZ.GetValue();
        }
        MissionPreviousGravityZ.Reset();
    }
    MissionCyclicTimers.Reset();
    MissionWatchedHealthByUid.Reset();
    FiredMissionMonitorUids.Reset();
    MissionGoals.Reset();
    StopImportedCutscene(false);
    MissionSwitches.Reset();
    ResetImportedRiders();
    bMissionLost = false;
    PresentedMissionMusicRevision = 0;
    MissionLastCountdownSeconds = 0.0f;
    MissionEffectGeneration = INDEX_NONE;
}

// ---- Sound -----------------------------------------------------------------

bool ARedFactionImportedLevelActor::StartImportedMissionVoice(
    const FRedFactionLevelEvent& Event, const FString& FileName, const float ReverseAfterSeconds)
{
    const bool bMusic = Event.Kind == ERedFactionLevelEventKind::MusicStart;
    // Looping is a property of the file, never of the event.
    bool bLooping = false;
    USoundWaveProcedural* Wave = nullptr;
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::ResolveLoopingMetadata(this, FileName, bLooping, Error) ||
        !FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, FileName, Wave, Error, bLooping, this) || !Wave)
    {
        UE_LOG(LogRedFactionMissionEvents, Warning, TEXT("%s uid=%lld cannot play %s: %s"),
            *Event.TypeName, static_cast<long long>(Event.EventUid), *FileName, *Error);
        return false;
    }
    auto* Component = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    Component->bAutoActivate = false;
    Component->bAutoDestroy = false;
    Component->bStopWhenOwnerDestroyed = true;
    Component->SetSound(Wave);
    if (!bMusic && Event.RawFloatParameter0 > 0.0f)
    {
        FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(
            Component, Event.RawFloatParameter0, 1.0f);
        Component->SetWorldLocation(GetActorTransform().TransformPosition(Event.Position));
    }
    else
    {
        Component->bAllowSpatialization = false;
    }
    Component->RegisterComponent();
    Component->Play();
    Component->SetPaused(bImportedWorldPaused);
    if (bMusic)
    {
        MissionMusic = Component;
    }
    else
    {
        FImportedMissionVoice& Voice = MissionVoicesByEventUid.FindOrAdd(Event.EventUid);
        Voice.Component = Component;
        Voice.ReverseAfterSeconds = FMath::Max(ReverseAfterSeconds, 0.0f);
    }
    return true;
}

void ARedFactionImportedLevelActor::PresentImportedMissionSound(const FRedFactionLevelEvent& Event, const bool bForward)
{
    using namespace RedFactionMissionEventsPrivate;
    EnsureImportedMissionEffectGeneration();
    if (GetNetMode() == NM_DedicatedServer) return;
    if (Event.Kind == ERedFactionLevelEventKind::PlaySound)
    {
        const FString& FileName = bForward ? Event.RawStringParameter0 : Event.RawStringParameter1;
        FImportedMissionVoice Previous;
        MissionVoicesByEventUid.RemoveAndCopyValue(Event.EventUid, Previous);
        RetireVoice(Previous.Component);
        if (!FileName.IsEmpty())
        {
            StartImportedMissionVoice(Event, FileName, bForward ? Event.RawFloatParameter1 : 0.0f);
        }
        return;
    }
    if (!bForward) return; // Neither music event has a reverse handler.
    const float FadeSeconds = Event.Kind == ERedFactionLevelEventKind::MusicStart
        ? MusicCrossfadeSeconds : FMath::Max(Event.RawFloatParameter0, 0.0f);
    if (UAudioComponent* Music = MissionMusic.Get())
    {
        // The faded component retires itself when the fade has ended.
        Music->bAutoDestroy = true;
        if (FadeSeconds > 0.0f && Music->IsPlaying()) Music->FadeOut(FadeSeconds, 0.0f);
        else RetireVoice(MissionMusic);
    }
    MissionMusic.Reset();
    if (Event.Kind == ERedFactionLevelEventKind::MusicStart && !Event.RawStringParameter0.IsEmpty())
    {
        StartImportedMissionVoice(Event, Event.RawStringParameter0, 0.0f);
    }
}

void ARedFactionImportedLevelActor::MulticastImportedMissionSound_Implementation(
    const int64 Generation, const int32 EventIndex, const bool bForward)
{
    if (HasAuthority() || Generation != GetImportedLevelGeneration() ||
        !ImportedLevel.Events.IsValidIndex(EventIndex)) return;
    const FRedFactionLevelEvent Event = ImportedLevel.Events[EventIndex];
    if (Event.Kind == ERedFactionLevelEventKind::PlaySound) PresentImportedMissionSound(Event, bForward);
}

void ARedFactionImportedLevelActor::SetImportedMissionSoundsPaused(const bool bPaused)
{
    for (const auto& Entry : MissionVoicesByEventUid)
    {
        if (UAudioComponent* Voice = Entry.Value.Component.Get()) Voice->SetPaused(bPaused);
    }
    if (UAudioComponent* Music = MissionMusic.Get()) Music->SetPaused(bPaused);
}

// ---- Damage and items ------------------------------------------------------

void ARedFactionImportedLevelActor::ApplyImportedMissionDamage(
    AActor* Target, const float Damage, const FString& DamageTypeName, const bool bContinuous)
{
    using namespace RedFactionMissionEventsPrivate;
    FString Error;
    if (auto* Character = Cast<ARedFactionBrowserCharacter>(Target))
    {
        if (Character->IsCombatDead() || Character->IsMissionInactive()) return;
        // The handler writes to the life pool past the ordinary protection.
        Character->ApplyDecodedWeaponDamage(Damage, DamageTypeName, nullptr,
            FRedFactionDecodedDamageContext::ContinuousDamageEvent(Character->GetActorLocation()), Error);
    }
    else if (auto* Clutter = Cast<ARedFactionImportedMeshActor>(Target))
    {
        Clutter->ApplyDecodedWeaponDamage(Damage, DamageTypeName, nullptr, Clutter->GetActorLocation(), Error);
    }
    if (!Error.IsEmpty() && !bContinuous)
    {
        UE_LOG(LogRedFactionMissionEvents, Verbose, TEXT("Event damage on %s: %s"), *GetNameSafe(Target), *Error);
    }
}

void ARedFactionImportedLevelActor::ApplyImportedMissionExplosion(const FRedFactionLevelEvent& Event)
{
    using namespace RedFactionMissionEventsPrivate;
    const FVector Location = GetActorTransform().TransformPosition(Event.Position);
    const float RadiusMeters = FMath::Max(Event.RawFloatParameter0, 0.0f);
    const float RadiusCentimeters = RadiusMeters * MetersToCentimeters;
    FString Error;
    float DamagePerMeter = 1.0f; // An event without a clip still does damage.
    if (!Event.RawStringParameter0.IsEmpty() &&
        !ARedFactionWeaponParticleFxActor::ResolveImpactVclipDamagePerMeter(
            this, Event.RawStringParameter0, DamagePerMeter, Error))
    {
        DamagePerMeter = 1.0f;
    }
    const float Damage = Event.RawFloatParameter1 * RadiusMeters * DamagePerMeter;
    const int64 Generation = GetImportedLevelGeneration();
    if (Damage > 0.0f && RadiusCentimeters > 0.0f)
    {
        ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(GetWorld(), this, nullptr, Location,
            RadiusCentimeters, Damage, TEXT("explosive"));
        if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return;
        if (ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer())
        {
            const float DistanceMeters = FVector::Dist(Player->GetActorLocation(), Location) / MetersToCentimeters;
            const float Strength = Damage / FMath::Max(DistanceMeters, 1.0f);
            if (Strength > 25.0f)
            {
                const float Amplitude = FMath::Clamp(Strength * 0.001f, 0.0f, 0.99f);
                Player->StartMissionCameraShake(Amplitude, FMath::Sqrt(Amplitude));
            }
        }
    }
    if (Event.RawBooleanParameter0 != 0 && bEnableGeomod && RadiusCentimeters > 0.0f &&
        !ApplyGeomodSphereDamage(Location, RadiusCentimeters, 0.0f, Error))
    {
        UE_LOG(LogRedFactionMissionEvents, Verbose, TEXT("Explode uid=%lld cut nothing: %s"),
            static_cast<long long>(Event.EventUid), *Error);
    }
    if (Event.RawStringParameter0.IsEmpty() || IsActorBeingDestroyed() ||
        GetImportedLevelGeneration() != Generation) return;
    if (!ARedFactionWeaponParticleFxActor::SpawnImpact(this, this, nullptr, this, Location,
            {Event.RawStringParameter0}, {FMath::Max(RadiusCentimeters, 1.0f)},
            FVector::UpVector, FVector::UpVector, Error, true) && !Error.IsEmpty())
    {
        UE_LOG(LogRedFactionMissionEvents, Warning, TEXT("%s uid=%lld cannot show %s: %s"), *Event.TypeName,
            static_cast<long long>(Event.EventUid), *Event.RawStringParameter0, *Error);
    }
}

void ARedFactionImportedLevelActor::GiveImportedMissionItem(const FRedFactionLevelEvent& Event)
{
    ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer();
    if (!Player || Player->IsCombatDead()) return;
    FRedFactionOriginalItemSnapshot Snapshot;
    std::string ClassBytes;
    FString Error;
    int32 RowIndex = INDEX_NONE;
    if (RedFactionNativeItemStringToBytes(Event.RawStringParameter0, ClassBytes) &&
        CaptureRedFactionOriginalItemResources(this, Snapshot, Error))
    {
        RowIndex = RedFactionNativeItems::FindClass(Snapshot->Rows, ClassBytes);
    }
    bool bGiven = false;
    if (RowIndex >= 0)
    {
        const auto& Row = Snapshot->Rows[RowIndex];
        // The handler grants a quantity of one. Armour items ignore it.
        constexpr int32 Quantity = 1;
        if (Row.Handler == RedFactionNativeItems::EHandler::MinerEnvirosuit)
        {
            Player->ApplyMissionHealth(0.0f, Player->MaximumArmor);
            bGiven = true;
        }
        else if (Row.Handler == RedFactionNativeItems::EHandler::Health) bGiven = Player->AcquireLifePickup(Quantity, Error);
        else if (Row.Handler == RedFactionNativeItems::EHandler::SuitRepair) bGiven = Player->AcquireArmorRepairPickup(Quantity, Error);
        else bGiven = Player->AcquireWeaponPickup(
            RedFactionNativeItemBytesToString(Row.GivesWeaponIndex != INDEX_NONE ? Row.GivesWeapon : Row.AmmoFor),
            RedFactionNativeItemBytesToString(Row.ClassName), RedFactionNativeItemBytesToString(Row.MeshFilename),
            Quantity, Error);
    }
    else if (Error.IsEmpty()) Error = TEXT("items.tbl has no such item.");
    UE_LOG(LogRedFactionMissionEvents, Log, TEXT("Give_Item_To_Player uid=%lld item=%s given=%s %s"),
        static_cast<long long>(Event.EventUid), *Event.RawStringParameter0, bGiven ? TEXT("true") : TEXT("false"), *Error);
}

// ---- AI --------------------------------------------------------------------

void ARedFactionImportedLevelActor::SetImportedNavigationPointEnabled(const int64 PointUid, const bool bEnabled)
{
    for (int32 Index = 0; Index < ImportedLevel.NavigationPoints.Num(); ++Index)
    {
        FRedFactionNavigationPoint& Point = ImportedLevel.NavigationPoints[Index];
        if (Point.PointUid != PointUid) continue;
        const float AuthoredRadius = MissionNavigationPointRadii.FindOrAdd(Index, Point.RawFloatAfterPosition);
        Point.RawFloatAfterPosition = bEnabled ? AuthoredRadius : 0.0f;
        FString Error;
        if (const auto Scene = GetOriginalAINavigationScene(Error))
        {
            Scene->SetPointRadius(Index, Point.RawFloatAfterPosition);
        }
        return;
    }
}

void ARedFactionImportedLevelActor::ApplyImportedMissionOrder(const FRedFactionLevelEvent& Event, const bool bForward)
{
    using namespace RedFactionMissionEventsPrivate;
    ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer();
    const FVector EventLocation = GetActorTransform().TransformPosition(Event.Position);

    if (Event.Kind == ERedFactionLevelEventKind::Attack)
    {
        auto* Attacker = Cast<ARedFactionBrowserCharacter>(ResolveImportedMissionActor(Event.RawState));
        if (!Attacker) return;
        if (!bForward)
        {
            Attacker->ClearMissionOrder();
            Attacker->ClearPreviewEnemyCombatTarget();
            return;
        }
        AActor* Target = IsPlayerName(Event.ScriptName) ? Player : nullptr;
        for (int32 Index = 0; !Target && Index < Event.TargetUids.Num(); ++Index)
        {
            Target = ResolveImportedMissionActor(Event.TargetUids[Index]);
        }
        if (!Target || Target == Attacker || Attacker->IsCombatDead()) return;
        if (Target == Player)
        {
            // The ordinary combat already fights the player.
            Attacker->ClearMissionOrder();
            Attacker->UpdatePreviewEnemyCombatTarget(Player, Player->GetActorLocation(),
                ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Scripted);
            return;
        }
        FRedFactionMissionOrder Order;
        Order.Kind = ERedFactionMissionOrder::Attack;
        Order.Target = Target;
        Attacker->GiveMissionOrder(MoveTemp(Order));
        return;
    }

    const FRedFactionWaypointList* Waypoints = nullptr;
    if (Event.Kind == ERedFactionLevelEventKind::FollowWaypoints)
    {
        Waypoints = ImportedLevel.WaypointLists.FindByPredicate([&Event](const FRedFactionWaypointList& List)
            { return List.Name.Equals(Event.RawStringParameter0, ESearchCase::IgnoreCase); });
        // An unknown list leaves everybody doing what they did. There is no
        // reverse handler.
        if (!bForward || !Waypoints) return;
    }

    ForEachImportedMissionActor(Event, [&](const int64 Uid, AActor* Actor)
    {
        if (auto* Vehicle = Cast<ARedFactionVehicleActor>(Actor))
        {
            FRedFactionMissionOrder Route;
            Route.bRun = Event.RawBooleanParameter0 != 0;
            if (Event.Kind == ERedFactionLevelEventKind::GotoPlayer && bForward && Player)
            {
                Route.Kind = ERedFactionMissionOrder::GoToActor;
                Route.Target = Player;
                OrderImportedVehicle(Uid, MoveTemp(Route));
            }
            else if (Event.Kind == ERedFactionLevelEventKind::FollowWaypoints &&
                FillImportedWaypoints(Event.RawStringParameter0, Event.RawStringParameter1, Route))
            {
                Route.bRun = Event.RawBooleanParameter1 != 0;
                OrderImportedVehicle(Uid, MoveTemp(Route));
            }
            return;
        }
        if (auto* Creature = Cast<ARedFactionCreatureActor>(Actor))
        {
            FRedFactionMissionOrder Route;
            Route.bRun = Event.RawBooleanParameter0 != 0;
            if (Event.Kind == ERedFactionLevelEventKind::GotoPlayer && bForward && Player)
            {
                Route.Kind = ERedFactionMissionOrder::GoToActor;
                Route.Target = Player;
                Creature->GiveOrder(MoveTemp(Route));
            }
            else if (Event.Kind == ERedFactionLevelEventKind::FollowWaypoints &&
                FillImportedWaypoints(Event.RawStringParameter0, Event.RawStringParameter1, Route))
            {
                Route.bIgnoresCombat = Event.RawBooleanParameter0 != 0;
                Route.bRun = Event.RawBooleanParameter1 != 0;
                Creature->GiveOrder(MoveTemp(Route));
            }
            else if (Event.Kind == ERedFactionLevelEventKind::ShootOnce && bForward) Creature->FireMissionShot(Event.RawState == 1);
            return;
        }
        auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
        if (!Character || Character->IsCombatDead()) return;
        FRedFactionMissionOrder Order;
        switch (Event.Kind)
        {
        case ERedFactionLevelEventKind::GotoPlayer:
            if (!bForward || !Player) return;
            Order.Kind = ERedFactionMissionOrder::GoToActor;
            Order.Target = Player;
            Order.bRun = Event.RawBooleanParameter0 != 0;
            break;
        case ERedFactionLevelEventKind::ShootOnce:
            if (bForward) Character->FireMissionShot(Event.RawState == 1);
            return;
        case ERedFactionLevelEventKind::ShootAt:
            if (!bForward) { Character->ClearMissionOrder(); return; }
            Order.Kind = ERedFactionMissionOrder::ShootAt;
            Order.Location = EventLocation;
            break;
        case ERedFactionLevelEventKind::LookAt:
            if (!bForward) { Character->ClearMissionOrder(); return; }
            Order.Kind = ERedFactionMissionOrder::LookAt;
            Order.Location = EventLocation;
            if (Event.RawState == LocalPlayerUid) Order.Target = Player;
            else if (Event.RawState != 0)
            {
                Order.Target = ResolveImportedMissionActor(Event.RawState);
                if (!Order.Target.IsValid() && !ResolveImportedMissionPosition(Event.RawState, Order.Location)) return;
            }
            break;
        case ERedFactionLevelEventKind::FollowWaypoints:
            Order.Kind = ERedFactionMissionOrder::Waypoints;
            Order.bRun = Event.RawBooleanParameter1 != 0;
            Order.bIgnoresCombat = Event.RawBooleanParameter0 != 0;
            Order.Method = Event.RawStringParameter1.Equals(TEXT("Loop"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::Loop
                : Event.RawStringParameter1.Equals(TEXT("Ping Pong"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::PingPong
                : Event.RawStringParameter1.Equals(TEXT("Wander"), ESearchCase::IgnoreCase) ? ERedFactionWaypointMethod::Wander
                : ERedFactionWaypointMethod::OneWay;
            for (const int32 PointIndex : Waypoints->PointIndices)
            {
                if (ImportedLevel.NavigationPoints.IsValidIndex(PointIndex))
                    Order.Points.Add(GetActorTransform().TransformPosition(ImportedLevel.NavigationPoints[PointIndex].Position));
            }
            if (Order.Points.IsEmpty()) return;
            break;
        default:
            return;
        }
        Character->GiveMissionOrder(MoveTemp(Order));
    });
}

// ---- Monitors --------------------------------------------------------------

bool ARedFactionImportedLevelActor::ResolveImportedMonitorCamera(const int64 EntityUid, FTransform& OutWorldTransform) const
{
    if (const ARedFactionSecurityCameraActor* Camera = FindImportedSecurityCamera(EntityUid))
    {
        if (Camera->IsClutterDestroyed()) return false;
        OutWorldTransform = Camera->GetLensTransform();
        return true;
    }
    const FImportedClutterCommonObject* Common = ImportedClutterCommonObjects.Find(EntityUid);
    if (Common && Common->LevelGeneration == GetImportedLevelGeneration() && Common->bRetired) return false;
    // LAN games have no camera objects. Their screens still show the place.
    const FRedFactionLevelEntity* Entity = ImportedLevel.Entities.FindByPredicate(
        [EntityUid](const FRedFactionLevelEntity& Candidate) { return Candidate.EntityUid == EntityUid; });
    if (!Entity || EntityUid == INDEX_NONE) return false;
    OutWorldTransform = FTransform(Entity->Orientation.Rotation, Entity->Position) * GetActorTransform();
    return true;
}

void ARedFactionImportedLevelActor::ApplyImportedMonitorState(const FRedFactionLevelEvent& Event)
{
    // The first linked screen gets every linked camera.
    for (const int64 Uid : Event.TargetUids)
    {
        const AActor* Screen = ResolveImportedMissionActor(Uid);
        auto* Monitor = Screen ? Screen->FindComponentByClass<URedFactionSecurityMonitorComponent>() : nullptr;
        if (!Monitor) continue;
        Monitor->Configure(Event.RawState, Event.RawBooleanParameter0 == 1, Event.RawFloatParameter0);
        FTransform Camera;
        for (const int64 CameraUid : Event.TargetUids)
        {
            if (!ResolveImportedMonitorCamera(CameraUid, Camera)) continue;
            Monitor->AddCamera(CameraUid);
            if (ARedFactionSecurityCameraActor* Body = FindImportedSecurityCamera(CameraUid)) Body->Link();
        }
        return;
    }
}

// ---- Dispatch --------------------------------------------------------------

bool ARedFactionImportedLevelActor::ApplyImportedMissionEffect(const FRedFactionLevelEvent& Event, const bool bForward)
{
    using namespace RedFactionMissionEventsPrivate;
    using EKind = ERedFactionLevelEventKind;
    EnsureImportedMissionEffectGeneration();
    const int64 Generation = GetImportedLevelGeneration();
    ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer();
    APlayerController* PlayerController = UGameplayStatics::GetPlayerController(this, 0);
    const FVector EventLocation = GetActorTransform().TransformPosition(Event.Position);

    switch (Event.Kind)
    {
    case EKind::PlaySound:
    case EKind::MusicStart:
    case EKind::MusicStop:
        PresentImportedMissionSound(Event, bForward);
        if (GetNetMode() != NM_Standalone)
        {
            const int32* Index = ImportedLightingEventIndexByUid.Find(Event.EventUid);
            if (Index && Event.Kind == EKind::PlaySound) MulticastImportedMissionSound(Generation, *Index, bForward);
            else if (Index && bForward) MissionMusicState = {Generation, *Index, MissionMusicState.Revision + 1};
        }
        break;

    case EKind::ContinuousDamage:
    {
        if (!bForward) break;
        const float Damage = Event.RawState != 0
            ? Event.RawState * (GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.0f) : InstantDamage;
        const FString TypeName = DamageTypeName(Event.RawIntegerParameter1);
        TArray<TWeakObjectPtr<AActor>> Victims;
        ForEachImportedMissionActor(Event, [&Victims](int64, AActor* Actor) { Victims.AddUnique(Actor); });
        if (AActor* Activator = ActiveMissionActivator.Get()) Victims.AddUnique(Activator);
        for (const TWeakObjectPtr<AActor>& Victim : Victims)
        {
            if (!Victim.IsValid()) continue;
            ApplyImportedMissionDamage(Victim.Get(), Damage, TypeName, true);
            if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return false;
            auto* Character = Cast<ARedFactionBrowserCharacter>(Victim.Get());
            if (Character && ShakesPlayer(Event.RawIntegerParameter1)) Character->StartMissionCameraShake(0.01f, 0.5f);
        }
        break;
    }

    case EKind::SlayObject:
        if (!bForward) break;
        for (const int64 Uid : Event.TargetUids)
        {
            if (AActor* Actor = ResolveImportedMissionActor(Uid))
            {
                SetImportedCommonProtection(Uid, false);
                ApplyImportedMissionDamage(Actor, SlayDamage, FString(), false);
                if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return false;
                continue;
            }
            // Anything without a life pool is deleted at the end of the frame.
            const int32 TriggerIndex = ImportedLevel.Triggers.IndexOfByPredicate(
                [Uid](const auto& Trigger) { return Trigger.TriggerUid == Uid; });
            if (ImportedLightingEventIndexByUid.Contains(Uid)) QueueImportedEventRemoval(Uid);
            else if (TriggerIndex != INDEX_NONE) QueueImportedTriggerRemoval(TriggerIndex);
            else if (ImportedLevel.Items.ContainsByPredicate([Uid](const auto& Item) { return Item.ItemUid == Uid; }))
                SetImportedCommonInactive(Uid, true);
        }
        break;

    case EKind::Heal:
    case EKind::Armor:
    {
        if (!bForward) break;
        const bool bLife = Event.Kind == EKind::Heal;
        const auto Apply = [&](ARedFactionBrowserCharacter* Character)
        {
            if (Character) Character->ApplyMissionHealth(bLife ? Event.RawState : 0.0f, bLife ? 0.0f : Event.RawState);
        };
        ForEachImportedMissionActor(Event, [&](int64, AActor* Actor) { Apply(Cast<ARedFactionBrowserCharacter>(Actor)); });
        if (Event.RawBooleanParameter0 != 0) Apply(Player);
        break;
    }

    case EKind::Explode:
        if (bForward) ApplyImportedMissionExplosion(Event);
        break;

    case EKind::PlayVclip:
        if (bForward && !Event.RawStringParameter0.IsEmpty())
        {
            FString Error;
            ARedFactionWeaponParticleFxActor::SpawnImpact(this, this, nullptr, this, EventLocation,
                {Event.RawStringParameter0}, {FMath::Max(Event.RawFloatParameter0 * MetersToCentimeters, 1.0f)},
                FVector::UpVector, FVector::UpVector, Error, true);
        }
        break;

    case EKind::GiveItemToPlayer:
        if (bForward) GiveImportedMissionItem(Event);
        break;

    case EKind::StripPlayerWeapons:
        if (bForward && Player) Player->StripMissionWeapons();
        break;

    case EKind::ItemPickupState:
        for (ARedFactionWeaponPickupActor* Pickup : SpawnedWeaponPickups)
        {
            if (IsValid(Pickup) && Event.TargetUids.Contains(Pickup->GetSourceItemUid()))
                Pickup->SetMoverPickupEnabled(bForward);
        }
        break;

    case EKind::ShakePlayer:
        if (bForward && Player) Player->StartMissionCameraShake(Event.RawFloatParameter0 / 100.0f, Event.RawFloatParameter1);
        break;

    case EKind::BlackOutPlayer:
        if (PlayerController && PlayerController->PlayerCameraManager)
        {
            const float Seconds = Event.RawFloatParameter0 > 0.0f ? Event.RawFloatParameter0
                : bForward ? DefaultFadeOutSeconds : DefaultFadeInSeconds;
            PlayerController->PlayerCameraManager->StartCameraFade(
                bForward ? 0.0f : 1.0f, bForward ? 1.0f : 0.0f, Seconds, FLinearColor::Black, false, bForward);
        }
        break;

    case EKind::SetGravity:
        if (AWorldSettings* Settings = bForward && GetWorld() ? GetWorld()->GetWorldSettings() : nullptr)
        {
            // GetGravityZ first fills the cached value that is replaced here.
            const float Current = Settings->GetGravityZ();
            if (!MissionPreviousGravityZ.IsSet()) MissionPreviousGravityZ = Current;
            Settings->bWorldGravitySet = true;
            Settings->WorldGravityZ = -FMath::Abs(Event.RawFloatParameter0) * MetersToCentimeters;
        }
        break;

    case EKind::Teleport:
    case EKind::TeleportPlayer:
    {
        if (!bForward) break;
        const FRotator Facing = Event.bHasOrientationTail ? Event.Orientation.Rotation : FRotator::ZeroRotator;
        const auto Move = [&](AActor* Actor)
        {
            FVector Destination = EventLocation;
            auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
            if (Character && GetWorld())
            {
                // Put the feet on the floor below the marker.
                const float HalfHeight = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
                FHitResult Floor;
                FCollisionQueryParams Params(TEXT("RedFactionMissionTeleport"), false, Character);
                if (GetWorld()->LineTraceSingleByChannel(Floor, EventLocation, EventLocation - FVector(0, 0, 1000.0f),
                        ECC_Pawn, Params)) Destination = Floor.ImpactPoint + FVector(0, 0, HalfHeight + 2.0f);
                Character->GetCharacterMovement()->StopMovementImmediately();
                Character->ClearMissionOrder();
            }
            Actor->SetActorLocationAndRotation(Destination, FRotator(0, Facing.Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
            if (APawn* Pawn = Cast<APawn>(Actor); Pawn && Pawn->GetController())
                Pawn->GetController()->SetControlRotation(FRotator(Facing.Pitch, Facing.Yaw, 0));
        };
        if (Event.Kind == EKind::TeleportPlayer) { if (Player) Move(Player); }
        else ForEachImportedMissionActor(Event, [&](int64, AActor* Actor) { Move(Actor); });
        break;
    }

    case EKind::GotoPlayer:
    case EKind::Attack:
    case EKind::ShootOnce:
    case EKind::ShootAt:
    case EKind::LookAt:
    case EKind::FollowWaypoints:
        ApplyImportedMissionOrder(Event, bForward);
        break;

    case EKind::EnableNavpoint:
        for (const int64 Uid : Event.TargetUids) SetImportedNavigationPointEnabled(Uid, bForward);
        return false; // Its targets are navigation points.

    case EKind::CyclicTimer:
    {
        FImportedCyclicTimer& Timer = MissionCyclicTimers.FindOrAdd(Event.EventUid);
        if (bForward && !Timer.bEnabled) Timer = {true, 0, 0.0f};
        else if (!bForward) Timer.bEnabled = false;
        break;
    }

    case EKind::GoalCreate:
    {
        TMap<FString, int32>* SharedGoals = FindSharedGoals(this);
        if (!bForward || Event.ScriptName.IsEmpty()) break;
        const FString Name = Event.ScriptName.ToLower();
        if (Event.RawBooleanParameter0 == 0) MissionGoals.Add(Name, Event.RawIntegerParameter1);
        else if (SharedGoals && !SharedGoals->Contains(Name) && SharedGoals->Num() < MaxSharedGoals)
            SharedGoals->Add(Name, Event.RawIntegerParameter1); // Keeps its count in later levels.
        break;
    }

    case EKind::GoalSet:
    case EKind::GoalCheck:
    {
        const FString Name = Event.RawStringParameter0.ToLower();
        TMap<FString, int32>* SharedGoals = FindSharedGoals(this);
        int32* Count = MissionGoals.Find(Name);
        if (!Count && SharedGoals) Count = SharedGoals->Find(Name);
        if (Event.Kind == EKind::GoalCheck) return Count && *Count >= Event.RawState;
        if (Count) *Count += bForward ? 1 : -1;
        break;
    }

    case EKind::MonitorState:
        if (bForward) ApplyImportedMonitorState(Event);
        break;

    case EKind::ForceMonitorUpdate:
        if (!bForward) break;
        for (const int64 Uid : Event.TargetUids)
        {
            const AActor* Screen = ResolveImportedMissionActor(Uid);
            auto* Monitor = Screen ? Screen->FindComponentByClass<URedFactionSecurityMonitorComponent>() : nullptr;
            if (Monitor) Monitor->RequestPicture();
        }
        break;

    case EKind::ParticleState:
    case EKind::BoltState:
        for (const int64 Uid : Event.TargetUids) SetImportedLevelEffectEnabled(Uid, bForward);
        break;

    case EKind::SetLiquidDepth:
        for (const int64 Uid : Event.TargetUids)
        {
            if (bForward) MoveImportedLiquid(Uid, Event.RawFloatParameter0 * 100.0f, Event.RawFloatParameter1);
            else StopImportedLiquid(Uid);
        }
        return false; // Its targets are rooms.

    case EKind::Cutscene:
        if (bForward) StartImportedCutscene(Event.EventUid);
        break;

    case EKind::Endgame:
        if (bForward) EndImportedGame(Event.ScriptName);
        break;

    case EKind::ClearEndgameIfKilled:
        if (!bForward) break;
        for (const int64 Uid : Event.TargetUids) MissionSwitches.Add(Uid, false);
        break;

    case EKind::AlarmSiren:
        SetImportedAlarmSiren(Event, bForward);
        break;

    case EKind::TurnOffPhysics:
        ForEachImportedMissionActor(Event, [bForward](int64, AActor* Actor)
        {
            if (auto* Vehicle = Cast<ARedFactionVehicleActor>(Actor)) { Vehicle->SetPhysicsOff(bForward); return; }
            // Hangs where it is until the reverse signal.
            auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
            if (!Character || Character->IsCombatDead()) return;
            if (bForward) Character->GetCharacterMovement()->DisableMovement();
            else Character->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        });
        break;

    case EKind::NeverLeaveVehicle:
        MissionSwitches.Add(Event.EventUid, bForward);
        break;

    case EKind::MakeFly:
        ForEachImportedMissionActor(Event, [bForward](int64, AActor* Actor)
        {
            auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
            if (Character && !Character->IsCombatDead())
                Character->GetCharacterMovement()->SetMovementMode(bForward ? MOVE_Flying : MOVE_Falling);
        });
        break;

    case EKind::FireWeaponNoAnim:
        if (!bForward) break;
        ForEachImportedMissionActor(Event, [](int64, AActor* Actor)
        {
            auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
            if (Character && !Character->IsCombatDead()) Character->FireMissionShot(false);
            else if (auto* Creature = Cast<ARedFactionCreatureActor>(Actor)) Creature->FireMissionShot(false);
        });
        break;

    case EKind::GoUndercover:
    case EKind::Detach:
    case EKind::HeadlampState:
    case EKind::ActivateCapekShield:
        ApplyImportedObjectEffect(Event, bForward);
        break;

    case EKind::SpawnObject:
        // Names a class to create. The only one, in L11S1, names none.
        break;

    case EKind::DefuseNuke:
        if (auto* Browser = bForward ? Cast<ARedFactionBrowserPlayerController>(PlayerController) : nullptr)
        {
            // A saved game comes back to it; its trigger is spent by then.
            MissionSwitches.Add(Event.EventUid, true);
            Browser->ShowBomb();
        }
        break;

    default:
        // The When_* types only wait. Activating one passes the signal on.
        break;
    }
    return true;
}

void ARedFactionImportedLevelActor::DispatchImportedMissionEventFromUpdate(const int32 EventIndex)
{
    TGuardValue<bool> DirectionGuard(bActiveMissionForward, true);
    TGuardValue<int64> ContextGuard(ActiveMissionTriggerUid, -1);
    TGuardValue<TWeakObjectPtr<AActor>> ActivatorGuard(ActiveMissionActivator, nullptr);
    DispatchImportedMissionEvent(EventIndex);
}

void ARedFactionImportedLevelActor::UpdateImportedMissionEffects(const float DeltaSeconds)
{
    using namespace RedFactionMissionEventsPrivate;
    using EKind = ERedFactionLevelEventKind;
    if (bImportedWorldPaused || !IsImportedRuntimeGeometryPublished()) return;
    EnsureImportedMissionEffectGeneration();
    const int64 Generation = GetImportedLevelGeneration();
    const auto IsCurrent = [this, Generation]()
    { return !IsActorBeingDestroyed() && GetImportedLevelGeneration() == Generation; };

    SpawnImportedLevelEffects();
    UpdateImportedSecurityCameras(DeltaSeconds);
    if (!IsCurrent()) return;
    UpdateImportedCutscene(DeltaSeconds);
    if (!IsCurrent()) return;

    // A sound with a duration ends in its reverse sound. Every peer keeps its
    // own voices, so this part also runs on clients.
    TArray<int64> EndedVoices;
    for (auto& Entry : MissionVoicesByEventUid)
    {
        float& Remaining = Entry.Value.ReverseAfterSeconds;
        if (Remaining > 0.0f && (Remaining -= DeltaSeconds) <= 0.0f) EndedVoices.Add(Entry.Key);
    }
    for (const int64 Uid : EndedVoices)
    {
        const int32* Index = ImportedLightingEventIndexByUid.Find(Uid);
        if (!Index || !ImportedLevel.Events.IsValidIndex(*Index)) continue;
        const FRedFactionLevelEvent Event = ImportedLevel.Events[*Index];
        PresentImportedMissionSound(Event, false);
    }

    if (!HasAuthority() && MissionMusicState.LevelGeneration == Generation &&
        MissionMusicState.Revision != PresentedMissionMusicRevision)
    {
        PresentedMissionMusicRevision = MissionMusicState.Revision;
        if (ImportedLevel.Events.IsValidIndex(MissionMusicState.EventIndex))
        {
            const FRedFactionLevelEvent Event = ImportedLevel.Events[MissionMusicState.EventIndex];
            if (Event.Kind == EKind::MusicStart || Event.Kind == EKind::MusicStop) PresentImportedMissionSound(Event, true);
        }
    }

    if (!HasAuthority() || GetNetMode() != NM_Standalone) return;
    float Countdown = 0.0f;
    if (const auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>())
        Countdown = State->GetRetailMissionCountdownRemainingSeconds();
    // Countdown_End clears the timer well before zero; running out does not.
    const bool bCountdownRanOut = Countdown <= 0.0f && MissionLastCountdownSeconds > 0.0f &&
        MissionLastCountdownSeconds <= DeltaSeconds + 0.1f;
    MissionLastCountdownSeconds = Countdown;

    UpdateImportedRiders(DeltaSeconds);
    UpdateImportedEndgameDeaths();
    if (!IsCurrent()) return;

    TMap<int64, float> WatchedHealth;
    for (int32 Index = 0; Index < ImportedLevel.Events.Num(); ++Index)
    {
        if (!IsMonitor(ImportedLevel.Events[Index].Kind)) continue;
        const FRedFactionLevelEvent Event = ImportedLevel.Events[Index];
        const int32* RegisteredIndex = ImportedLightingEventIndexByUid.Find(Event.EventUid);
        if (!RegisteredIndex || *RegisteredIndex != Index) continue; // Removed.

        if (Event.Kind == EKind::CyclicTimer)
        {
            FImportedCyclicTimer* Timer = MissionCyclicTimers.Find(Event.EventUid);
            if (!Timer || !Timer->bEnabled || (Timer->RemainingSeconds -= DeltaSeconds) > 0.0f) continue;
            if (Event.RawBooleanParameter0 == 0 && Timer->FiredCount >= Event.RawState)
            {
                Timer->bEnabled = false;
                continue;
            }
            ++Timer->FiredCount;
            Timer->RemainingSeconds = FMath::Max(Event.RawFloatParameter0, 0.0f);
            // The timer reaches events and movers, not triggers. Activating an
            // event may add timers, so do not keep the reference.
            for (const int64 TargetUid : Event.TargetUids)
            {
                TGuardValue<bool> DirectionGuard(bActiveMissionForward, true);
                TGuardValue<int64> ContextGuard(ActiveMissionTriggerUid, -1);
                TGuardValue<TWeakObjectPtr<AActor>> ActivatorGuard(ActiveMissionActivator, nullptr);
                if (const int32* TargetIndex = ImportedLightingEventIndexByUid.Find(TargetUid))
                {
                    if (ImportedLevel.Events[*TargetIndex].Kind != EKind::Other)
                        ActivateImportedMissionEvent(TargetUid);
                }
                else if (IsImportedMoverTargetAvailable(TargetUid)) DispatchImportedMoverTarget(TargetUid, true);
                if (!IsCurrent()) return;
            }
            continue;
        }

        const bool bOnce = Event.Kind != EKind::WhenHit;
        if (bOnce && FiredMissionMonitorUids.Contains(Event.EventUid)) continue;
        bool bFire = false;
        switch (Event.Kind)
        {
        case EKind::WhenCountdownReaches: bFire = Countdown > 0.0f && Countdown < Event.RawState; break;
        case EKind::WhenCountdownOver: bFire = bCountdownRanOut; break;
        default:
            for (const int64 Uid : Event.TargetUids)
            {
                const AActor* Actor = ResolveImportedMissionActor(Uid);
                const auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
                const auto* Clutter = Cast<ARedFactionImportedMeshActor>(Actor);
                if (!Character && !Clutter) continue;
                const float Life = Character ? Character->CurrentLife : Clutter->GetCurrentClutterLife();
                const float Armor = Character ? Character->CurrentArmor : 0.0f;
                if (Event.Kind == EKind::WhenLifeReaches) bFire |= Life <= Event.RawState;
                else if (Event.Kind == EKind::WhenArmorReaches) bFire |= Character && Armor <= Event.RawState;
                else
                {
                    const float* Previous = MissionWatchedHealthByUid.Find(Uid);
                    bFire |= Previous && Life + Armor < *Previous - KINDA_SMALL_NUMBER;
                    WatchedHealth.Add(Uid, Life + Armor);
                }
            }
            break;
        }
        if (!bFire) continue;
        if (bOnce) FiredMissionMonitorUids.Add(Event.EventUid);
        DispatchImportedMissionEventFromUpdate(Index);
        if (!IsCurrent()) return;
    }
    MissionWatchedHealthByUid = MoveTemp(WatchedHealth);
}
