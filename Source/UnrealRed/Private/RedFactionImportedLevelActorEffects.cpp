#include "RedFactionImportedLevelActor.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionLevelBoltActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "EngineUtils.h"
#include "Sound/SoundWaveProcedural.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLevelEffects, Log, All);

// Steam, sparks, drips and arcs that stand in a level, its cutscenes, and the
// ways in which a mission is lost.

namespace RedFactionLevelEffectsPrivate
{
    // RF 0x476060 names the recording by level. The others play without one.
    FString CutsceneMusic(const FString& LevelFile)
    {
        static const TPair<const TCHAR*, int32> Tracks[] = {{TEXT("l6s3"), 2}, {TEXT("l7s4"), 3}, {TEXT("l8s4"), 4},
            {TEXT("l11s3"), 5}, {TEXT("l13s3"), 6}, {TEXT("l14s3"), 7}, {TEXT("l15s4"), 8}, {TEXT("l17s4"), 9}, {TEXT("l20s3"), 10}};
        const FString Name = FPaths::GetBaseFilename(LevelFile);
        for (const auto& Track : Tracks)
            if (Name.Equals(Track.Key, ESearchCase::IgnoreCase)) return FString::Printf(TEXT("RFCS_%02d_FinalMix.wav"), Track.Value);
        return FString();
    }

    // The files give the angle for a 4:3 picture. Wider ones show more to the sides.
    float WidenFieldOfView(const float Degrees, const float Aspect)
    {
        const float Half = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Degrees, 5.0f, 160.0f)) * 0.5f);
        return FMath::RadiansToDegrees(2.0f * FMath::Atan(Half * FMath::Max(Aspect / (4.0f / 3.0f), 1.0f)));
    }
}

// ---- Emitters and bolts ----------------------------------------------------

void ARedFactionImportedLevelActor::SpawnImportedLevelEffects()
{
    if (LevelEffectGeneration == GetImportedLevelGeneration() || GetNetMode() == NM_DedicatedServer || !GetWorld()) return;
    DestroyImportedLevelEffects();
    LevelEffectGeneration = GetImportedLevelGeneration();
    FActorSpawnParameters Parameters;
    Parameters.Owner = this;
    Parameters.ObjectFlags |= RF_Transient;
    Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    int32 Failed = 0;
    for (const FRedFactionLevelParticleEmitter& Emitter : ImportedLevel.Effects.Particles)
    {
        auto* Effect = GetWorld()->SpawnActor<ARedFactionWeaponParticleFxActor>(
            GetActorTransform().TransformPosition(Emitter.Position), FRotator::ZeroRotator, Parameters);
        if (!Effect) continue;
        const bool* Switch = MissionSwitches.Find(Emitter.Uid);
        FString Error;
        if (!Effect->ConfigureLevelEmitter(this, Emitter, Switch ? *Switch : Emitter.bInitiallyOn, Error))
        {
            ++Failed;
            UE_LOG(LogRedFactionLevelEffects, Warning, TEXT("Emitter %lld: %s"), static_cast<long long>(Emitter.Uid), *Error);
            Effect->Destroy();
            continue;
        }
        LevelEffectActors.Add(Emitter.Uid, Effect);
    }
    for (const FRedFactionLevelBoltEmitter& Bolt : ImportedLevel.Effects.Bolts)
    {
        const FRedFactionLevelTargetMarker* Target = ImportedLevel.TargetMarkers.FindByPredicate(
            [&Bolt](const FRedFactionLevelTargetMarker& Marker) { return Marker.TargetUid == Bolt.TargetUid; });
        if (!Target) { ++Failed; continue; }
        auto* Effect = GetWorld()->SpawnActor<ARedFactionLevelBoltActor>(
            GetActorTransform().TransformPosition(Bolt.Position), FRotator::ZeroRotator, Parameters);
        if (!Effect) continue;
        const bool* Switch = MissionSwitches.Find(Bolt.Uid);
        Effect->Configure(Bolt, GetActorTransform(), Target->Position, Target->Orientation.Forward, Switch ? *Switch : Bolt.bInitiallyOn);
        LevelEffectActors.Add(Bolt.Uid, Effect);
    }
    if (!ImportedLevel.Effects.Particles.IsEmpty() || !ImportedLevel.Effects.Bolts.IsEmpty())
        UE_LOG(LogRedFactionLevelEffects, Log, TEXT("%s: %d emitters, %d bolts, %d without what they need"), *ImportedLevel.LogicalFileName,
            ImportedLevel.Effects.Particles.Num(), ImportedLevel.Effects.Bolts.Num(), Failed);
}

