#pragma once

#include "CoreMinimal.h"

// RF.exe draws its HUD art one to one and only moves the items with the screen
// width: hud.tbl has a layout for 640, 800, 1024 and 1280. Up to 1280x1024 the
// HUD keeps that size. Larger screens, which the original never had, enlarge
// the 1280x1024 HUD with the screen, so it always takes up the same part of it.
struct FRedFactionHUDViewportFit
{
    float Scale = 1.0f;
    // The screen in HUD pixels. It covers the whole view at any shape.
    int32 Width = 640;
    int32 Height = 480;
    // The hud.tbl layout, by its width.
    int32 ProfileWidth = 640;

    static FRedFactionHUDViewportFit ForSize(const int32 ViewWidth, const int32 ViewHeight)
    {
        FRedFactionHUDViewportFit Fit;
        if (ViewWidth <= 0 || ViewHeight <= 0) return Fit;
        FIntPoint Layout(640, 480);
        for (const FIntPoint Size : {FIntPoint(800, 600), FIntPoint(1024, 768), FIntPoint(1280, 1024)})
            if (ViewWidth >= Size.X && ViewHeight >= Size.Y) Layout = Size;
        const float Room = FMath::Min(float(ViewWidth) / Layout.X, float(ViewHeight) / Layout.Y);
        Fit.ProfileWidth = Layout.X;
        Fit.Scale = Layout.X == 1280 ? Room : FMath::Min(Room, 1.0f);
        Fit.Width = FMath::RoundToInt(ViewWidth / Fit.Scale);
        Fit.Height = FMath::RoundToInt(ViewHeight / Fit.Scale);
        return Fit;
    }

    // How far a hud.tbl item moves when the screen is Extra larger than its
    // layout: ammo stays at the right edge, damage marks at their own edges.
    static FIntPoint Shift(const int32 Coordinate, const FIntPoint& Extra)
    {
        switch (Coordinate)
        {
        case 6: case 7: case 8: case 9: case 11: case 14: case 15: case 16: case 17: case 24:
        case 33: // The message text is as wide as the screen allows.
            return FIntPoint(Extra.X, 0);
        case 20: return FIntPoint(Extra.X / 2, 0);
        case 21: return FIntPoint(0, Extra.Y / 2);
        case 22: return FIntPoint(Extra.X / 2, Extra.Y);
        case 23: return FIntPoint(Extra.X, Extra.Y / 2);
        case 36: case 37: return FIntPoint(0, Extra.Y);
        default: return FIntPoint::ZeroValue;
        }
    }
};
