#pragma once

#include "CoreMinimal.h"

// Local type-50 event state (RF 0x4FAEB0, 0x501100, 0x501120, 0x501140).
// The world owner supplies the RF game clock, resolves each UID when visited,
// and performs common-object hide/reactivation. Generic mission forwarding and
// authored event delay belong to the caller, not this 500 ms polling owner.
class UNREALRED_API FRedFactionUnHideRuntime
{
public:
    static constexpr int64 ClockPeriodMilliseconds = 1072800000;
    static constexpr int64 ClockHalfPeriodMilliseconds = 536400000;

    void Initialize(int64 NowMilliseconds);
    void RequestShow() { bPendingShow = true; }
    void RequestHide() { bPendingHide = true; }
    void Step(int64 NowMilliseconds, bool bWorldPaused, TConstArrayView<int64> TargetUids,
        TFunctionRef<bool(int64)> TryReactivate, TFunctionRef<void(int64)> Hide);

    // Call only for a resolved common object. GeometryObstructed queries
    // player+0x7D4 -> target+0x3C with RF segment mask3, not camera/FOV or
    // character/clutter occlusion. Callbacks preserve RF's short-circuit order.
    static bool CanReactivate(bool bHasLocalPlayer, int32 CommonType,
        int32 FriendlinessCode, const FString& CommonClassName,
        TFunctionRef<bool()> GlobalGate, TFunctionRef<bool()> GeometryObstructed);

    bool IsShowPending() const { return bPendingShow; }
    bool IsHidePending() const { return bPendingHide; }
    int64 GetDeadlineMilliseconds() const { return DeadlineMilliseconds; }

private:
    bool HasElapsed(int64 NowMilliseconds) const;
    void ArmPoll(int64 NowMilliseconds);
    int64 DeadlineMilliseconds = -1;
    bool bPendingShow = false;
    bool bPendingHide = false;
};
