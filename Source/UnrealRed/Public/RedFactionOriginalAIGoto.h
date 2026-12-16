#pragma once

#include "CoreMinimal.h"

// ReadPosition3 stores C(raw)*100 in a double FVector. This reverses that
// representation without applying the imported level's World transform.
inline bool TryDecodeRedFactionGotoRawPosition(const FVector& LocalCentimeters, FVector3f& OutRaw)
{
    if (LocalCentimeters.ContainsNaN()) return false;
    const FVector Raw(LocalCentimeters.X / 100.0, LocalCentimeters.Z / 100.0,
        -LocalCentimeters.Y / 100.0);
    const double Limit = static_cast<double>(TNumericLimits<float>::Max());
    if (Raw.ContainsNaN() || FMath::Abs(Raw.X) > Limit ||
        FMath::Abs(Raw.Y) > Limit || FMath::Abs(Raw.Z) > Limit) return false;
    OutRaw = FVector3f(static_cast<float>(Raw.X), static_cast<float>(Raw.Y), static_cast<float>(Raw.Z));
    return true;
}

// Host availability is separate from 410ED0's native integer return. A known
// rejection (-1) still writes mode2/secondary1; a missing provider does not.
enum class ERedFactionOriginalAIGotoOutcome : uint8
{
    Completed,
    EffectsUnavailable,
    OwnerChanged
};

// Receipt bits for completed software phases; these are not native flag bits.
enum ERedFactionOriginalAIGotoEffect : uint32
{
    RedFactionGotoEventContextCleared = 1u << 0,
    RedFactionGotoEventTargetClearAttempted = 1u << 1,
    RedFactionGotoEntryActionCancelled = 1u << 2,
    RedFactionGotoEntryContextCleared = 1u << 3,
    RedFactionGotoDestinationWritten = 1u << 4,
    RedFactionGotoRouteAdmissionKnown = 1u << 5,
    RedFactionGotoAdmissionStateWritten = 1u << 6,
    RedFactionGotoSuccessFlagsWritten = 1u << 7,
    RedFactionGotoRetryDeadlineWritten = 1u << 8,
    RedFactionGotoRouteResetPrefix = 1u << 9,
    RedFactionGotoFinalModeWritten = 1u << 10,
    RedFactionGotoFinalSecondaryWritten = 1u << 11,
    RedFactionGotoMovementPrefix = 1u << 12,
    RedFactionGotoMovementComplete = 1u << 13,
    RedFactionGotoNativeRouteAdvanced = 1u << 14,
    RedFactionGotoHostMotionRequested = 1u << 15
};

struct FRedFactionOriginalAIGotoResult
{
    ERedFactionOriginalAIGotoOutcome Outcome = ERedFactionOriginalAIGotoOutcome::EffectsUnavailable;
    // Tick uses false outside the pending Goto / native mode2 owner. A handled
    // incomplete native phase must not fall through to Unreal navigation.
    bool bHandled = false;
    // An owned host continuation is real retained work, not native completion.
    bool bRequestRetained = false;
    bool bNativeReturnKnown = false;
    int32 NativeReturnCode = -1;
    //410ED0 completed its ordered writes/timestamps. The caller's ignored
    //435500/4355A0 postlude may still be unavailable independently.
    bool bNativeEntryComplete = false;
    //4FDD40's conditional movement postlude completed, or was natively
    //skipped after return -1. An unrelated completed Tick cannot set this.
    bool bNativeEventEffectsComplete = false;
    uint32 CommittedEffects = 0;
    FString Diagnostic;

    bool IsNativeEntryComplete() const
    { return bNativeReturnKnown && bNativeEntryComplete; }
    bool IsFullyComplete() const
    { return IsNativeEntryComplete() && bNativeEventEffectsComplete &&
        Outcome == ERedFactionOriginalAIGotoOutcome::Completed; }
    bool IsNativeAccepted() const { return bNativeReturnKnown && NativeReturnCode == 0; }
};
