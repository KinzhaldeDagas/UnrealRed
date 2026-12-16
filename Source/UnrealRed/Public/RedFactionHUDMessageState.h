#pragma once

#include "CoreMinimal.h"

// Local presentation snapshot. Sequence and level generation prevent an old HUD
// completion from retiring a replacement message or imported scene.
struct FRedFactionHUDMessageState
{
    FString Text;
    FString PersonaName;
    FString AudioFileName;
    float RemainingSeconds = 0;
    float TotalSeconds = 0;
    uint64 Sequence = 0;
    int64 LevelGeneration = 0;
    bool bVoicePlaying = false;
};

struct FRedFactionHUDPersonaOpacity
{
    float Current = 0;
    float Target = 0;
    void Activate() { Target = 1; }
    void Advance(float DeltaSeconds)
    {
        Current = Target >= Current ? Target : FMath::Max(Target, Current - FMath::Max(DeltaSeconds,0.0f)/0.75f);
    }
    void ObserveCompletion(bool bTimerElapsed, bool bVoicePlaying)
    {
        if (bTimerElapsed && !bVoicePlaying) Target = 0;
    }
};
