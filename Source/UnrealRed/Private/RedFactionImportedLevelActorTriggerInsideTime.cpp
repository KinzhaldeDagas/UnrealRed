#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "Engine/World.h"

void ARedFactionImportedLevelActor::AdvanceImportedTriggerClock(const float DeltaSeconds)
{
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() == NM_Client) return;
    if (FMath::IsFinite(DeltaSeconds))
        ImportedTriggerClockMilliseconds = FMath::Fmod(ImportedTriggerClockMilliseconds +
            FMath::Max(0.0, double(DeltaSeconds)) * 1000.0, double(FRedFactionTriggerInsideTime::ClockPeriodMilliseconds));
}

ERedFactionTriggerQueryResult ARedFactionImportedLevelActor::TestImportedTriggerEntity(
    const int32 InteractionIndex, AActor* Actor, const bool bExplicitUse, bool* bOutCommitted)
{
    if (bOutCommitted) *bOutCommitted = false;
    if (bImportedWorldPaused || !HasAuthority() || GetNetMode() == NM_Client ||
        !SceneInteractions.IsValidIndex(InteractionIndex) || !IsValid(Actor) || Actor->IsActorBeingDestroyed())
        return ERedFactionTriggerQueryResult::Rejected;
    const int32 TriggerIndex = SceneInteractions[InteractionIndex].SourceTriggerIndex;
    if (!ImportedLevel.Triggers.IsValidIndex(TriggerIndex) || !RuntimeTriggerInsideTimes.IsValidIndex(TriggerIndex) ||
        RuntimeTriggerStatePayload.LevelGeneration != GetImportedLevelGeneration() || IsImportedTriggerRetired(TriggerIndex))
        return ERedFactionTriggerQueryResult::Rejected;
    const auto& Trigger = ImportedLevel.Triggers[TriggerIndex];
    if (!bExplicitUse)
    {
        // 4BFBE0 filters pair creation; 4BE850 rejects unlinked policy-2
        // handles before the common query. These skips do NOT reset InsideTime.
        const auto* Pawn = Cast<APawn>(Actor);
        const auto* Character = Cast<ARedFactionBrowserCharacter>(Actor);
        if (!Pawn || (Character && (Character->IsMissionInactive() || Character->IsCombatDead())))
            return ERedFactionTriggerQueryResult::Rejected;
        // A match has players only. Bots stand in for them.
        const bool bPlayer = Pawn->IsPlayerControlled() || GetNetMode() != NM_Standalone;
        if ((Trigger.NpcActivationMode == 0 && !bPlayer) ||
            (Trigger.NpcActivationMode == 3 && bPlayer) || Trigger.NpcActivationMode == 4)
            return ERedFactionTriggerQueryResult::Rejected;
        if (Trigger.NpcActivationMode == 2)
        {
            const int64 Uid = Character ? Character->GetOriginalAISourceEntityUid() : 0;
            if (!Character || !Trigger.LinkedIds.ContainsByPredicate([Uid](int32 Link)
                { return int64(uint32(Link)) == Uid; })) return ERedFactionTriggerQueryResult::Rejected;
        }
    }
    const bool bAdmitted = IsImportedTriggerActivationEligible(TriggerIndex, Actor, bExplicitUse) &&
        IsActorInsideRuntimeTrigger(TriggerIndex, Actor);
    const auto Result = RuntimeTriggerInsideTimes[TriggerIndex].Query(bAdmitted,
        ImportedLevel.Triggers[TriggerIndex].InsideTimeSeconds, static_cast<int64>(ImportedTriggerClockMilliseconds));
    if (Result != ERedFactionTriggerQueryResult::Ready) return Result;
    bool bAirlockDelayed = false;
    if (!AdmitImportedAirlockQuery(TriggerIndex, Actor, bExplicitUse, bAirlockDelayed))
        return ERedFactionTriggerQueryResult::Rejected;
    if (bAirlockDelayed) return ERedFactionTriggerQueryResult::Ready;
    // Do not keep a reference into level arrays across mission dispatch.
    const bool bCommitted = ActivateImportedTriggerMissionLinks(InteractionIndex, Actor, bExplicitUse);
    if (bOutCommitted) *bOutCommitted = bCommitted;
    // RF504B30 returns1 after attempting commit even when commit returns0.
    // This result suppresses the auto fallback; it is not an effect receipt.
    return ERedFactionTriggerQueryResult::Ready;
}
