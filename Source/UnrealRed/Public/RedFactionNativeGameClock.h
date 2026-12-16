#pragma once

#include "CoreMinimal.h"

// RF's process millisecond clocks (663E90/663E94), separate from the level
// float-seconds clock. Original PE data initializes BOTH counters to one.
struct FRedFactionNativeGameClockState
{
    int32 GameMilliseconds = 1;
    int32 UnpausedMilliseconds = 1;
    uint64 Revision = 1;
};

class UNREALRED_API FRedFactionNativeGameClock
{
public:
    static constexpr int32 Period = 1072800000;

    // 55EE80 preserves exact-period equality. It applies one wrap correction,
    // rather than reducing arbitrary values modulo the period.
    static bool IsValidRawNow(int32 Now) { return Now >= 0 && Now <= Period; }
    static int32 AdvanceCounter(int32 Now, int32 IncrementMilliseconds);
    static void AdvanceMilliseconds(FRedFactionNativeGameClockState& State,
        int32 IncrementMilliseconds, int32 GamePauseDepth);

    // 56D1E6..56D1FE truncates double(binary32 effective delta)*1000 every
    // frame. Fractional milliseconds do not accumulate between frames.
    static bool TryEffectiveDeltaToMilliseconds(float EffectiveDeltaSeconds,
        int32& OutMilliseconds);
    static bool TryAdvanceEffectiveDelta(FRedFactionNativeGameClockState& State,
        float EffectiveDeltaSeconds, int32 GamePauseDepth, int32 FramePauseDepth);
};
