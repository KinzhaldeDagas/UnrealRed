#pragma once
#include "CoreMinimal.h"

// Pose axes on the wire: DK2 right/up/back, quaternion xyzw, USB packet mach
// timestamp. This boundary performs the handedness conversion exactly once.
namespace UnrealRedDK2
{
    UNREALREDDK2_API bool IsAvailable();
    UNREALREDDK2_API bool IsStereoActive();
    UNREALREDDK2_API bool SubmitPose(uint64 Sequence, uint64 PacketCycles, double X, double Y, double Z, double W);
    UNREALREDDK2_API bool HasFreshPose();
    UNREALREDDK2_API bool EnableStereo(bool bEnable);
    UNREALREDDK2_API void RetireSession();
    UNREALREDDK2_API void Recenter();
    // One eye at a time off and on again without losing the direction: a menu
    // is an ordinary flat picture meanwhile.
    UNREALREDDK2_API void SetFlat(bool bFlat);
    // Tangents of half the width and height one eye's picture shows. Zero
    // brings back the headset's own field.
    UNREALREDDK2_API void SetEyeField(float TanHalfWidth, float TanHalfHeight);
    // Share of the window's width the 3D picture is built at (Window), and the
    // share of that rendered now (Scale) and at most (MaxScale) before the
    // engine sharpens it up. Zero leaves it to the engine.
    UNREALREDDK2_API void SetPictureScale(float Window, float Scale, float MaxScale);
}
