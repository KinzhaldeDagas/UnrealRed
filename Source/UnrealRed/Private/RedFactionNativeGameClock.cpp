#include "RedFactionNativeGameClock.h"

#include <cmath>

namespace RedFactionNativeGameClockPrivate
{
    int32 SignedBits(const uint32 Bits)
    {
        return Bits <= static_cast<uint32>(MAX_int32)
            ? static_cast<int32>(Bits)
            : -1 - static_cast<int32>(MAX_uint32 - Bits);
    }

    int32 Add(const int32 Left, const int32 Right)
    {
        return SignedBits(static_cast<uint32>(Left) + static_cast<uint32>(Right));
    }

    int32 Subtract(const int32 Left, const int32 Right)
    {
        return SignedBits(static_cast<uint32>(Left) - static_cast<uint32>(Right));
    }
}

int32 FRedFactionNativeGameClock::AdvanceCounter(const int32 Now,
    const int32 IncrementMilliseconds)
{
    const int32 UntilPeriod = RedFactionNativeGameClockPrivate::Subtract(Period, Now);
    return IncrementMilliseconds <= UntilPeriod
        ? RedFactionNativeGameClockPrivate::Add(Now, IncrementMilliseconds)
        : RedFactionNativeGameClockPrivate::Subtract(IncrementMilliseconds, UntilPeriod);
}

void FRedFactionNativeGameClock::AdvanceMilliseconds(FRedFactionNativeGameClockState& State,
    const int32 IncrementMilliseconds, const int32 GamePauseDepth)
{
    if (GamePauseDepth == 0)
        State.GameMilliseconds = AdvanceCounter(State.GameMilliseconds, IncrementMilliseconds);
    State.UnpausedMilliseconds = AdvanceCounter(State.UnpausedMilliseconds, IncrementMilliseconds);
    if (++State.Revision == 0) ++State.Revision;
}

bool FRedFactionNativeGameClock::TryEffectiveDeltaToMilliseconds(
    const float EffectiveDeltaSeconds, int32& OutMilliseconds)
{
    const double Milliseconds = static_cast<double>(EffectiveDeltaSeconds) * 1000.0;
    if (!std::isfinite(Milliseconds)) return false;
    const double Truncated = std::trunc(Milliseconds);
    if (Truncated < static_cast<double>(MIN_int32) ||
        Truncated > static_cast<double>(MAX_int32)) return false;
    OutMilliseconds = static_cast<int32>(Truncated);
    return true;
}

bool FRedFactionNativeGameClock::TryAdvanceEffectiveDelta(FRedFactionNativeGameClockState& State,
    const float EffectiveDeltaSeconds, const int32 GamePauseDepth, const int32 FramePauseDepth)
{
    if (FramePauseDepth != 0) return true;
    int32 IncrementMilliseconds = 0;
    if (!TryEffectiveDeltaToMilliseconds(EffectiveDeltaSeconds, IncrementMilliseconds)) return false;
    AdvanceMilliseconds(State, IncrementMilliseconds, GamePauseDepth);
    return true;
}