void ARedFactionImportedLevelActor::DestroyImportedLevelEffects()
{
    for (const auto& Effect : LevelEffectActors)
        if (AActor* Actor = Effect.Value.Get()) Actor->Destroy();
    LevelEffectActors.Reset();
    LevelEffectGeneration = INDEX_NONE;
}

void ARedFactionImportedLevelActor::SetImportedLevelEffectEnabled(const int64 Uid, const bool bEnabled)
{
    MissionSwitches.Add(Uid, bEnabled);
    AActor* Actor = LevelEffectActors.FindRef(Uid).Get();
    if (auto* Emitter = Cast<ARedFactionWeaponParticleFxActor>(Actor)) Emitter->SetLevelEmitterEnabled(bEnabled);
    else if (auto* Bolt = Cast<ARedFactionLevelBoltActor>(Actor)) Bolt->SetBoltEnabled(bEnabled);
}

// ---- Cutscenes -------------------------------------------------------------

bool ARedFactionImportedLevelActor::StartImportedCutscene(const int64 EventUid)
{
    using namespace RedFactionLevelEffectsPrivate;
    const int32 Index = ImportedLevel.Effects.Cutscenes.IndexOfByPredicate(
        [EventUid](const FRedFactionCutscene& Scene) { return Scene.Uid == EventUid; });
    auto* Controller = UGameplayStatics::GetPlayerController(this, 0);
    if (Index == INDEX_NONE || ImportedCutscene.IsSet() || GetNetMode() != NM_Standalone || !Controller || !GetWorld()) return false;
    const FRedFactionCutscene& Scene = ImportedLevel.Effects.Cutscenes[Index];
    if (Scene.Shots.IsEmpty()) return false;

    FActorSpawnParameters Parameters;
    Parameters.Owner = this;
    Parameters.ObjectFlags |= RF_Transient;
    auto* Camera = GetWorld()->SpawnActor<ACameraActor>(GetActorLocation(), FRotator::ZeroRotator, Parameters);
    if (!Camera) return false;
    int32 Width = 0, Height = 0;
    Controller->GetViewportSize(Width, Height);
    Camera->GetCameraComponent()->bConstrainAspectRatio = false;
    Camera->GetCameraComponent()->SetFieldOfView(WidenFieldOfView(Scene.FieldOfView, Height > 0 ? static_cast<float>(Width) / Height : 16.0f / 9.0f));

    FImportedCutsceneRun Run;
    Run.SceneIndex = Index;
    Run.Camera = Camera;
    if (ARedFactionBrowserCharacter* Player = GetImportedMissionPlayer())
    {
        Run.Player = Player;
        Run.bPlayerWasHidden = Player->IsHidden();
        Player->GetCharacterMovement()->StopMovementImmediately();
        Player->DisableInput(Controller);
        if (Scene.bHidePlayer) Player->SetActorHiddenInGame(true);
    }
    // Voices and music stop, and nothing in the air reaches the picture.
    for (const auto& Entry : MissionVoicesByEventUid)
        if (UAudioComponent* Voice = Entry.Value.Component.Get()) Voice->Stop();
    if (UAudioComponent* Music = MissionMusic.Get()) Music->Stop();
    for (TActorIterator<ARedFactionWeaponProjectileActor> It(GetWorld()); It; ++It) It->Destroy();
    if (const FString Track = CutsceneMusic(ImportedLevel.LogicalFileName); !Track.IsEmpty())
    {
        FRedFactionLevelEvent Sound;
        Sound.EventUid = EventUid;
        Sound.Kind = ERedFactionLevelEventKind::MusicStart;
        Sound.TypeName = TEXT("Cutscene");
        StartImportedMissionVoice(Sound, Track, 0.0f);
    }
    ImportedCutscene = Run;
    Controller->SetCinematicMode(true, false, true, true, true);
    Controller->SetViewTarget(Camera);
    UE_LOG(LogRedFactionLevelEffects, Log, TEXT("Cutscene %lld begins: %d shots"), static_cast<long long>(EventUid), Scene.Shots.Num());
    BeginImportedCutsceneShot();
    return true;
}

