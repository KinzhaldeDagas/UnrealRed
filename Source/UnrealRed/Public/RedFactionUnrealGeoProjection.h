#pragma once

#include "CoreMinimal.h"

// Exact RF dominant-axis projection used by generated GeoMod surfaces and
// temporary impact chunks. RF positions are level units; imported UE positions
// are centimeters with (X,Y,Z) = (RF X,-RF Z,RF Y) * 100.
inline FVector2D BuildRedFactionGeomodDominantAxisUv(
    const FVector& UnrealPositionCentimeters,
    const FVector& UnrealNormal,
    const int32 TextureWidth,
    const int32 TextureHeight)
{
    constexpr double RfProjectionNumerator = 32.0;
    constexpr double UnrealCentimetersPerRfUnit = 100.0;
    constexpr int32 RfInvalidTextureDimensionFallback = 16;
    const double SafeWidth = static_cast<double>(
        TextureWidth > 0 ? TextureWidth : RfInvalidTextureDimensionFallback);
    const double SafeHeight = static_cast<double>(
        TextureHeight > 0 ? TextureHeight : RfInvalidTextureDimensionFallback);
    const FVector RfPosition(
        UnrealPositionCentimeters.X / UnrealCentimetersPerRfUnit,
        UnrealPositionCentimeters.Z / UnrealCentimetersPerRfUnit,
        -UnrealPositionCentimeters.Y / UnrealCentimetersPerRfUnit);
    const FVector RfNormal(
        UnrealNormal.X,
        UnrealNormal.Z,
        -UnrealNormal.Y);

    const double AbsX = FMath::Abs(RfNormal.X);
    const double AbsY = FMath::Abs(RfNormal.Y);
    const double AbsZ = FMath::Abs(RfNormal.Z);
    // Retail's strict comparisons make ties fall through Z, then Y, then X.
    const int32 DominantAxis = AbsX > AbsY && AbsX > AbsZ
        ? 0
        : (AbsY > AbsZ ? 1 : 2);
    static constexpr int32 PositiveUAxis[3] = {2, 0, 1};
    static constexpr int32 PositiveVAxis[3] = {1, 2, 0};
    int32 UAxis = PositiveUAxis[DominantAxis];
    int32 VAxis = PositiveVAxis[DominantAxis];
    if (RfNormal[DominantAxis] <= 0.0)
    {
        Swap(UAxis, VAxis);
    }

    return FVector2D(
        RfPosition[UAxis] * RfProjectionNumerator / SafeWidth,
        RfPosition[VAxis] * RfProjectionNumerator / SafeHeight);
}

