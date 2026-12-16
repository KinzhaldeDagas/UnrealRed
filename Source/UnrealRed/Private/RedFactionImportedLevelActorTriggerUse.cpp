#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"

namespace
{
FVector UseCommonPosition(const ARedFactionBrowserCharacter& Character)
{
    return Character.GetActorLocation() - FVector::UpVector * Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
}
}

void ARedFactionImportedLevelActor::InitializeImportedAutoTriggerBindings()
{
    const int64 Generation = GetImportedLevelGeneration();
    if (!HasAuthority() || GetNetMode() != NM_Standalone || Generation <= 0 ||
        ImportedEntityInitializationGeneration != Generation || AutoTriggerBindingGeneration == Generation) return;
    ImportedAutoTriggerTargets.Reset();
    AutoTriggerBindingGeneration = Generation;
    for (int32 Index = 0; Index < ImportedLevel.Triggers.Num(); ++Index)
    {
        const auto& Trigger = ImportedLevel.Triggers[Index];
        if (!Trigger.bAutoTrigger || Trigger.bActivateOnLevelStart) continue;
        auto& Targets = ImportedAutoTriggerTargets.Add(Index);
        for (const int32 RawUid : Trigger.LinkedIds)
        {
            const int64 Uid = int64(uint32(RawUid));
            // RF47D5DF replaces the saved UID with a captured runtime handle.
            // Retain its weak identity once; never adopt a later UID replacement.
            if (auto* Character = ResolveRuntimeCharacterForImportedEntity(Uid)) Targets.Add({Uid, Character});
        }
    }
}

FRedFactionTriggerUseScanResult ARedFactionImportedLevelActor::ScanImportedTriggersForUse(AActor* Actor)
{
    FRedFactionTriggerUseScanResult Result;
    if (!HasAuthority() || GetNetMode() == NM_Client || bImportedWorldPaused || !IsValid(Actor)) return Result;
    const int64 Generation = GetImportedLevelGeneration();
    // Runtime creation appends to the list tail (504A0E..504A2F), so the RFL
    // creation order is authoritative, not the order of Door/HUD components.
    for (int32 SourceIndex = 0; SourceIndex < ImportedLevel.Triggers.Num(); ++SourceIndex)
    {
        if (ImportedLevel.Triggers[SourceIndex].bAutoTrigger) continue;
        const int32 InteractionIndex = SceneInteractions.IndexOfByPredicate([SourceIndex](const auto& Interaction)
            { return Interaction.SourceTriggerIndex == SourceIndex && Interaction.Kind != ERedFactionSceneInteractionKind::Ladder; });
        if (InteractionIndex == INDEX_NONE) continue;
        bool bCommitted = false;
        const auto Query = TestImportedTriggerEntity(InteractionIndex, Actor, true, &bCommitted);
        Result.AdmittedCount += Query == ERedFactionTriggerQueryResult::Ready ? 1 : 0;
        Result.CommittedCount += bCommitted ? 1 : 0;
        Result.bWaiting |= Query == ERedFactionTriggerQueryResult::Waiting;
        // A successful ordinary query never short-circuits the ordinary scan.
        if (Generation != GetImportedLevelGeneration() || IsActorBeingDestroyed() || !IsValid(Actor)) return Result;
    }
    if (Result.AdmittedCount == 0)
    {
        bool bCommitted = false;
        Result.bAutoMatched = ScanImportedAutoTriggersForUse(Actor, bCommitted);
        Result.AdmittedCount += Result.bAutoMatched ? 1 : 0;
        Result.CommittedCount += bCommitted ? 1 : 0;
    }
    return Result;
}

bool ARedFactionImportedLevelActor::ScanImportedAutoTriggersForUse(AActor* Actor, bool& bOutCommitted)
{
    bOutCommitted = false;
    const auto* Player = Cast<ARedFactionBrowserCharacter>(Actor);
    if (!Player || Player->IsCombatDead() || Player->IsMissionInactive() || bImportedWorldPaused ||
        !HasAuthority() || GetNetMode() != NM_Standalone || AutoTriggerBindingGeneration != GetImportedLevelGeneration()) return false;
    for (int32 Index = 0; Index < ImportedLevel.Triggers.Num(); ++Index)
    {
        if (!IsImportedTriggerActivationEligible(Index, Player, true, true)) continue;
        const auto* Targets = ImportedAutoTriggerTargets.Find(Index);
        if (!Targets) continue;
        const int32 InteractionIndex = SceneInteractions.IndexOfByPredicate([Index](const auto& Interaction)
            { return Interaction.SourceTriggerIndex == Index; });
        if (InteractionIndex == INDEX_NONE) continue;
        for (const auto& Target : *Targets)
        {
            const auto* Character = Target.Character.Get();
            if (!IsValid(Character) || Character->IsActorBeingDestroyed() ||
                Character != ResolveRuntimeCharacterForImportedEntity(Target.Uid) || Character->IsPlayerControlled() ||
                Character->IsCombatDead() || !Character->CharacterMetadata.bSentientEntityClass ||
                (Character->GetOriginalAIFriendlinessCode() != 1 && Character->GetOriginalAIFriendlinessCode() != 2)) continue;
            // Current UE character bodies express facing on their forward axis.
            // The source common-body matrix stores this direction in its third row.
            if (!IsRedFactionMutualUseGeometry(UseCommonPosition(*Player), Player->GetRetailCollisionRadiusCentimeters(),
                    Player->GetActorForwardVector(), UseCommonPosition(*Character), Character->GetRetailCollisionRadiusCentimeters(),
                    Character->GetActorForwardVector())) continue;
            // Dedicated auto Use calls commit directly: no trigger shape or
            // InsideTime query. Return after the first match even if commit fails.
            bOutCommitted = ActivateImportedTriggerMissionLinks(InteractionIndex, Actor, true, true);
            return true;
        }
    }
    return false;
}