void ARedFactionImportedLevelActor::BeginImportedCutsceneShot()
{
    FImportedCutsceneRun& Run = *ImportedCutscene;
    ++Run.ShotIndex;
    const TArray<FRedFactionCutsceneShot>& Shots = ImportedLevel.Effects.Cutscenes[Run.SceneIndex].Shots;
    if (!Shots.IsValidIndex(Run.ShotIndex)) { StopImportedCutscene(true); return; }
    const int64 Uid = Shots[Run.ShotIndex].TriggerUid;
    if (Uid <= 0) return;
    // What belongs to the picture: a trigger, an event or a mover. Any of them
    // may end the cutscene or the level, so nothing here is used afterwards.
    const int32 Trigger = ImportedLevel.Triggers.IndexOfByPredicate([Uid](const auto& Record) { return Record.TriggerUid == Uid; });
    if (Trigger != INDEX_NONE) ActivateImportedTriggerMissionLinks(Trigger, GetImportedMissionPlayer());
    else if (ImportedLightingEventIndexByUid.Contains(Uid)) ActivateImportedMissionEvent(Uid);
    else if (IsImportedMoverTargetAvailable(Uid)) DispatchImportedMoverTarget(Uid, true);
}

void ARedFactionImportedLevelActor::UpdateImportedCutscene(const float DeltaSeconds)
{
    if (!ImportedCutscene.IsSet()) return;
    const FRedFactionCutscene* Scene = ImportedLevel.Effects.Cutscenes.IsValidIndex(ImportedCutscene->SceneIndex)
        ? &ImportedLevel.Effects.Cutscenes[ImportedCutscene->SceneIndex] : nullptr;
    ACameraActor* Camera = ImportedCutscene->Camera.Get();
    if (!Scene || !Camera || !Scene->Shots.IsValidIndex(ImportedCutscene->ShotIndex)) { StopImportedCutscene(true); return; }
    ImportedCutscene->ShotSeconds += DeltaSeconds;
    // Time left over belongs to the next shot; the recording runs along.
    while (ImportedCutscene.IsSet() && ImportedCutscene->ShotSeconds >= Scene->Shots[ImportedCutscene->ShotIndex].GetSeconds())
    {
        const int64 Generation = GetImportedLevelGeneration();
        ImportedCutscene->ShotSeconds -= Scene->Shots[ImportedCutscene->ShotIndex].GetSeconds();
        BeginImportedCutsceneShot();
        if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return;
    }
    if (!ImportedCutscene.IsSet()) return;

    const FRedFactionCutsceneShot& Shot = Scene->Shots[ImportedCutscene->ShotIndex];
    const FRedFactionCutsceneCamera* Pose = ImportedLevel.Effects.Cameras.FindByPredicate(
        [&Shot](const FRedFactionCutsceneCamera& Record) { return Record.Uid == Shot.CameraUid; });
    if (!Pose) return;
    FVector Location = Pose->Position;
    const FRedFactionCutscenePath* Path = ImportedLevel.Effects.Paths.FindByPredicate(
        [&Shot](const FRedFactionCutscenePath& Record) { return Record.Name.Equals(Shot.PathName, ESearchCase::IgnoreCase); });
    const float OnPath = ImportedCutscene->ShotSeconds - Shot.WaitBefore;
    if (Path && Path->Points.Num() == 4 && Shot.PathSeconds > 0.0f && OnPath >= 0.0f)
    {
        const double T = FMath::Clamp(static_cast<double>(OnPath) / Shot.PathSeconds, 0.0, 1.0), Rest = 1.0 - T;
        Location = Path->Points[0] * (Rest * Rest * Rest) + Path->Points[1] * (3.0 * Rest * Rest * T) +
            Path->Points[2] * (3.0 * Rest * T * T) + Path->Points[3] * (T * T * T);
    }
    Location = GetActorTransform().TransformPosition(Location);
    FRotator Rotation = (GetActorQuat() * Pose->Rotation.Quaternion()).Rotator();
    FVector Target;
    if (Shot.LookAtUid > 0 && ResolveImportedMissionPosition(Shot.LookAtUid, Target) && !Target.Equals(Location, 1.0))
        Rotation = (Target - Location).Rotation();
    Camera->SetActorLocationAndRotation(Location, Rotation);
}

