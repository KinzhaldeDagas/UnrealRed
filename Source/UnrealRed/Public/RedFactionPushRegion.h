#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// Points and imported regions use the same level-local centimeter frame.
bool ContainsRedFactionPushRegionPoint(
    const FRedFactionLevelPushRegion& Region, const FVector& Point);

const FRedFactionLevelPushRegion* FindRedFactionPushRegionAtPoint(
    const TArray<FRedFactionLevelPushRegion>& Regions, const FVector& Point);

//477EC0 membership availability is separate from a known false result.
enum class ERedFactionNativePushRegionStatus : uint8 { Ready, Unavailable, OwnerChanged };
//RF-native point, not level-local centimeters. Imported axes retain their raw
//matrix rows. This query does not use a World transform or host overlap volume.
ERedFactionNativePushRegionStatus QueryRedFactionPushRegionFlag40RF(
    TConstArrayView<FRedFactionLevelPushRegion> Regions, const FVector3f& PointRF,
    bool& OutContains, FString& OutError);

// RF 0x4B7733: a region with flag 0x40 is a jump pad. Returns the first enabled
// pad containing the point.
const FRedFactionLevelPushRegion* FindRedFactionJumpPadAtPoint(
    const TArray<FRedFactionLevelPushRegion>& Regions, const FVector& Point);

// The velocity (cm/s) that replaces the velocity of a body at Point: strength
// along the pad's forward axis, or away from its center when radial (0x10).
// Zero when the pad ignores this body (0x20 players, 0x2 airborne).
FVector ResolveRedFactionJumpPadVelocity(const FRedFactionLevelPushRegion& Region,
    const FVector& Point, bool bPlayer, bool bGrounded);
