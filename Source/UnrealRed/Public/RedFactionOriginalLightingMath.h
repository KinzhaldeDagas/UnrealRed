#pragma once

#include "CoreMinimal.h"

// RF 529E90/529F40/5297F0 value arithmetic. Inputs are source-space floats;
// renderer active lists, masks, transforms and resource lifetimes belong to callers.
namespace RedFactionOriginalLightingMath
{
struct FPointTerms
{
    FVector3f DirectionToLight;
    float Distance;
    float Surface;
};

UNREALRED_API FVector3f PositionFromUnrealCentimeters(const FVector& Position);
UNREALRED_API FVector3f DirectionFromUnreal(const FVector& Direction);
UNREALRED_API FVector PositionToUnrealCentimeters(const FVector3f& Position);
UNREALRED_API float ChangingLightInterval(float Center, float Spread, float UnitSample);
UNREALRED_API float ChangingLightIntensity(float Slot6, float Slot9,
    float Elapsed, float Interval, bool bUsesSlot6State);
UNREALRED_API float Dot(const FVector3f& A, const FVector3f& B);
UNREALRED_API FPointTerms PointTerms(const FVector3f& Sample, const FVector3f& Normal,
    const FVector3f& LightPosition, float Range);
UNREALRED_API float TubeDistance(const FVector3f& Sample,
    const FVector3f& FirstEndpoint, const FVector3f& SecondEndpoint);
UNREALRED_API float TubeRange(float AuthoredRange);
UNREALRED_API void TubeEndpoints(const FVector3f& Center, const FVector3f& RawRight,
    float FullLength, FVector3f& FirstEndpoint, FVector3f& SecondEndpoint);
UNREALRED_API void SpotNegativeCosines(float InnerDegrees, float AdditionalDegrees,
    float& InnerNegativeCosine, float& OuterNegativeCosine);
UNREALRED_API float SpotAngular(float DirectionDot, float InnerNegativeCosine,
    float OuterNegativeCosine, bool bSquareAngularFactor);
}
