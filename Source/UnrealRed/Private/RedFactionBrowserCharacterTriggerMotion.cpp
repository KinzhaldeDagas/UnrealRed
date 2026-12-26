#include "RedFactionBrowserCharacter.h"
#include "Components/CapsuleComponent.h"

void ARedFactionBrowserCharacter::CaptureImportedTriggerMovement(float DeltaSeconds, FVector OldLocation, FVector OldVelocity)
{
    if (ImportedTriggerMotionFrame != GFrameCounter || bImportedTriggerMotionScanned)
    {
        ImportedTriggerMotionSegments.Reset();
        ImportedTriggerMotionFrame = GFrameCounter;
        bImportedTriggerMotionScanned = false;
    }
    if (bRuntimeMemoryReleased || bPreviewWorldPaused || bMissionInactive || IsActorBeingDestroyed() || IsCombatDead()) return;
    const FVector FootOffset = FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    FRedFactionTriggerMotionSegment Segment{OldLocation - FootOffset, GetActorLocation() - FootOffset};
    if (!Segment.Start.ContainsNaN() && !Segment.Predicted.ContainsNaN()) ImportedTriggerMotionSegments.Add(Segment);
}

TConstArrayView<FRedFactionTriggerMotionSegment> ARedFactionBrowserCharacter::GetImportedTriggerMotionSegments() const
{
    // A character can move after the level's tick. Its movement then belongs to
    // the next scan, and only to that one.
    const bool bCurrent = !bImportedTriggerMotionScanned &&
        (ImportedTriggerMotionFrame == GFrameCounter || ImportedTriggerMotionFrame + 1 == GFrameCounter);
    if (!bCurrent || bRuntimeMemoryReleased || bPreviewWorldPaused || bMissionInactive || IsCombatDead()) return {};
    const FVector Foot = GetActorLocation() - FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    if (!ImportedTriggerMotionSegments.IsEmpty() && !ImportedTriggerMotionSegments.Last().Predicted.Equals(Foot)) return {};
    return ImportedTriggerMotionSegments;
}
