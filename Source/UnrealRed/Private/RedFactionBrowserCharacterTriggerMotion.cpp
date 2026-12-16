#include "RedFactionBrowserCharacter.h"
#include "Components/CapsuleComponent.h"

void ARedFactionBrowserCharacter::CaptureImportedTriggerMovement(float DeltaSeconds, FVector OldLocation, FVector OldVelocity)
{
    if (ImportedTriggerMotionFrame != GFrameCounter)
    {
        ImportedTriggerMotionSegments.Reset();
        ImportedTriggerMotionFrame = GFrameCounter;
    }
    if (bRuntimeMemoryReleased || bPreviewWorldPaused || bMissionInactive || IsActorBeingDestroyed() || IsCombatDead()) return;
    const FVector FootOffset = FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    FRedFactionTriggerMotionSegment Segment{OldLocation - FootOffset, GetActorLocation() - FootOffset};
    if (!Segment.Start.ContainsNaN() && !Segment.Predicted.ContainsNaN()) ImportedTriggerMotionSegments.Add(Segment);
}

TConstArrayView<FRedFactionTriggerMotionSegment> ARedFactionBrowserCharacter::GetImportedTriggerMotionSegments() const
{
    if (ImportedTriggerMotionFrame != GFrameCounter || bRuntimeMemoryReleased || bPreviewWorldPaused || bMissionInactive || IsCombatDead()) return {};
    const FVector Foot = GetActorLocation() - FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    if (!ImportedTriggerMotionSegments.IsEmpty() && !ImportedTriggerMotionSegments.Last().Predicted.Equals(Foot)) return {};
    return ImportedTriggerMotionSegments;
}
