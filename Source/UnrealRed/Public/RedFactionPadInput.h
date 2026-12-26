#pragma once

#include "CoreMinimal.h"

// How a controller's sticks turn into movement and looking.
namespace RedFactionPad
{
    // A round dead zone, then the full range up to the rim.
    UNREALRED_API FVector2D ShapeStick(FVector2D Raw, double DeadZone, double Exponent);

    // Degrees for this frame, right and up. FullSeconds counts how long the
    // stick has been held against the rim: turning round gets quicker.
    UNREALRED_API FVector2D ResolveLook(FVector2D Raw, float DeltaSeconds, float& InOutFullSeconds);

    // In the headset a stick turns in steps. Returns the degrees to turn now.
    UNREALRED_API float ResolveStepTurn(double Raw, bool& bInOutReady);

    // A, RB, D-pad up …; empty for a key that is not on a controller.
    UNREALRED_API FString ShortName(const struct FKey& Key);

    static constexpr float StepDegrees = 30.0f;
}
