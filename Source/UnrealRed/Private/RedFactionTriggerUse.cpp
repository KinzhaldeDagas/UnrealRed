#include "RedFactionTriggerUse.h"

bool IsRedFactionMutualUseGeometry(const FVector& PlayerPosition, const float PlayerRadius,
    const FVector& PlayerForward, const FVector& TargetPosition, const float TargetRadius, const FVector& TargetForward)
{
    if (PlayerPosition.ContainsNaN() || TargetPosition.ContainsNaN() || PlayerForward.ContainsNaN() ||
        TargetForward.ContainsNaN() || !FMath::IsFinite(PlayerRadius) || !FMath::IsFinite(TargetRadius)) return false;
    FVector3f Direction((TargetPosition - PlayerPosition) * .01);
    const float Distance = Direction.Size();
    const double Range = double(PlayerRadius * .01f) + double(TargetRadius * .01f) + 2.5;
    if (double(Distance) > Range) return false;
    // RF559200 has no zero guard. Its resulting unordered dot comparisons
    // take the admitted parity branch at40DB1C/40DB5B. Preserve that case.
    if (Distance == 0) return true;
    Direction *= 1.0f / Distance;
    const float PlayerDot = FVector3f::DotProduct(FVector3f(PlayerForward), Direction);
    const float TargetDot = FVector3f::DotProduct(FVector3f(TargetForward), -Direction);
    return double(PlayerDot) >= .3 && double(TargetDot) >= .3;
}
