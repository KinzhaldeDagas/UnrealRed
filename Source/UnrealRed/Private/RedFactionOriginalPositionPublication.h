#pragma once
#include "CoreMinimal.h"
#include "RedFactionOriginalFacing.h"

class ARedFactionBrowserCharacter;

namespace RedFactionOriginalFacing
{
// FBatch has already committed 4BC330's native position/bounds/dirty prefix.
// Apply only the existing rigid model-origin/capsule host presentation suffix.
// The live cell supplies the position; caller snapshot values are not trusted.
FEffectResult PublishCommonPositionToHost(ARedFactionBrowserCharacter* Actor,
    const TSharedPtr<FState>& Cell, const FBodySnapshot& Body,
    TFunctionRef<bool()> IsFrameCurrent);
}
