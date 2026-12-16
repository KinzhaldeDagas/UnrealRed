#pragma once

#include "CoreMinimal.h"
#include "Misc/Paths.h"

namespace RedFactionWeaponImpactRouting
{
    constexpr float RetailMinimumLiquidSplashRadiusCentimeters = 50.0f;

    inline bool IsLiquidSurfaceTexture(const FString& SurfaceTextureName)
    {
        const FString TextureBaseName = FPaths::GetBaseFilename(SurfaceTextureName).ToLower();
        // Stock materials.tbl identifies the two liquid materials by these
        // bitmap prefixes. RF's contact branch checks the resolved material.
        return TextureBaseName.StartsWith(TEXT("wtr")) ||
            TextureBaseName.StartsWith(TEXT("lva"));
    }

    inline float ResolveLiquidSplashRadiusCentimeters(
        const float ProjectileCollisionRadiusCentimeters)
    {
        // RF.exe 0x0050B4D0 doubles projectile radius and clamps to 0.5 RF units.
        return FMath::Max(
            ProjectileCollisionRadiusCentimeters * 2.0f,
            RetailMinimumLiquidSplashRadiusCentimeters);
    }

    inline void ResolveImpactVclips(
        const bool bLiquidSurface,
        const bool bBulletLike,
        const float ProjectileCollisionRadiusCentimeters,
        const TArray<FString>& AuthoredNames,
        const TArray<float>& AuthoredRadii,
        TArray<FString>& OutNames,
        TArray<float>& OutRadii)
    {
        if (!bLiquidSurface)
        {
            OutNames = AuthoredNames;
            OutRadii = AuthoredRadii;
            return;
        }

        // RF's liquid crossing helper selects bullet_splash for projectile
        // kinds 1/2 and water_splash_medium for the remaining projectile kinds.
        OutNames = {bBulletLike ? TEXT("bullet_splash") : TEXT("water_splash_medium")};
        OutRadii = {ResolveLiquidSplashRadiusCentimeters(
            ProjectileCollisionRadiusCentimeters)};
    }
}
