#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionTriggerGeometry.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

bool ARedFactionImportedLevelActor::IsActorInsideRuntimeTrigger(const int32 Index, const AActor* Actor) const
{
    if (!IsValid(Actor) || !ImportedLevel.Triggers.IsValidIndex(Index) || IsImportedTriggerRetired(Index)) return false;
    const auto Trigger = GetRuntimeImportedTrigger(Index);
    FVector Common = Actor->GetActorLocation();
    if (const auto* Character = Cast<ARedFactionBrowserCharacter>(Actor))
    {
        Common -= FVector::UpVector * Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        if (Trigger.bUseBoxVolume)
            for (const auto& Segment : Character->GetImportedTriggerMotionSegments())
                if (IsRedFactionTriggerGeometryHit(Trigger, Segment.Start, Segment.Start, Segment.Predicted)) return true;
    }
    return IsRedFactionTriggerGeometryHit(Trigger, Common, Common, Common);
}

void ARedFactionImportedLevelActor::UpdateImportedTriggerMovementScans()
{
    if (!GetWorld() || bImportedWorldPaused || !HasAuthority() || GetNetMode() != NM_Standalone) return;
    const int64 Generation = GetImportedLevelGeneration();
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> MovingCharacters;
    for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It; ++It)
        if (!It->IsActorBeingDestroyed() && !It->GetImportedTriggerMotionSegments().IsEmpty()) MovingCharacters.Add(*It);
    for (int32 Index = 0; Index < SceneInteractions.Num(); ++Index)
    {
        const auto& Interaction = SceneInteractions[Index];
        if (Interaction.Kind == ERedFactionSceneInteractionKind::Ladder || Interaction.SourceTriggerIndex == INDEX_NONE ||
            !ImportedLevel.Triggers.IsValidIndex(Interaction.SourceTriggerIndex) ||
            ImportedLevel.Triggers[Interaction.SourceTriggerIndex].bAutoTrigger) continue;
        TArray<TWeakObjectPtr<AActor>> Candidates;
        // Contact candidates must reach the common test even when their point
        // fails geometry/eligibility: RF resets the shared timer on that query.
        for (const auto& Overlap : Interaction.MissionTriggerOverlapCounts)
            if (Overlap.Value > 0 && Overlap.Key.IsValid()) Candidates.AddUnique(Overlap.Key);
        // UE can finish beyond a thin trigger without retaining an overlap.
        // Only intersecting movement creates an additional contact candidate;
        // unrelated distant actors must not reset every trigger in the level.
        for (const auto& WeakCharacter : MovingCharacters)
            if (auto* Character = WeakCharacter.Get(); Character &&
                IsActorInsideRuntimeTrigger(Interaction.SourceTriggerIndex, Character)) Candidates.AddUnique(Character);
        Candidates.Sort([](const auto& Left, const auto& Right)
            { return Left->GetUniqueID() < Right->GetUniqueID(); });
        for (const auto& WeakCandidate : Candidates)
        {
            if (auto* Actor = WeakCandidate.Get()) TestImportedTriggerEntity(Index, Actor, false);
            if (Generation != GetImportedLevelGeneration() || IsActorBeingDestroyed()) return;
        }
    }
}
