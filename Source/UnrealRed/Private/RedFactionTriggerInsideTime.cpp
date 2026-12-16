#include "RedFactionTriggerInsideTime.h"

ERedFactionTriggerQueryResult FRedFactionTriggerInsideTime::Query(
    const bool bEligibleAndInside, const float DurationSeconds, const int64 NowMilliseconds)
{
    if (!bEligibleAndInside)
    {
        if (DurationSeconds > 0) Reset();
        return ERedFactionTriggerQueryResult::Rejected;
    }
    if (!(DurationSeconds > 0)) return ERedFactionTriggerQueryResult::Ready;
    if (DeadlineMilliseconds < 0)
    {
        // 504CD0..504CE6: double intermediates, then truncation after +0.5.
        const double RoundedDuration = double(DurationSeconds) * 1000.0 + 0.5;
        if (!FMath::IsFinite(RoundedDuration) || RoundedDuration >= double(MAX_int32) + 1.0)
            return ERedFactionTriggerQueryResult::Rejected;
        const int64 Duration = static_cast<int32>(RoundedDuration);
        DeadlineMilliseconds = Duration <= ClockPeriodMilliseconds - NowMilliseconds
            ? NowMilliseconds + Duration : Duration - (ClockPeriodMilliseconds - NowMilliseconds);
        // Even a positive duration rounded to zero needs a second query.
        return ERedFactionTriggerQueryResult::Waiting;
    }
    const bool bElapsed = DeadlineMilliseconds <= NowMilliseconds
        ? NowMilliseconds - DeadlineMilliseconds <= ClockHalfPeriodMilliseconds
        : DeadlineMilliseconds - NowMilliseconds > ClockHalfPeriodMilliseconds;
    if (!bElapsed) return ERedFactionTriggerQueryResult::Waiting;
    Reset(); // Source resets before attempting activation/airlock handling.
    return ERedFactionTriggerQueryResult::Ready;
}
