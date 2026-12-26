#include "RedFactionImportedLevelActor.h"

#include "Components/AudioComponent.h"
#include "Algo/Count.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/Paths.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionCampaign.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionUnHideRuntime.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLevelMemory, Log, All);

namespace RedFactionLevelMemoryPrivate
{
    double ServerSeconds(const UWorld* World)
    {
        const AGameStateBase* State = World ? World->GetGameState() : nullptr;
        return State ? State->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0.0;
    }
}

// Saved games and levels the player returns to. The rows are those a player who
// joins a running match gets as well, plus what only a single player level has.

bool ARedFactionImportedLevelActor::CaptureLevelMemory(FRedFactionLevelMemory& Out) const
{
    const int64 Generation = GetImportedLevelGeneration();
    if (GetNetMode() != NM_Standalone || Generation <= 0 || !bImportedLevelReadyForNetworkGameplay ||
        ImportedEntityInitializationGeneration != Generation) return false;
    Out = FRedFactionLevelMemory();
    Out.LevelFile = FPaths::GetCleanFilename(ImportedLevel.LogicalFileName);
    Out.EventCount = ImportedLevel.Events.Num();
    Out.TriggerCount = ImportedLevel.Triggers.Num();
    Out.EntityCount = ImportedLevel.Entities.Num();
    const double Now = RedFactionLevelMemoryPrivate::ServerSeconds(GetWorld());

    Out.GeoOperations = UnrealGeoOperationHistory;
    Out.GlassBreaks = GlassBreakHistory;
    Out.Lights = RuntimeLightStates;
    Out.Clutter = RuntimeClutterStates;
    Out.Pickups = RuntimePickupStatePayload.States;
    Out.Triggers = RuntimeTriggerStatePayload.States;
    Out.Mission = RuntimeMissionStatePayload;
    if (MissionMusicState.LevelGeneration == Generation && MissionMusicState.Revision > 0) Out.MusicEventIndex = MissionMusicState.EventIndex;
    // The clock of the world starts again with the next one, so what is left
    // of a waiting time is kept instead of when it began.
    for (FRedFactionRuntimeTriggerState& State : Out.Triggers)
    {
        const float Passed = static_cast<float>(FMath::Max(Now - State.StateServerWorldTimeSeconds, 0.0));
        State.CooldownRemainingSeconds = FMath::Max(State.CooldownRemainingSeconds - Passed, 0.0f);
        State.ResetRemainingSeconds = FMath::Max(State.ResetRemainingSeconds - Passed, 0.0f);
    }
    for (FRedFactionRuntimePickupState& State : Out.Pickups)
        if (State.bRespawnPending && !State.bRespawnTimerPaused)
            State.RespawnRemainingSeconds = FMath::Max(State.RespawnRemainingSeconds -
                static_cast<float>(FMath::Max(Now - State.StateServerWorldTimeSeconds, 0.0)), 0.0f);

    for (const FRedFactionLevelEntity& Entity : ImportedLevel.Entities)
    {
        const FImportedEntityCommonObject* Common = ImportedEntityCommonObjects.Find(Entity.EntityUid);
        if (!Common || Common->LevelGeneration != Generation) continue;
        FRedFactionEntityMemory& Memory = Out.Entities.AddDefaulted_GetRef();
        Memory.Uid = Entity.EntityUid;
        const ARedFactionBrowserCharacter* Body = Common->Character.Get();
        // A sleeping body is neither dead nor somewhere else than before.
        Memory.bGone = Common->bRetired || Common->bPendingRemoval || (Body ? Body->IsCombatDead() : !Common->bSuspended);
        if (Memory.bGone || !Body) continue;
        Memory.Location = Body->GetActorLocation();
        Memory.Yaw = Body->GetActorRotation().Yaw;
        Memory.Life = Body->GetLifePoints();
        Memory.Armor = Body->GetArmorPoints();
        Memory.Friendliness = Body->GetOriginalAIFriendlinessCode();
    }

    CaptureVehicleMemory(Out);
    CaptureCreatureMemory(Out);
    Out.DetachedRiders = DetachedRiderUids;
    Out.LiquidDepths = MovedLiquidDepths;
    for (const FImportedLiquidMove& Move : ImportedLiquidMoves)
        if (Move.Generation == Generation && ImportedLevel.Rooms.IsValidIndex(Move.RoomIndex))
            Out.LiquidDepths.Add(ImportedLevel.Rooms[Move.RoomIndex].RoomId, Move.To);
    if (MovingGeometryActor) MovingGeometryActor->CaptureMemory(Out);

    for (const FPendingImportedLightingEvent& Pending : PendingImportedLightingEvents)
    {
        if (Pending.LevelGeneration != Generation) continue;
        FRedFactionPendingEventMemory& Memory = Out.PendingEvents.AddDefaulted_GetRef();
        Memory.EventUid = Pending.EventUid;
        Memory.RemainingSeconds = Pending.RemainingDelaySeconds;
        Memory.bMissionGraph = Pending.bMissionGraphDispatch;
        Memory.TriggerUid = Pending.TriggerUid;
        Memory.bForward = Pending.bForward;
    }
    for (const auto& Timer : MissionCyclicTimers)
    {
        FRedFactionTimerMemory& Memory = Out.Timers.Add(Timer.Key);
        Memory.bEnabled = Timer.Value.bEnabled;
        Memory.FiredCount = Timer.Value.FiredCount;
        Memory.RemainingSeconds = Timer.Value.RemainingSeconds;
    }
    Out.FiredMonitors = FiredMissionMonitorUids;
    Out.FiredWhenDead = FiredWhenDeadEventUids;
    if (RemovedImportedEventGeneration == Generation)
    {
        Out.RemovedEvents = RemovedImportedEventUids;
        Out.RemovedEvents.Append(PendingRemovedImportedEventUids);
    }
    if (TriggerAttachmentGeneration == Generation)
        for (const auto& Attachment : ImportedTriggerAttachments)
            if (Attachment.Value.bRetired || Attachment.Value.bPendingRemoval) Out.RetiredTriggers.Add(Attachment.Key);
    Out.WatchedHealth = MissionWatchedHealthByUid;
    Out.Goals = MissionGoals;
    Out.Switches = MissionSwitches;
    for (const auto& Radius : MissionNavigationPointRadii)
        if (ImportedLevel.NavigationPoints.IsValidIndex(Radius.Key))
            Out.NavigationRadii.Add(Radius.Key, ImportedLevel.NavigationPoints[Radius.Key].RawFloatAfterPosition);
    if (MissionVisibilityGeneration == Generation)
    {
        Out.Inactive = MissionCommonInactiveOverrides;
        for (const auto& State : UnHideRuntimeByUid)
            if (State.Value && State.Value->IsShowPending()) Out.PendingUnHide.Add(State.Key);
    }
    if (MissionProtectionGeneration == Generation)
    {
        Out.Protected = MissionCommonProtectionOverrides;
        Out.ProtectionDeadlines = MissionProtectionDeadlines;
    }
    Out.ProtectionClock = MissionProtectionClockMilliseconds;
    if (const auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>())
        Out.CountdownSeconds = State->GetRetailMissionCountdownRemainingSeconds();
    Out.SkyAxis = RuntimeSkyboxRotationAxis;
    Out.SkySpeed = RuntimeSkyboxRotationDegreesPerSecond;
    Out.SkyAngle = RuntimeSkyboxRotationAngleDegrees;
    if (MissionPreviousGravityZ.IsSet() && GetWorld()->GetWorldSettings())
    {
        Out.bHasGravity = true;
        Out.GravityZ = GetWorld()->GetWorldSettings()->WorldGravityZ;
    }
    return true;
}

