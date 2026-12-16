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
}
