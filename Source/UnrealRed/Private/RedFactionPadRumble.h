#pragma once

#include "CoreMinimal.h"

// Unreal reads an Xbox controller on a Mac but never shakes one.
namespace RedFactionPadRumble
{
    // Strength 0 to 1; Seconds up to 1. Does nothing without a controller.
    void Play(float Strength, float Seconds);
    void Stop();
}
