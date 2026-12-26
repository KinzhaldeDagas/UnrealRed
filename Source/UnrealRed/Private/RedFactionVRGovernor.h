#pragma once

#include "CoreMinimal.h"

// Keeps the headset at its 75 pictures a second: the 3D picture gets smaller
// before a frame gets late, and grows back when there is time left.
class FRedFactionVRGovernor
{
public:
    static constexpr float RefreshRate = 75.0f;
    // Of the 13.3 ms, the player needs a part of the graphics chip to turn and
    // bend every picture for the lenses.
    static constexpr float BudgetMs = 10.5f;
    static constexpr float SmallestScale = 0.5f;
    // The headset's panel has this many pixels for both eyes.
    static constexpr float PanelPixels = 1920.0f * 1080.0f;

    void Reset() { *this = FRedFactionVRGovernor(); }
    // One frame: what the graphics chip needed, and how long the frame took.
    void Tick(float GpuMs, float FrameMs);
    float GetScale() const { return Scale; }
    // How far the costly effects are taken back, 0 to 2, when the smallest
    // picture alone is not enough.
    int32 GetSaving() const { return Saving; }
    // Share of the window's width and height worth building.
    static float ResolveWindowShare(FIntPoint Window);

private:
    float Scale = 0.75f;
    float Load = 0.0f;
    int32 SettleFrames = 30;
    int32 CalmFrames = 0;
    int32 LateFrames = 0;
    int32 Saving = 0;
    int32 SinceSaving = 0;
};

// Draws a stereo picture's stamp in the bottom row of the window.
class SRedFactionVRStamp;
TSharedRef<class SWidget> MakeRedFactionVRStamp(TFunction<uint32()> Bits);
