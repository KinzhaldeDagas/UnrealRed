#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// Unreal look only. Gives the level's lamps candela values and fixture sizes
// from Content/RedFaction/Lighting/LightingProperties.json, which names the
// source of every figure. See docs/lighting/physical_lighting.md.
namespace RedFactionLightingPhysical
{
    struct FLamp
    {
        // Candela for an authored brightness of one.
        float CandelaPerBrightness = 0.0f;
        // What the real lamp of this class can emit.
        float MaximumCandela = 0.0f;
        float SourceRadiusCentimeters = 0.0f;
        float VolumetricScale = 1.0f;
        FName ClassName;
    };

    // One candela in the unitless intensity of an inverse-square light.
    inline constexpr float UnitlessPerCandela = 625.0f;

    // RF.LightingPhysical is on and the database was read.
    bool IsEnabled();

    FLamp DescribeLamp(const FRedFactionLevelLight& Light, float TubeLengthCentimeters);

    // Moves a nearly white lamp to within the database's distance of the
    // Planckian locus, at its own colour temperature. Coloured lamps stay.
    FLinearColor WhiteLampColor(const FLinearColor& Decoded);
}