bool ARedFactionImportedLevelActor::CanRestoreLevelMemory() const
{
    const int64 Generation = GetImportedLevelGeneration();
    return Generation > 0 && bImportedLevelReadyForNetworkGameplay && StartupTriggerGeneration == Generation && !bDispatchingStartupTriggers;
}

bool ARedFactionImportedLevelActor::RestoreLevelMemory(const FRedFactionLevelMemory& Memory, FString& OutError)
{
    if (!CanRestoreLevelMemory()) { OutError = TEXT("The level is not ready."); return false; }
    if (!Memory.LevelFile.Equals(FPaths::GetCleanFilename(ImportedLevel.LogicalFileName), ESearchCase::IgnoreCase) ||
        Memory.EventCount != ImportedLevel.Events.Num() || Memory.TriggerCount != ImportedLevel.Triggers.Num() ||
        Memory.EntityCount != ImportedLevel.Entities.Num())
    {
        OutError = TEXT("The level file is another one than when the game was saved.");
        return false;
    }
    const int64 Generation = GetImportedLevelGeneration();
    const double Now = RedFactionLevelMemoryPrivate::ServerSeconds(GetWorld());

    // The walls first: later rows look at what stands.
    if (!Memory.GeoOperations.IsEmpty() || !Memory.GlassBreaks.IsEmpty())
    {
        GlassBreakHistory = Memory.GlassBreaks;
        LastObservedGlassBreakSequence = INDEX_NONE;
        for (FRedFactionGlassBreakRecord& Record : GlassBreakHistory)
        {
            Record.LevelGeneration = Generation;
            Record.ServerWorldTimeSecondsAtBreak = -1.0;
            LastObservedGlassBreakSequence = FMath::Max(LastObservedGlassBreakSequence, Record.Sequence);
        }
        NextGlassBreakSequence = LastObservedGlassBreakSequence + 1;
        TArray<FUnrealGeoOperationRecord> Operations = Memory.GeoOperations;
        FString GeoError;
        if (!ReplayUnrealGeoOperations(Operations, GeoError))
        {
            GlassBreakHistory.Reset();
            NextGlassBreakSequence = 0;
            LastObservedGlassBreakSequence = INDEX_NONE;
            UE_LOG(LogRedFactionLevelMemory, Warning, TEXT("%s: holes in walls and glass could not be restored: %s"), *Memory.LevelFile, *GeoError);
        }
    }

    const auto SameRows = [](const auto& Saved, const auto& Live, const auto UidOf)
    {
        if (Saved.Num() != Live.Num()) return false;
        for (int32 Index = 0; Index < Saved.Num(); ++Index) if (Saved[Index].*UidOf != Live[Index].*UidOf) return false;
        return true;
    };
    if (SameRows(Memory.Lights, RuntimeLightStates, &FRedFactionRuntimeLightState::LightUid))
    {
        RuntimeLightStates = Memory.Lights;
        for (auto& State : RuntimeLightStates) State.LevelGeneration = Generation;
        OnRep_RuntimeLightStates();
    }
    if (SameRows(Memory.Clutter, RuntimeClutterStates, &FRedFactionRuntimeClutterState::ClutterUid))
    {
        RuntimeClutterStates = Memory.Clutter;
        for (auto& State : RuntimeClutterStates)
        {
            State.LevelGeneration = Generation;
            if (auto* Common = State.bDestroyed ? ImportedClutterCommonObjects.Find(State.ClutterUid) : nullptr) Common->bRetired = true;
        }
        OnRep_RuntimeClutterStates();
    }
    if (SameRows(Memory.Pickups, RuntimePickupStatePayload.States, &FRedFactionRuntimePickupState::ItemUid))
    {
        RuntimePickupStatePayload.States = Memory.Pickups;
        for (auto& State : RuntimePickupStatePayload.States) State.StateServerWorldTimeSeconds = Now;
        OnRep_RuntimePickupStates();
    }
    if (SameRows(Memory.Triggers, RuntimeTriggerStatePayload.States, &FRedFactionRuntimeTriggerState::TriggerUid))
    {
        RuntimeTriggerStatePayload.States = Memory.Triggers;
        for (auto& State : RuntimeTriggerStatePayload.States)
        {
            State.LevelGeneration = Generation;
            State.StateServerWorldTimeSeconds = Now;
        }
        OnRep_RuntimeTriggerStates();
    }
    {
        const int64 Revision = RuntimeMissionStatePayload.StateRevision;
        RuntimeMissionStatePayload = Memory.Mission;
        RuntimeMissionStatePayload.LevelGeneration = Generation;
        RuntimeMissionStatePayload.StateRevision = FMath::Max(Revision, Memory.Mission.StateRevision) + 1;
        OnRep_RuntimeMissionStates();
    }
    DetachedRiderUids = Memory.DetachedRiders;
    RestoreVehicleMemory(Memory);
    RestoreCreatureMemory(Memory);
    for (const auto& Depth : Memory.LiquidDepths) MoveImportedLiquid(Depth.Key, Depth.Value, 0.0f);
    if (MovingGeometryActor) MovingGeometryActor->RestoreMemory(Memory);

    for (const FRedFactionEntityMemory& Entity : Memory.Entities)
    {
        ARedFactionBrowserCharacter* Body = ResolveRuntimeCharacterForImportedEntity(Entity.Uid);
        if (!Body) continue;
        if (Entity.bGone)
        {
            QueueImportedEntityCommonObjectRemoval(Entity.Uid, Body, Generation);
            Body->SetActorHiddenInGame(true);
            Body->SetActorEnableCollision(false);
            Body->SetLifeSpan(0.001f);
            continue;
        }
        if (Entity.Life <= 0.0f) continue;
        if (!Entity.Location.Equals(Body->GetActorLocation(), 1.0f))
        {
            Body->SetActorLocationAndRotation(Entity.Location, FRotator(0.0f, Entity.Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
        }
        Body->RestoreVitals(Entity.Life, Entity.Armor);
        if (Entity.Friendliness != INDEX_NONE && Entity.Friendliness != Body->GetOriginalAIFriendlinessCode())
            Body->ApplyOriginalAISetFriendliness(Entity.Friendliness);
    }

    AActor* Player = GetImportedMissionPlayer();
    PendingImportedLightingEvents.Reset();
    for (const FRedFactionPendingEventMemory& Event : Memory.PendingEvents)
    {
        const int32* Index = ImportedLightingEventIndexByUid.Find(Event.EventUid);
        if (!Index) continue;
        FPendingImportedLightingEvent& Pending = PendingImportedLightingEvents.AddDefaulted_GetRef();
        Pending.EventIndex = *Index;
        Pending.EventUid = Event.EventUid;
        Pending.LevelGeneration = Generation;
        Pending.RemainingDelaySeconds = Event.RemainingSeconds;
        Pending.bMissionGraphDispatch = Event.bMissionGraph;
        Pending.TriggerUid = Event.TriggerUid;
        Pending.bForward = Event.bForward;
        Pending.Activator = Player;
    }
    MissionEffectGeneration = Generation;
    MissionCyclicTimers.Reset();
    for (const auto& Timer : Memory.Timers)
    {
        FImportedCyclicTimer& State = MissionCyclicTimers.Add(Timer.Key);
        State.bEnabled = Timer.Value.bEnabled;
        State.FiredCount = Timer.Value.FiredCount;
        State.RemainingSeconds = Timer.Value.RemainingSeconds;
    }
    FiredMissionMonitorUids = Memory.FiredMonitors;
    MissionWatchedHealthByUid = Memory.WatchedHealth;
    MissionGoals = Memory.Goals;
    MissionSwitches.Reset();
    for (const auto& Switch : Memory.Switches) SetImportedLevelEffectEnabled(Switch.Key, Switch.Value);
    for (const FRedFactionLevelEvent& Event : ImportedLevel.Events)
        if (Event.Kind == ERedFactionLevelEventKind::DefuseNuke && Memory.Switches.FindRef(Event.EventUid))
            if (auto* Browser = Cast<ARedFactionBrowserPlayerController>(GetWorld()->GetFirstPlayerController())) Browser->ShowBomb();
    WhenDeadMonitorGeneration = Generation;
    FiredWhenDeadEventUids = Memory.FiredWhenDead;
    for (const int64 Uid : Memory.RemovedEvents) QueueImportedEventRemoval(Uid);
    for (const int32 Trigger : Memory.RetiredTriggers) QueueImportedTriggerRemoval(Trigger);
    for (const auto& Radius : Memory.NavigationRadii)
    {
        if (!ImportedLevel.NavigationPoints.IsValidIndex(Radius.Key)) continue;
        float& Live = ImportedLevel.NavigationPoints[Radius.Key].RawFloatAfterPosition;
        MissionNavigationPointRadii.FindOrAdd(Radius.Key, Live);
        Live = Radius.Value;
    }

    EnsureImportedVisibilityGeneration();
    for (const auto& Common : Memory.Inactive)
        if (IsImportedCommonInactive(Common.Key) != Common.Value) SetImportedCommonInactive(Common.Key, Common.Value);
    for (const FRedFactionLevelEvent& Event : ImportedLevel.Events)
        if (Event.Kind == ERedFactionLevelEventKind::UnHide && Memory.PendingUnHide.Contains(Event.EventUid)) QueueImportedUnHide(Event, true);
    MissionProtectionGeneration = Generation;
    MissionProtectionClockMilliseconds = Memory.ProtectionClock;
    MissionCommonProtectionOverrides = Memory.Protected;
    MissionProtectionDeadlines = Memory.ProtectionDeadlines;

    if (auto* State = GetWorld()->GetGameState<ARedFactionMultiplayerGameState>())
    {
        if (Memory.CountdownSeconds > 0.0f) State->StartRetailMissionCountdown(Memory.CountdownSeconds);
        else State->ClearRetailMissionCountdown();
    }
    MissionLastCountdownSeconds = Memory.CountdownSeconds;
    RuntimeSkyboxRotationAxis = Memory.SkyAxis;
    RuntimeSkyboxRotationDegreesPerSecond = Memory.SkySpeed;
    RuntimeSkyboxRotationAngleDegrees = Memory.SkyAngle;
    if (AWorldSettings* Settings = Memory.bHasGravity ? GetWorld()->GetWorldSettings() : nullptr)
    {
        if (!MissionPreviousGravityZ.IsSet()) MissionPreviousGravityZ = Settings->WorldGravityZ;
        Settings->WorldGravityZ = Memory.GravityZ;
        Settings->bWorldGravitySet = true;
    }
    if (ImportedLevel.Events.IsValidIndex(Memory.MusicEventIndex) &&
        ImportedLevel.Events[Memory.MusicEventIndex].Kind == ERedFactionLevelEventKind::MusicStart)
    {
        MissionMusicState.LevelGeneration = Generation;
        MissionMusicState.EventIndex = Memory.MusicEventIndex;
        ++MissionMusicState.Revision;
        PresentImportedMissionSound(ImportedLevel.Events[Memory.MusicEventIndex], true);
    }
    UE_LOG(LogRedFactionLevelMemory, Log, TEXT("%s is as it was left: %d holes, %d panes, %d of %d characters gone, %d waiting events"),
        *Memory.LevelFile, Memory.GeoOperations.Num(), Memory.GlassBreaks.Num(),
        Algo::CountIf(Memory.Entities, [](const auto& Entity) { return Entity.bGone; }), Memory.Entities.Num(), Memory.PendingEvents.Num());
    OutError.Reset();
    return true;
}

void ARedFactionImportedLevelActor::ShowOrdinaryNote(const FString& Text, const float Seconds)
{
    OrdinaryHUDMessage = FRedFactionHUDMessageState();
    OrdinaryHUDMessage.Text = Text;
    OrdinaryHUDMessage.RemainingSeconds = OrdinaryHUDMessage.TotalSeconds = Seconds;
    OrdinaryHUDMessage.Sequence = ++NextHUDMessageSequence;
    OrdinaryHUDMessage.LevelGeneration = GetImportedLevelGeneration();
}

void ARedFactionMovingGeometryActor::CaptureMemory(FRedFactionLevelMemory& Out) const
{
    Out.MoverSeconds = MotionTimeSeconds;
    Out.MoverPickups = PickupEnabledByUid;
    for (const FRedFactionMoverRuntime& Mover : Movers)
    {
        FRedFactionMoverMemory& Memory = Out.Movers.AddDefaulted_GetRef();
        Memory.Uid = Mover.GetSource().GetMoverUid();
        Memory.CurrentKey = Mover.CurrentKey;
        Memory.TargetKey = Mover.TargetKey;
        Memory.TerminalKey = Mover.TerminalKey;
        Memory.Flags = Mover.Flags;
        Memory.RawPosition = Mover.RawPosition;
        Memory.AngleRadians = Mover.AngleRadians;
        Memory.Speed = Mover.Speed;
        Memory.ElapsedSeconds = Mover.ElapsedSeconds;
        Memory.TravelledDistance = Mover.TravelledDistance;
        Memory.RampSeconds = Mover.RampSeconds;
        Memory.WaitDeadlineMilliseconds = Mover.WaitDeadlineMilliseconds;
        Memory.TriggerUid = Mover.TriggerUid;
    }
}

void ARedFactionMovingGeometryActor::RestoreMemory(const FRedFactionLevelMemory& Saved)
{
    if (Saved.Movers.Num() != Movers.Num()) return;
    for (int32 Index = 0; Index < Movers.Num(); ++Index)
        if (Saved.Movers[Index].Uid != Movers[Index].GetSource().GetMoverUid()) return;
    MotionTimeSeconds = Saved.MoverSeconds;
    PickupEnabledByUid = Saved.MoverPickups;
    for (int32 Index = 0; Index < Movers.Num(); ++Index)
    {
        FRedFactionMoverRuntime& Mover = Movers[Index];
        const FRedFactionMoverMemory& Memory = Saved.Movers[Index];
        const int32 Keys = Mover.GetSource().Keys.Num();
        if (Memory.CurrentKey < 0 || Memory.CurrentKey >= Keys || Memory.TargetKey >= Keys || Memory.TerminalKey >= Keys) continue;
        Mover.CurrentKey = Memory.CurrentKey;
        Mover.TargetKey = Memory.TargetKey;
        Mover.TerminalKey = Memory.TerminalKey;
        Mover.Flags = Memory.Flags;
        Mover.RawPosition = Memory.RawPosition;
        Mover.AngleRadians = Memory.AngleRadians;
        Mover.Speed = Memory.Speed;
        Mover.ElapsedSeconds = Memory.ElapsedSeconds;
        Mover.TravelledDistance = Memory.TravelledDistance;
        Mover.RampSeconds = Memory.RampSeconds;
        Mover.WaitDeadlineMilliseconds = Memory.WaitDeadlineMilliseconds;
        Mover.TriggerUid = Memory.TriggerUid;
    }
    ++RuntimeRevision;
    FString Error;
    if (!ApplyPoses(0.0f, Error)) UE_LOG(LogRedFactionLevelMemory, Warning, TEXT("Doors and lifts could not be put back: %s"), *Error);
}
