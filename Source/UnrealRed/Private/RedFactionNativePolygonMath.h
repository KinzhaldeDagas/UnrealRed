#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"

// Native RF axes and units throughout; callers convert UE coordinates at the boundary.
namespace RedFactionNativePolygonMath
{
    FVector3f BuildRetryDirection(const FVector3f& Direction, float Threshold);

    bool ContainsProjectedPoint(
        TConstArrayView<FVector3f> Positions,
        const FVector3f& Normal,
        const FVector3f& Point);

    bool IsPointNearBoundary(
        TConstArrayView<FVector3f> Positions,
        const FVector3f& Point);
}
