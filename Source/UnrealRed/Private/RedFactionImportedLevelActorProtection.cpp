#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "Kismet/GameplayStatics.h"

namespace { constexpr int64 ProtectionClockPeriod = 1072800000; constexpr int64 ProtectionClockHalfPeriod = 536400000; }

bool ARedFactionImportedLevelActor::IsImportedProtectionCommonUid(const int64 Uid) const
{
    const int32 TriggerIndex = ImportedLevel.Triggers.IndexOfByPredicate(
        [Uid](const auto& Trigger) { return Trigger.TriggerUid == Uid; });
    if (IsImportedTriggerRetired(TriggerIndex)) return false;
    if (const auto* Common = ImportedEntityCommonObjects.Find(Uid))
        if (Common->LevelGeneration == GetImportedLevelGeneration() && Common->bRetired) return false;
    if (const auto* Common = ImportedClutterCommonObjects.Find(Uid))
        if (Common->LevelGeneration == GetImportedLevelGeneration() && Common->bRetired) return false;
    return ImportedLevel.Entities.ContainsByPredicate([Uid](const auto& E) { return E.EntityUid == Uid; }) ||
        ImportedLevel.Clutters.ContainsByPredicate([Uid](const auto& C) { return C.ClutterUid == Uid; }) ||
        ImportedLightingEventIndexByUid.Contains(Uid) ||
        ImportedLevel.Triggers.ContainsByPredicate([Uid](const auto& T) { return T.TriggerUid == Uid; }) ||
        ImportedLevel.MovingGroups.ContainsByPredicate([Uid](const auto& G) { return G.GetMoverUid() == Uid; }) ||
        ImportedLevel.MovingSolids.ContainsByPredicate([Uid](const auto& S) { return S.ObjectUid == Uid; }) ||
        ImportedLevel.Items.ContainsByPredicate([Uid](const auto& I) { return I.ItemUid == Uid; }) ||
        ImportedLevel.TargetMarkers.ContainsByPredicate([Uid](const auto& M) { return M.TargetUid == Uid; });
}

void ARedFactionImportedLevelActor::SetImportedActorProtection(AActor* Actor, const bool bEnable)
{
    if (!IsValid(Actor)) return;
    if (auto* Character = Cast<ARedFactionBrowserCharacter>(Actor)) Character->SetMissionDamageProtected(bEnable);
    else if (auto* Clutter = Cast<ARedFactionImportedMeshActor>(Actor)) Clutter->SetMissionDamageProtected(bEnable);
    else return;
    MissionProtectionActors.AddUnique(Actor);
}

void ARedFactionImportedLevelActor::SetImportedCommonProtection(const int64 Uid, const bool bEnable)
{
    if (!IsImportedProtectionCommonUid(Uid)) return;
    MissionCommonProtectionOverrides.Add(Uid, bEnable);
    SetImportedActorProtection(ResolveRuntimeCharacterForImportedEntity(Uid), bEnable);
    for (ARedFactionImportedMeshActor* Actor : SpawnedClutterActors)
        if (IsValid(Actor) && Actor->GetSourceClutterUid() == Uid) SetImportedActorProtection(Actor, bEnable);
}

void ARedFactionImportedLevelActor::ResetImportedMissionProtection()
{
    for (const auto& Actor : MissionProtectionActors)
    {
        if (auto* Character = Cast<ARedFactionBrowserCharacter>(Actor.Get())) Character->SetMissionDamageProtected(false);
        else if (auto* Clutter = Cast<ARedFactionImportedMeshActor>(Actor.Get())) Clutter->ClearMissionDamageProtection();
    }
    MissionProtectionActors.Reset();
    MissionCommonProtectionOverrides.Reset();
    MissionProtectionDeadlines.Reset();
    MissionProtectionClockMilliseconds = 0;
    MissionProtectionGeneration = INDEX_NONE;
}

bool ARedFactionImportedLevelActor::ApplyImportedMissionProtection(
    const FRedFactionLevelEvent& Event, const bool bEnable)
{
    if (!HasAuthority() || GetNetMode() != NM_Standalone || GetImportedLevelGeneration() <= 0) return false;
    if (MissionProtectionGeneration != GetImportedLevelGeneration())
    {
        ResetImportedMissionProtection();
        MissionProtectionGeneration = GetImportedLevelGeneration();
    }
    // RF +0x7C bit4 is shared mutable common-object state, not a stack of
    // protection leases. Reverse input never cancels this event's deadline.
    const bool bPlayerName = Event.ScriptName.Equals(TEXT("player"), ESearchCase::IgnoreCase);
    auto* Player = bPlayerName ? Cast<ARedFactionBrowserCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0)) : nullptr;
    if (bEnable && Event.RawFloatParameter0 > 0 && bPlayerName && !Player) return false;
    for (int64 Uid : Event.TargetUids) SetImportedCommonProtection(Uid, bEnable);
    if (bEnable && Event.RawFloatParameter0 > 0 &&
        (!bPlayerName || (Player && !Player->IsMissionDamageProtected())))
    {
        // Read the player flag AFTER linked common flags are set, before the
        // special name target is set. Repeated player activations do not extend
        // protection already present. Generic events do rearm their timer.
        const int64 Duration = static_cast<int64>(double(Event.RawFloatParameter0) * 1000.0 + 0.5);
        const int64 Now = static_cast<int64>(MissionProtectionClockMilliseconds);
        MissionProtectionDeadlines.Add(Event.EventUid, Duration <= ProtectionClockPeriod - Now
            ? Now + Duration : Duration - (ProtectionClockPeriod - Now));
    }
    if (bPlayerName) SetImportedActorProtection(Player, bEnable);
    return true;
}

