#pragma once
#include "CoreMinimal.h"
class UWorld;
// Host ordering receipt for the whole native physical phase. It advances even
// when roster capture fails, so an unvisited birth view cannot remain current.
// This accessor performs World/GI queries; consumers must final-fence afterward.
bool GetNativeFacingPhysicalPhase(UWorld* World, uint64& OutAttempt, bool& OutActive);
