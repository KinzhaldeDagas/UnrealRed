#pragma once
#include "CoreMinimal.h"

struct FRedFactionTriggerUseScanResult
{
    int32 AdmittedCount = 0;
    int32 CommittedCount = 0;
    bool bWaiting = false;
    bool bAutoMatched = false;
};

// Inputs are common-object positions/radii and the native forward directions
// (matrix third rows), represented in the host's world coordinates.
bool IsRedFactionMutualUseGeometry(const FVector& PlayerPosition, float PlayerRadius,
    const FVector& PlayerForward, const FVector& TargetPosition, float TargetRadius, const FVector& TargetForward);
