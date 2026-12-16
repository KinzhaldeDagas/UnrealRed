#pragma once
#include "RedFactionNativeWeaponCursor.h"

namespace RedFactionNativeGameConstants
{
using EStatus = RedFactionNativeWeapons::EStatus;
struct FValues
{
    float MinimumFallHeight = 0, MaximumFallHeight = 0, MaximumJumpHeight = 0;
    float FootstepPan = 0, StepDistance = 0, StepDistanceClimb = 0;
    float LavaDamagePerSecond = 0, AcidDamagePerSecond = 0;
    float LegsY = 0, LegsZ = 0, LegsFieldOfView = 0;
    float MultiplayerDamageModifier = 0, MultiplayerAcceleration87BF44 = 0;
    std::string FirstLevel, MainMenuMusic, IntroMovie, DefaultPlayerWeapon;
    //Presence requests the native set-to-one write. Absence is not a reset of
    //the process-owned global; this value is a parsed directive, not that byte.
    bool bRequestsNoGeomodLimit = false;
};
struct FParseResult
{
    EStatus Status = EStatus::Invalid;
    std::string Error;
    size_t Offset = 0;
    FValues Values;
};
//445C90's complete ordered raw game.tbl fields. Derived jump velocity still
//requires the independent runtime gravity operand and is not fabricated here.
FParseResult Parse(const std::vector<uint8_t>& Bytes);
}