void ARedFactionImportedLevelActor::AdvanceImportedMissionProtectionClock(const float DeltaSeconds)
{
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() != NM_Standalone) return;
    if (MissionProtectionGeneration != GetImportedLevelGeneration())
    {
        ResetImportedMissionProtection();
        MissionProtectionGeneration = GetImportedLevelGeneration();
    }
    if (FMath::IsFinite(DeltaSeconds)) MissionProtectionClockMilliseconds = FMath::Fmod(
        MissionProtectionClockMilliseconds + FMath::Max(0.0, double(DeltaSeconds)) * 1000.0, double(ProtectionClockPeriod));
}

void ARedFactionImportedLevelActor::UpdateImportedMissionProtection(const float DeltaSeconds)
{
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() != NM_Standalone) return;
    AdvanceImportedMissionProtectionClock(DeltaSeconds);
    const int64 Now = static_cast<int64>(MissionProtectionClockMilliseconds);
    for (const auto& Event : ImportedLevel.Events)
    {
        if (Event.Kind != ERedFactionLevelEventKind::MakeInvulnerable) continue;
        const int64* Deadline = MissionProtectionDeadlines.Find(Event.EventUid);
        if (Deadline && *Deadline >= 0 && (*Deadline <= Now
            ? Now - *Deadline <= ProtectionClockHalfPeriod : *Deadline - Now > ProtectionClockHalfPeriod))
        {
            // 0x500890 does NOT reset its replicator. Expired events clear the
            // common flag again on every later update, without forwarding links.
            ApplyImportedMissionProtection(Event, false);
        }
    }
}

bool ARedFactionImportedLevelActor::CaptureImportedCommonProtectionOverride(
    const ARedFactionBrowserCharacter* Character,bool& OutHasOverride,bool& OutProtected) const
{
    if (!HasAuthority() || !IsValid(Character))return false;
    const int64 SourceGeneration=GetImportedLevelGeneration();
    const int64 SourceUid=Character->GetOriginalAISourceEntityUid();
    const auto* CharacterWorld=Character->GetWorld();
    const auto* LevelWorld=GetWorld();
    //Do not retain pointers into the binding maps across World callbacks.
    const auto* Common=ImportedEntityCommonObjects.Find(SourceUid);
    const auto* Binding=RuntimeCharacterByImportedEntityUid.Find(SourceUid);
    if (!IsValid(Character) || IsActorBeingDestroyed() || !CharacterWorld || CharacterWorld!=LevelWorld ||
        GetImportedLevelGeneration()!=SourceGeneration || Character->GetOriginalAISourceEntityUid()!=SourceUid ||
        !Common || !Binding || Common->Character.Get()!=Character || Binding->Character.Get()!=Character ||
        Common->LevelGeneration!=SourceGeneration || Binding->LevelGeneration!=SourceGeneration ||
        Common->bRetired || Common->bSuspended)return false;
    const bool* Value=MissionCommonProtectionOverrides.Find(SourceUid);
    OutHasOverride=Value!=nullptr;
    OutProtected=Value?*Value:false; //Not a native clear when HasOverride=false.
    return true;
}

bool ARedFactionImportedLevelActor::IsImportedCommonProtectionOverrideCurrent(
    const ARedFactionBrowserCharacter* Character,const bool HasOverride,const bool Protected) const
{
    if (!HasAuthority() || !IsValid(Character) || IsActorBeingDestroyed())return false;
    const int64 Uid=Character->GetOriginalAISourceEntityUid();
    const int64 CurrentGeneration=GetImportedLevelGeneration();
    const auto* Common=ImportedEntityCommonObjects.Find(Uid);
    const auto* Binding=RuntimeCharacterByImportedEntityUid.Find(Uid);
    if (!Common || !Binding || Common->Character.Get()!=Character || Binding->Character.Get()!=Character ||
        Common->LevelGeneration!=CurrentGeneration || Binding->LevelGeneration!=CurrentGeneration ||
        Common->bRetired || Common->bSuspended)return false;
    const bool* Value=MissionCommonProtectionOverrides.Find(Uid);
    return HasOverride ? Value && *Value==Protected : Value==nullptr;
}

bool ARedFactionImportedLevelActor::RecordImportedCommonProtectionWrite(
    const ARedFactionBrowserCharacter* Character,const bool Protected)
{
    if (!HasAuthority() || !IsValid(Character) || IsActorBeingDestroyed())return false;
    const int64 Uid=Character->GetOriginalAISourceEntityUid();
    const int64 CurrentGeneration=GetImportedLevelGeneration();
    const auto* Common=ImportedEntityCommonObjects.Find(Uid);
    const auto* Binding=RuntimeCharacterByImportedEntityUid.Find(Uid);
    if (!Common || !Binding || Common->Character.Get()!=Character || Binding->Character.Get()!=Character ||
        Common->LevelGeneration!=CurrentGeneration || Binding->LevelGeneration!=CurrentGeneration ||
        Common->bRetired || Common->bSuspended)return false;
    MissionCommonProtectionOverrides.Add(Uid,Protected);
    return true;
}
