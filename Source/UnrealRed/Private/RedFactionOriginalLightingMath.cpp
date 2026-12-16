#include "RedFactionOriginalLightingMath.h"

namespace RedFactionOriginalLightingMath
{
namespace
{
float Store(const double Value)
{
    volatile float Result = static_cast<float>(Value);
    return Result;
}

FVector3f Subtract(const FVector3f& A, const FVector3f& B)
{
    return {Store(static_cast<double>(A.X) - B.X), Store(static_cast<double>(A.Y) - B.Y),
        Store(static_cast<double>(A.Z) - B.Z)};
}

float Length(const FVector3f& Value)
{
    return FMath::Sqrt(Dot(Value, Value));
}

float NormalizeGetLength(FVector3f& Value)
{
    const float Magnitude = Length(Value);
    if (!(Magnitude > 0.0f))
    {
        // 5593B0 differs from 559280: fallback returns ONE, not original length.
        Value = FVector3f(1.0f, 0.0f, 0.0f);
        return 1.0f;
    }
    const float Reciprocal = Store(1.0 / Magnitude);
    Value = FVector3f(Store(static_cast<double>(Value.X) * Reciprocal),
        Store(static_cast<double>(Value.Y) * Reciprocal),
        Store(static_cast<double>(Value.Z) * Reciprocal));
    return Magnitude;
}
}

FVector3f PositionFromUnrealCentimeters(const FVector& Position)
{
    return {Store(Position.X / 100.0), Store(Position.Z / 100.0), Store(-Position.Y / 100.0)};
}

FVector3f DirectionFromUnreal(const FVector& Direction)
{
    return {Store(Direction.X), Store(Direction.Z), Store(-Direction.Y)};
}

FVector PositionToUnrealCentimeters(const FVector3f& Position)
{
    return {static_cast<double>(Position.X) * 100.0, -static_cast<double>(Position.Z) * 100.0,
        static_cast<double>(Position.Y) * 100.0};
}

float ChangingLightInterval(const float Center, const float Spread, const float UnitSample)
{
    // 47B080/47B540 retain base and width as wide temporaries before the
    // single duration store; do not round Center+sample*width first.
    const double Base = static_cast<double>(Center) - Spread;
    const double Width = static_cast<double>(Spread) * 2.0;
    const float Duration = Store(static_cast<double>(UnitSample) * Width + Base);
    return Duration < 0.100000001490116119384765625 ? 0.1f : Duration;
}

float ChangingLightIntensity(const float Slot6, const float Slot9,
    const float Elapsed, const float Interval, const bool bUsesSlot6State)
{
    // 47B540 interpolation branch: wide difference/product/division, one F32 result.
    const double Delta = (static_cast<double>(Slot6) - Slot9) * Elapsed / Interval;
    return Store(bUsesSlot6State ? static_cast<double>(Slot6) - Delta : Delta + Slot9);
}

float Dot(const FVector3f& A, const FVector3f& B)
{
    // 40D110 has one binary32 store after its ordered three-product sum.
    return Store((static_cast<double>(A.X) * B.X + static_cast<double>(A.Y) * B.Y) +
        static_cast<double>(A.Z) * B.Z);
}

FPointTerms PointTerms(const FVector3f& Sample, const FVector3f& Normal,
    const FVector3f& LightPosition, const float Range)
{
    FPointTerms Result;
    Result.DirectionToLight = Subtract(LightPosition, Sample);
    Result.Distance = NormalizeGetLength(Result.DirectionToLight);
    Result.Surface = Range > Result.Distance ? Dot(Normal, Result.DirectionToLight) : 0.0f;
    return Result;
}

float TubeRange(const float AuthoredRange)
{
    const float Range = Store(static_cast<double>(AuthoredRange) - 0.100000001490116119384765625);
    // 5276F5 store, then ordered <=0 test. Small positive radii stay small.
    return Range <= 0.0f ? 0.1f : Range;
}

void TubeEndpoints(const FVector3f& Center, const FVector3f& RawRight, const float FullLength,
    FVector3f& FirstEndpoint, FVector3f& SecondEndpoint)
{
    // 47B352..398: length/2 store, raw RIGHT row scale store, then +/- stores.
    const float HalfLength = Store(static_cast<double>(FullLength) * 0.5);
    const FVector3f Offset(Store(static_cast<double>(RawRight.X) * HalfLength),
        Store(static_cast<double>(RawRight.Y) * HalfLength),
        Store(static_cast<double>(RawRight.Z) * HalfLength));
    FirstEndpoint = FVector3f(Store(static_cast<double>(Center.X) + Offset.X),
        Store(static_cast<double>(Center.Y) + Offset.Y), Store(static_cast<double>(Center.Z) + Offset.Z));
    SecondEndpoint = Subtract(Center, Offset);
}

float TubeDistance(const FVector3f& Sample, const FVector3f& FirstEndpoint,
    const FVector3f& SecondEndpoint)
{
    FVector3f Segment = Subtract(SecondEndpoint, FirstEndpoint);
    const float SegmentLength = NormalizeGetLength(Segment);
    const float Projection = Dot(Subtract(Sample, FirstEndpoint), Segment);
    FVector3f Closest;
    if (Projection >= 0.0f)
    {
        if (SegmentLength >= Projection)
        {
            const FVector3f Offset(Store(static_cast<double>(Segment.X) * Projection),
                Store(static_cast<double>(Segment.Y) * Projection),
                Store(static_cast<double>(Segment.Z) * Projection));
            Closest = FVector3f(Store(static_cast<double>(FirstEndpoint.X) + Offset.X),
                Store(static_cast<double>(FirstEndpoint.Y) + Offset.Y),
                Store(static_cast<double>(FirstEndpoint.Z) + Offset.Z));
        }
        else Closest = SecondEndpoint;
    }
    else Closest = FirstEndpoint;
    return Length(Subtract(Closest, Sample));
}

void SpotNegativeCosines(const float InnerDegrees, const float AdditionalDegrees,
    float& InnerNegativeCosine, float& OuterNegativeCosine)
{
    // 47B2F3..324 uses widened *binary32* pi. No float store of the outer
    // degree sum occurs before multiplication/division and the radians store.
    constexpr double NativePi = 3.1415927410125732421875;
    const float InnerRadians = Store(static_cast<double>(InnerDegrees) * NativePi / 180.0);
    const float OuterRadians = Store((static_cast<double>(InnerDegrees) + AdditionalDegrees) * NativePi / 180.0);
    InnerNegativeCosine = -FMath::Cos(Store(static_cast<double>(InnerRadians) * 0.5));
    OuterNegativeCosine = -FMath::Cos(Store(static_cast<double>(OuterRadians) * 0.5));
}

float SpotAngular(const float DirectionDot, const float InnerNegativeCosine,
    const float OuterNegativeCosine, const bool bSquareAngularFactor)
{
    // 529BDC strict outer admission. Equality is outside, even for hard cones.
    if (!(OuterNegativeCosine > DirectionDot)) return 0.0f;
    float Result = 1.0f;
    if (InnerNegativeCosine <= DirectionDot)
    {
        const float Numerator = Store(static_cast<double>(DirectionDot) - InnerNegativeCosine);
        const float Denominator = Store(static_cast<double>(OuterNegativeCosine) - InnerNegativeCosine);
        Result = Store(1.0 - static_cast<double>(Numerator) / Denominator);
        if (bSquareAngularFactor) Result = Store(static_cast<double>(Result) * Result);
    }
    return Result;
}
}
