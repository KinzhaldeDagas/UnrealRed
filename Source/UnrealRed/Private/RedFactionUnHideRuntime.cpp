#include "RedFactionUnHideRuntime.h"

void FRedFactionUnHideRuntime::Initialize(const int64 NowMilliseconds)
{
    bPendingShow = false;
    bPendingHide = false;
    // Constructor arms with zero, rather than resetting to an unarmed timer.
    DeadlineMilliseconds = NowMilliseconds;
}

bool FRedFactionUnHideRuntime::HasElapsed(const int64 NowMilliseconds) const
{
    return DeadlineMilliseconds >= 0 && (DeadlineMilliseconds <= NowMilliseconds
        ? NowMilliseconds - DeadlineMilliseconds <= ClockHalfPeriodMilliseconds
        : DeadlineMilliseconds - NowMilliseconds > ClockHalfPeriodMilliseconds);
}

void FRedFactionUnHideRuntime::ArmPoll(const int64 NowMilliseconds)
{
    // Preserve the source <= boundary: a deadline exactly at the period is
    // stored as the period, not zero. The paired expiry comparison handles it.
    DeadlineMilliseconds = 500 <= ClockPeriodMilliseconds - NowMilliseconds
        ? NowMilliseconds + 500 : 500 - (ClockPeriodMilliseconds - NowMilliseconds);
}

bool FRedFactionUnHideRuntime::CanReactivate(const bool bHasLocalPlayer, const int32 CommonType,
    const int32 FriendlinessCode, const FString& CommonClassName,
    TFunctionRef<bool()> GlobalGate, TFunctionRef<bool()> GeometryObstructed)
{
    return !bHasLocalPlayer || CommonType != 0 || FriendlinessCode == 2 ||
        CommonClassName.Equals(TEXT("masako_fighter"), ESearchCase::IgnoreCase) ||
        CommonClassName.Equals(TEXT("capek"), ESearchCase::IgnoreCase) ||
        CommonClassName.Equals(TEXT("gryphon"), ESearchCase::IgnoreCase) ||
        GlobalGate() || GeometryObstructed();
}

void FRedFactionUnHideRuntime::Step(const int64 NowMilliseconds, const bool bWorldPaused,
    const TConstArrayView<int64> TargetUids, TFunctionRef<bool(int64)> TryReactivate,
    TFunctionRef<void(int64)> Hide)
{
    if (bWorldPaused) return;
    if (bPendingShow && HasElapsed(NowMilliseconds))
    {
        ArmPoll(NowMilliseconds);
        bool bAllTargetsAdmitted = true;
        for (const int64 Uid : TargetUids)
        {
            // Resolve and act in link order, preserving duplicate links. The
            // callback returns true for missing UIDs: RF ignores them. A
            // blocked ordinary entity returns false, without aborting the pass.
            if (!TryReactivate(Uid)) bAllTargetsAdmitted = false;
        }
        if (bAllTargetsAdmitted) bPendingShow = false;
    }
    if (bPendingHide && HasElapsed(NowMilliseconds))
    {
        ArmPoll(NowMilliseconds);
        for (const int64 Uid : TargetUids) Hide(Uid);
        bPendingHide = false;
    }
}
