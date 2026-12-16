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
