#pragma once
#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

struct FRedFactionTriggerMotionSegment
{
    FVector Start = FVector::ZeroVector;
    FVector Predicted = FVector::ZeroVector;
};

// Box: RF physics current/predicted segment. Sphere: common position only.
// One-way boxes test the positive third-row face, moving against its normal.
bool IsRedFactionTriggerGeometryHit(const FRedFactionLevelTrigger& Trigger,
    const FVector& CommonPosition, const FVector& PhysicsStart, const FVector& PhysicsPredicted);
