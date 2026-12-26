#pragma once

#include "CoreMinimal.h"

// The infrared display on the Rocket Launcher and Fusion Rocket Launcher.
// fp_*.v3c authors it with screen.tga, a 4x4 white placeholder that RF.exe
// replaces with this image every other frame (RF.exe 0x4eda50 / 0x4ee740).
namespace RedFactionWeaponMonitor
{
    inline constexpr int32 RocketLauncherWidth = 64;
    inline constexpr int32 RocketLauncherHeight = 48;
    inline constexpr int32 FusionLauncherSize = 64;
    inline constexpr float HorizontalFieldOfViewDegrees = 45.0f;
    inline constexpr float RangeCentimeters = 1300.0f;
    inline constexpr float MinimumViewCosine = 0.17f;
    // entity.tbl authors 90 for every class that sets $Body Temperature(F).
    inline constexpr float BodyTemperature = 90.0f;
    inline constexpr float SelfIllumination = 0.7f;
    // A corpse cools linearly from body temperature (RF.exe 0x41e0a9).
    inline constexpr double CorpseCoolingSeconds = 500.0;

    // World-space triangle soup for one thermal body.
    struct FTarget
    {
        FVector Center = FVector::ZeroVector;
        float Radius = 0.0f;
        float Temperature = BodyTemperature;
        TArray<FVector> Vertices;
        TArray<int32> Indices;
    };

    float ResolveCorpseTemperature(double SecondsSinceDeath);

    // Heat left after range falloff, or a negative value when retail skips the target.
    float ResolveHeat(const FTransform& View, const FVector& Center, float Radius, float Temperature);

    // Black, through violet (75,0,200) and red (255,16,16), to white.
    FColor ResolveHeatColor(float Heat);

    // Returns the number of targets retail would draw. With none the screen is
    // plain black; otherwise black scanlines cover the silhouettes.
    int32 Render(const FTransform& View, int32 Width, int32 Height,
        TConstArrayView<FTarget> Targets, TArray<FColor>& OutPixels);
}
