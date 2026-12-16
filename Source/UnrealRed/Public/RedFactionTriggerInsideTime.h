#pragma once
#include "CoreMinimal.h"

// The timer belongs to the RF trigger (+0x2FC), not to an activating actor.
enum class ERedFactionTriggerQueryResult : uint8 { Rejected, Waiting, Ready };
struct FRedFactionTriggerInsideTime
{
    static constexpr int64 ClockPeriodMilliseconds = 1072800000;
    static constexpr int64 ClockHalfPeriodMilliseconds = 536400000;
    ERedFactionTriggerQueryResult Query(bool bEligibleAndInside, float DurationSeconds, int64 NowMilliseconds);
    void Reset() { DeadlineMilliseconds = -1; }
    int64 GetDeadlineMilliseconds() const { return DeadlineMilliseconds; }
private:
    int64 DeadlineMilliseconds = -1;
};
