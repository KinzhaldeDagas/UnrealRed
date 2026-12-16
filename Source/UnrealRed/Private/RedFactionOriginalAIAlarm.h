#pragma once
#include "CoreMinimal.h"

// Local native effects are distinct from outer event-graph continuation.
enum class ERedFactionOriginalAIAlarmOutcome : uint8
{
    Completed,
    EffectsUnavailable,
    OwnerChanged
};
struct FRedFactionOriginalAIAlarmResult
{
    ERedFactionOriginalAIAlarmOutcome Outcome = ERedFactionOriginalAIAlarmOutcome::Completed;
    FString Diagnostic;
    bool IsCurrent() const { return Outcome != ERedFactionOriginalAIAlarmOutcome::OwnerChanged; }
    bool AreEffectsComplete() const { return Outcome == ERedFactionOriginalAIAlarmOutcome::Completed; }
    void Unavailable(const FString& Error)
    {
        if (Outcome == ERedFactionOriginalAIAlarmOutcome::OwnerChanged) return;
        Outcome = ERedFactionOriginalAIAlarmOutcome::EffectsUnavailable;
        if (!Error.IsEmpty())
        {
            if (!Diagnostic.IsEmpty()) Diagnostic += TEXT("; ");
            Diagnostic += Error;
        }
    }
    void OwnerChanged(const FString& Error)
    {
        Outcome = ERedFactionOriginalAIAlarmOutcome::OwnerChanged;
        Diagnostic = Error;
    }
};
