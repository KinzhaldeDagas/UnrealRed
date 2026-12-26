#pragma once
#include "CoreMinimal.h"

namespace RedFactionNativeEvasion
{
// 406360 resolves COMMON, 405E00 resolves ENTITY. Unknown resolution
// must be handled by the caller before admitting either transition.
enum class EEntry : uint8
{
    Return,
    Restore,
    Follow,
    CheckCover,
    Probes
};
inline EEntry Enter(int32 Mode, int32 Secondary, uint8 Flinch, bool HasCommon, int32 Type)
{
    if (Mode == 7)
        return Flinch == 1 ? EEntry::Return : HasCommon ? EEntry::Follow : EEntry::Restore;
    if (!HasCommon || Type != 0)
        return EEntry::Return;
    return Secondary == 1 ? EEntry::CheckCover : EEntry::Probes;
}

enum class ERoute : uint8
{
    Return,
    ReactionProbes,
    Deadline,
    LeaveSecondary
};
inline ERoute AfterRoute(int32 Mode, int32 NativeResult)
{
    if (Mode == 7)
        return NativeResult == -1 ? ERoute::ReactionProbes : ERoute::Deadline;
    return NativeResult >= 0 ? ERoute::Return : ERoute::LeaveSecondary;
}
} // namespace RedFactionNativeEvasion

namespace RedFactionNativeEvasion
{
    // 405E00. The caller owns the AI+23C clock and the exact probe bytes.
    inline bool RefreshCover(bool Crouched, int32 State, uint8 Common, uint8 Alternate)
    {
        return Crouched ? Alternate == 1 : State == 1 && !Common && !Alternate;
    }

    template<class TArm, class TReload>
    bool ToggleCover(int32 State, bool Elapsed, uint32& Flags, TArm Arm, TReload Reload)
    {
        if (!Elapsed || State != 1) return true;
        Flags ^= 0x4000u;
        const bool Request = (Flags & 0x4000u) != 0;
        if (!Arm(1500, 2500)) return false;
        if (Request) Reload();
        return true;
    }

    // 4D0650 candidate admission. Radius is a size filter, not trace thickness.
    inline bool AdmitsModel(float Filter, float Radius, bool Inactive, bool Clutter, uint32 Flags, bool Excluded)
    {
        return Filter <= Radius && !Inactive && (Clutter || !(Flags & 2u)) && !Excluded;
    }
}
