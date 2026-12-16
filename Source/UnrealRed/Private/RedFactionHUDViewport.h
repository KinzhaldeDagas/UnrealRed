#pragma once

#include "CoreMinimal.h"

// Modern host policy. RF's native coordinate profiles and bitmap/font pixels
// are preserved separately; this is not a decoded retail widescreen transform.
struct FRedFactionHUDViewportFit
{
    float Scale = 1.0f;
    FVector2D Offset = FVector2D::ZeroVector;
    static constexpr int32 Width = 640;
    static constexpr int32 Height = 480;

    static FRedFactionHUDViewportFit ForSize(int32 ViewWidth, int32 ViewHeight)
    {
        FRedFactionHUDViewportFit Fit;
        if (ViewWidth <= 0 || ViewHeight <= 0) return Fit;
        Fit.Scale = FMath::Min(float(ViewWidth) / Width, float(ViewHeight) / Height);
        Fit.Offset = (FVector2D(ViewWidth, ViewHeight) - FVector2D(Width, Height) * Fit.Scale) * 0.5;
        return Fit;
    }
};
