#include "RedFactionNativeGameConstants.h"
#include <utility>

namespace RedFactionNativeGameConstants
{
FParseResult Parse(const std::vector<uint8_t>& Bytes)
{
    RedFactionNativeWeapons::FCursor Cursor(Bytes);
    FValues Pending;
    const auto Number = [&](const char* Token, float& Value)
    { return Cursor.Require(Token) && Cursor.Number(Value); };
    const auto String = [&](const char* Token, std::string& Value)
    { return Cursor.Require(Token) && Cursor.String(Value); };
    if (Number("$Min Fall Damage Height:", Pending.MinimumFallHeight) &&
        Number("$Max Fall Damage Height:", Pending.MaximumFallHeight) &&
        Number("$Max Entity Jump Height:", Pending.MaximumJumpHeight) &&
        Number("$Player Footstep Pan:", Pending.FootstepPan) &&
        Number("$Player Step Distance:", Pending.StepDistance) &&
        Number("$Player Step Distance Climb:", Pending.StepDistanceClimb) &&
        String("$First Level Filename:", Pending.FirstLevel) &&
        Number("$Lava Damage Per Second:", Pending.LavaDamagePerSecond) &&
        Number("$Acid Damage Per Second:", Pending.AcidDamagePerSecond) &&
        Number("$Legs Pos Y:", Pending.LegsY) &&
        Number("$Legs Pos Z:", Pending.LegsZ) &&
        Number("$Legs FOV:", Pending.LegsFieldOfView) &&
        String("$Main Menu Music Filename:", Pending.MainMenuMusic))
    {
        if (Cursor.Try("$Intro Movie Filename:")) Cursor.String(Pending.IntroMovie);
        if (String("$Default Player Weapon:", Pending.DefaultPlayerWeapon) &&
            Number("$Multi Damage Modifier:", Pending.MultiplayerDamageModifier) &&
            Number("$Multi Player Acceleration:", Pending.MultiplayerAcceleration87BF44))
            Pending.bRequestsNoGeomodLimit = Cursor.Try("+No Geomod Limit");
    }
    FParseResult Result;
    Result.Status = Cursor.Status(); Result.Error = Cursor.Error(); Result.Offset = Cursor.Offset();
    if (Cursor.Good()) Result.Values = std::move(Pending);
    return Result;
}
}
