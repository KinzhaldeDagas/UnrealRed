#pragma once

#include "CoreMinimal.h"

// RF 0x55EF80 / 0x55F040 / 0x55F0B0 operate on a stored signed deadline.
// This utility owns no clock or deadline state. Callers must validate their
// simulation clock with IsValidNow before using Arm, Remaining or Elapsed.
class UNREALRED_API FRedFactionNativeDeadline
{
public:
    static constexpr int32 Period = 1072800000;
    static constexpr int32 HalfPeriod = 536400000;

    // Native 55EE80 may preserve Now==Period; it is a valid clock value.
    static bool IsValidNow(int32 Now) { return Now >= 0 && Now <= Period; }
    static bool IsArmed(int32 RawDeadline) { return RawDeadline >= 0; }

    // Preserve native single-wrap arithmetic, including a deadline equal to
    // Period. Durations and stored deadlines are not modulo-normalized.
    static int32 Arm(int32 Now, int32 DurationMilliseconds);
    static int32 Remaining(int32 Now, int32 RawDeadline);
    static bool Elapsed(int32 Now, int32 RawDeadline);

    // RF panic/voice conversion truncates double(binary32 seconds) * 1000.
    // Rejecting nonfinite/out-of-int32 input is an explicit host boundary;
    // native conversion of such inputs is not emulated. Failure leaves Out
    // unchanged, and this conversion neither arms nor initializes a deadline.
    static bool TrySecondsToMillisecondsTruncated(float Seconds, int32& OutMilliseconds);
};
