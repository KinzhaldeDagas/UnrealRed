#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// Unreal look only; docs/lighting/upgrade_plan.md, phase 1. Every function
// gives the earlier result while RF.LightingPhase1 and RF.LightingPhysical are 0.
namespace RedFactionLightingPhase1
{
    bool IsEnabled();

    // The stored bytes are display colours, so they are decoded from sRGB.
    FLinearColor LampColor(const FColor& Stored);

    // Gives a byte-over-255 ambient colour the decoded tint at its old
    // brightness, which exposure and fill decisions were fitted to.
    FLinearColor AmbientTint(const FLinearColor& Undecoded);

    // The colour grade that goes with the decoded colours.
    float GradeSaturation();

    // Lights that repeat an earlier lit one exactly: same kind, place, aim,
    // colour, reach and current brightness. Lit[i] tells whether light i shines.
    TSet<int32> FindDuplicates(const TArray<FRedFactionLevelLight>& Lights,
        TFunctionRef<bool(int32)> IsLit, TFunctionRef<float(int32)> Brightness);
}
