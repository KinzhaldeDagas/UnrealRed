#include "RedFactionNativeDeadline.h"

int32 FRedFactionNativeDeadline::Arm(const int32 Now, const int32 DurationMilliseconds)
{
    if (DurationMilliseconds < 0)
    {
        const int32 Deadline = Now + DurationMilliseconds;
        return Deadline < 0 ? Deadline + Period : Deadline;
    }

    const int32 UntilPeriod = Period - Now;
    return DurationMilliseconds <= UntilPeriod
        ? Now + DurationMilliseconds : DurationMilliseconds - UntilPeriod;
}

int32 FRedFactionNativeDeadline::Remaining(const int32 Now, const int32 RawDeadline)
{
    if (!IsArmed(RawDeadline)) return Period;
    if (RawDeadline <= Now)
    {
        const int32 SinceDeadline = Now - RawDeadline;
        return SinceDeadline <= HalfPeriod
            ? -SinceDeadline : Period - Now + RawDeadline;
    }

    const int32 UntilDeadline = RawDeadline - Now;
    return UntilDeadline <= HalfPeriod ? UntilDeadline : UntilDeadline - Period;
}

bool FRedFactionNativeDeadline::Elapsed(const int32 Now, const int32 RawDeadline)
{
    return IsArmed(RawDeadline) && (RawDeadline <= Now
        ? Now - RawDeadline <= HalfPeriod : RawDeadline - Now > HalfPeriod);
}

bool FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(
    const float Seconds, int32& OutMilliseconds)
{
    const double Milliseconds = static_cast<double>(Seconds) * 1000.0;
    if (!FMath::IsFinite(Milliseconds) ||
        Milliseconds < static_cast<double>(MIN_int32) ||
        Milliseconds > static_cast<double>(MAX_int32))
    {
        return false;
    }

    OutMilliseconds = static_cast<int32>(Milliseconds);
    return true;
}
