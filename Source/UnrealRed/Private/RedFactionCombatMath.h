#pragma once

#include "CoreMinimal.h"

namespace RedFactionCombat
{
    constexpr float RetailPiercingExitAdvanceCentimeters = 2.0f;
    constexpr float RetailUnitsToUnrealCentimeters = 100.0f;

    inline float ResolvePiercingDamageScale(
        const bool bPiercing,
        const float RemainingPower,
        const float AuthoredPower)
    {
        if (!bPiercing || AuthoredPower <= 0.0f)
        {
            return 1.0f;
        }

        // RF.exe 0x00511D90 scales the current contact before subtracting
        // one fifth of that object's common collision radius from the
        // projectile's mutable power pool.
        return 0.5f * (1.0f + RemainingPower / AuthoredPower);
    }

    inline float ConsumePiercingObjectPower(
        const float RemainingPower,
        const float TargetCollisionRadiusRfUnits)
    {
        return RemainingPower -
            FMath::Max(TargetCollisionRadiusRfUnits, 0.0f) * 0.2f;
    }

    inline float ConsumePiercingObjectPowerCentimeters(
        const float RemainingPower,
        const float TargetCollisionRadiusCentimeters)
    {
        return ConsumePiercingObjectPower(
            RemainingPower,
            TargetCollisionRadiusCentimeters /
                RetailUnitsToUnrealCentimeters);
    }

    inline bool ShouldRicochetPiercingShot(
        const FVector& TravelDirection,
        const FVector& ContactNormal,
        const float CosineThreshold)
    {
        const FVector SafeTravel = TravelDirection.GetSafeNormal();
        const FVector SafeNormal = ContactNormal.GetSafeNormal();
        if (SafeTravel.IsNearlyZero() || SafeNormal.IsNearlyZero())
        {
            return false;
        }

        // RF.exe 0x00511FF0 accepts ricochet when the absolute incidence
        // dot does not exceed cos(authored ricochet angle).
        const float AbsoluteIncidence = FMath::Abs(FVector::DotProduct(SafeTravel, SafeNormal));
        return AbsoluteIncidence <= CosineThreshold;
    }

    inline FVector ReflectPiercingShot(
        const FVector& TravelDirection,
        const FVector& ContactNormal)
    {
        const FVector SafeTravel = TravelDirection.GetSafeNormal();
        const FVector SafeNormal = ContactNormal.GetSafeNormal();
        if (SafeTravel.IsNearlyZero() || SafeNormal.IsNearlyZero())
        {
            return FVector::ZeroVector;
        }
        return SafeTravel.MirrorByVector(SafeNormal).GetSafeNormal();
    }

    inline float ResolvePiercingWorldTraversalCostCentimeters(
        const float SurfaceThicknessCentimeters)
    {
        // RF.exe 0x004CFA50 returns the distance to the nearest exit plus
        // 0.02 RF units, and advances the output point by that same amount.
        return FMath::Max(SurfaceThicknessCentimeters, 0.0f) +
            RetailPiercingExitAdvanceCentimeters;
    }

    inline FVector PerturbRicochetDirection(
        const FVector& ReflectedDirection,
        const float AbsoluteIncidence,
        const float AxialRandom,
        const float AzimuthRandom)
    {
        const FVector Forward = ReflectedDirection.GetSafeNormal();
        if (Forward.IsNearlyZero())
        {
            return FVector::ZeroVector;
        }

        // RF.exe 0x00511FF0 -> 0x005597C0 samples a unit vector in a
        // narrow cone around the perfect reflection. Its matrix builder uses
        // (Z, 0, -X) as the first basis row and Forward x BasisX as the second.
        const float MinimumAxial = FMath::Clamp(
            1.0f - FMath::Abs(AbsoluteIncidence) / 50.0f,
            -1.0f,
            1.0f);
        const float Axial = FMath::Lerp(
            MinimumAxial,
            1.0f,
            FMath::Clamp(AxialRandom, 0.0f, 1.0f));
        const float Azimuth = FMath::Clamp(AzimuthRandom, 0.0f, 1.0f) * UE_TWO_PI;
        const float Radial = FMath::Sqrt(FMath::Max(1.0f - FMath::Square(Axial), 0.0f));

        FVector BasisX;
        if (FMath::Abs(Forward.X) >= 0.0001f || FMath::Abs(Forward.Z) >= 0.0001f)
        {
            BasisX = FVector(Forward.Z, 0.0f, -Forward.X).GetSafeNormal();
        }
        else
        {
            BasisX = FVector::ForwardVector;
        }
        const FVector BasisY = FVector::CrossProduct(Forward, BasisX);
        return (
            BasisX * (FMath::Cos(Azimuth) * Radial) +
            BasisY * (FMath::Sin(Azimuth) * Radial) +
            Forward * Axial).GetSafeNormal();
    }

    inline FVector SampleSpreadDirection(const FVector& CenterDirection, const float SpreadDegrees)
    {
        const FVector Forward = CenterDirection.GetSafeNormal();
        if (Forward.IsNearlyZero() || SpreadDegrees <= 0.0f)
        {
            return Forward;
        }

        const float CosHalfAngle = FMath::Cos(FMath::DegreesToRadians(SpreadDegrees));
        const float AxialComponent = FMath::FRandRange(CosHalfAngle, 1.0f);
        const float Azimuth = FMath::FRand() * UE_TWO_PI;
        const float RadialComponent = FMath::Sqrt(FMath::Max(1.0f - FMath::Square(AxialComponent), 0.0f));

        FVector BasisX;
        FVector BasisY;
        Forward.FindBestAxisVectors(BasisX, BasisY);
        return (
            Forward * AxialComponent +
            BasisX * (FMath::Cos(Azimuth) * RadialComponent) +
            BasisY * (FMath::Sin(Azimuth) * RadialComponent)).GetSafeNormal();
    }
}
