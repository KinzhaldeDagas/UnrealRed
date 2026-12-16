#pragma once
#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// RF geometry segment mask3 (0x4D0220/0x4D0590/0x52F1B0).
// Operates on current imported surfaces, independently of UE collision actors.
UNREALRED_API bool IsRedFactionVisibilitySegmentObstructed(
    const TArray<FRedFactionMeshSection>& Sections, const FTransform& GeometryTransform,
    const FVector& WorldStart, const FVector& WorldEnd);
