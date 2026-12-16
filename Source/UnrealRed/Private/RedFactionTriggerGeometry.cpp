#include "RedFactionTriggerGeometry.h"

namespace
{
int32 Outcode(const FVector3f& Min, const FVector3f& Max, const FVector3f& P)
{
    return (P.X > Max.X ? 1 : P.X < Min.X ? 2 : 0) |
        (P.Y > Max.Y ? 4 : P.Y < Min.Y ? 8 : 0) |
        (P.Z > Max.Z ? 32 : P.Z < Min.Z ? 16 : 0);
}

bool SegmentBox(const FVector3f& Extent, const FVector3f& A, const FVector3f& B)
{
    const FVector3f Min = -Extent, Max = Extent;
    const int32 CodeA = Outcode(Min, Max, A), CodeB = Outcode(Min, Max, B);
    if (!CodeA || !CodeB) return true;
    if (CodeA & CodeB) return false;
    // RF56C450 tests the start point's X, Y, then Z boundary. Preserve the
    // float delta and numerator stores before the division, and closed edges.
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const int32 HighBit = Axis == 2 ? 32 : 1 << (Axis * 2);
        const int32 LowBit = Axis == 2 ? 16 : 2 << (Axis * 2);
        if (!(CodeA & (HighBit | LowBit))) continue;
        const float Plane = CodeA & HighBit ? Max[Axis] : Min[Axis];
        const float Denominator = B[Axis] - A[Axis], Numerator = Plane - A[Axis];
        if (Denominator == 0) continue;
        FVector3f Point = A;
        Point[Axis] = Plane;
        bool bInside = true;
        for (int32 Other = 0; Other < 3; ++Other)
            if (Other != Axis)
            {
                Point[Other] = float((double(B[Other]) - A[Other]) * Numerator / Denominator + A[Other]);
                bInside &= Point[Other] >= Min[Other] && Point[Other] <= Max[Other];
            }
        if (bInside) return true;
    }
    return false;
}
}

bool IsRedFactionTriggerGeometryHit(const FRedFactionLevelTrigger& Trigger,
    const FVector& CommonPosition, const FVector& PhysicsStart, const FVector& PhysicsPredicted)
{
    if (CommonPosition.ContainsNaN() || PhysicsStart.ContainsNaN() || PhysicsPredicted.ContainsNaN() ||
        Trigger.Position.ContainsNaN() || Trigger.Orientation.Rotation.ContainsNaN()) return false;
    // Work in RF meters with float vector storage. Rotation itself comes from
    // the decoded UE orientation; exact x87 intermediate rounding is not implied.
    if (!Trigger.bUseBoxVolume)
    {
        const FVector3f Delta((CommonPosition - Trigger.Position) * 0.01);
        const float Radius = Trigger.SphereRadius * 0.01f;
        return FMath::IsFinite(Radius) && Radius >= 0 && Delta.SizeSquared() <= Radius * Radius;
    }
    const FVector3f Extent(Trigger.BoxExtent * 0.01);
    if (Extent.ContainsNaN() || Extent.X < 0 || Extent.Y < 0 || Extent.Z < 0) return false;
    const FVector3f Start(Trigger.Orientation.Rotation.UnrotateVector(PhysicsStart - Trigger.Position) * 0.01);
    const FVector3f End(Trigger.Orientation.Rotation.UnrotateVector(PhysicsPredicted - Trigger.Position) * 0.01);
    if (!Trigger.bOneWay) return SegmentBox(Extent, Start, End);
    const FVector3f Direction(Trigger.Orientation.Rotation.UnrotateVector(PhysicsPredicted - CommonPosition) * 0.01);
    if (Direction.Size() <= 0.00001f || Direction.Z >= 0) return false;
    const float Distance = Start.Z - Extent.Z, Approach = -Direction.Z;
    if (Distance < 0 || Distance > Approach) return false;
    const float Fraction = Distance / Approach;
    const FVector3f Hit = Start + Direction * Fraction;
    return FMath::Abs(Hit.X) <= Extent.X && FMath::Abs(Hit.Y) <= Extent.Y;
}