void ARedFactionImportedLevelActor::StopImportedCutscene(const bool bTellLevel)
{
    if (!ImportedCutscene.IsSet()) return;
    const FImportedCutsceneRun Run = *ImportedCutscene;
    ImportedCutscene.Reset();
    auto* Controller = GetWorld() ? UGameplayStatics::GetPlayerController(this, 0) : nullptr;
    ARedFactionBrowserCharacter* Player = Run.Player.Get();
    if (Player)
    {
        if (Controller) Player->EnableInput(Controller);
        Player->SetActorHiddenInGame(Run.bPlayerWasHidden);
    }
    if (Controller)
    {
        Controller->SetCinematicMode(false, false, true, true, true);
        if (Controller->GetPawn()) Controller->SetViewTarget(Controller->GetPawn());
    }
    if (ACameraActor* Camera = Run.Camera.Get()) Camera->Destroy();
    if (!bTellLevel) return;
    UE_LOG(LogRedFactionLevelEffects, Log, TEXT("The cutscene is over"));
    const int64 Generation = GetImportedLevelGeneration();
    for (int32 Index = 0; Index < ImportedLevel.Events.Num(); ++Index)
    {
        if (ImportedLevel.Events[Index].Kind != ERedFactionLevelEventKind::WhenCutsceneOver) continue;
        DispatchImportedMissionEventFromUpdate(Index);
        if (IsActorBeingDestroyed() || GetImportedLevelGeneration() != Generation) return;
    }
}

// ---- Alarm and the end of the game -----------------------------------------

void ARedFactionImportedLevelActor::SetImportedAlarmSiren(const FRedFactionLevelEvent& Event, const bool bOn)
{
    FImportedMissionVoice Previous;
    MissionVoicesByEventUid.RemoveAndCopyValue(Event.EventUid, Previous);
    if (UAudioComponent* Voice = Previous.Component.Get()) { Voice->Stop(); Voice->DestroyComponent(); }
    if (!bOn || GetNetMode() == NM_DedicatedServer) return;
    // Entry 28 of sounds.tbl. The handler repeats it until it is told to stop.
    USoundWaveProcedural* Wave = nullptr;
    FString Error;
    if (!FRedFactionGlobalSoundRuntime::CreateStreamedSoundWave(this, TEXT("alarm_01.wav"), Wave, Error, true, this) || !Wave) return;
    auto* Component = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    Component->bAutoActivate = false;
    Component->bAutoDestroy = false;
    Component->bStopWhenOwnerDestroyed = true;
    Component->SetSound(Wave);
    FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Component, 15.0f, 1.0f);
    Component->SetVolumeMultiplier(0.8f);
    Component->SetWorldLocation(GetActorTransform().TransformPosition(Event.Position));
    Component->RegisterComponent();
    Component->Play();
    Component->SetPaused(bImportedWorldPaused);
    MissionVoicesByEventUid.FindOrAdd(Event.EventUid).Component = Component;
}

void ARedFactionImportedLevelActor::EndImportedGame(const FString& Name)
{
    auto* Controller = Cast<ARedFactionBrowserPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
    if (bMissionLost || GetNetMode() != NM_Standalone || !Controller) return;
    bMissionLost = true;
    UE_LOG(LogRedFactionLevelEffects, Log, TEXT("The game ends: %s"), *Name);
    Controller->ShowEndgame(Name);
}

void ARedFactionImportedLevelActor::UpdateImportedEndgameDeaths()
{
    if (bMissionLost || bImportedWorldPaused) return;
    for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
    {
        if (!Entity.bEndsGameIfKilled || MissionSwitches.Contains(Entity.EntityUid)) continue;
        const ARedFactionBrowserCharacter* Character = ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid);
        if (!Character || !Character->IsCombatDead()) continue;
        EndImportedGame(Entity.ScriptName);
        return;
    }
}
