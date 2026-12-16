#include "RedFactionNativePolygonMath.h"

namespace RedFactionNativePolygonMath
{
    FVector3f BuildRetryDirection(
        const FVector3f& Direction,
        const float Threshold)
    {
        // 531CD0 builds 55C050's basis from the supplied seed. Mode-3
        // callers recopy the original face normal before every retry.
        FVector3f Right;
        FVector3f Up;
        FVector3f Forward = Direction;
        if (FMath::Abs(Direction.X) >= 0.0001f ||
            FMath::Abs(Direction.Z) >= 0.0001f)
        {
            Right = FVector3f(Direction.Z, 0.0f, -Direction.X);
            const float LengthSquared = static_cast<float>(
                static_cast<double>(Right.X) * Right.X +
                static_cast<double>(Right.Z) * Right.Z);
            const float InverseLength = 1.0f / FMath::Sqrt(LengthSquared);
            Right *= InverseLength;
            Up = FVector3f(
                static_cast<float>(static_cast<double>(Direction.Y) * Right.Z - static_cast<double>(Direction.Z) * Right.Y),
                static_cast<float>(static_cast<double>(Direction.Z) * Right.X - static_cast<double>(Direction.X) * Right.Z),
                static_cast<float>(static_cast<double>(Direction.X) * Right.Y - static_cast<double>(Direction.Y) * Right.X));
        }
        else
        {
            Forward = FVector3f(0.0f, Direction.Y >= 0.0f ? 1.0f : -1.0f, 0.0f);
            Right = FVector3f(1.0f, 0.0f, 0.0f);
            Up = FVector3f(0.0f, 0.0f, -Forward.Y);
        }

        float Components[] = {
            FMath::Abs(Direction.X),
            FMath::Abs(Direction.Y),
            FMath::Abs(Direction.Z)
        };
        if (Components[1] > Components[0])
        {
            Swap(Components[0], Components[1]);
        }
        if (Components[2] > Components[1])
        {
            Swap(Components[1], Components[2]);
            if (Components[1] > Components[0])
            {
                Swap(Components[0], Components[1]);
            }
        }

        // Preserve the RF float stores between its angle/radius stages.
        // The original seed, including near-vertical components, selects the angle.
        const float Blend = static_cast<float>((static_cast<double>(Threshold) + 1.0) / 2.0);
        const float AngleSeed = static_cast<float>(
            (static_cast<double>(Components[1]) - Components[0]) * Blend + Components[0]);
        const float Angle = static_cast<float>(
            static_cast<double>(AngleSeed) * 6.283185482025146);
        const float RadiusSquared = static_cast<float>(
            1.0 - static_cast<double>(Threshold) * Threshold);
        const float Radius = FMath::Sqrt(RadiusSquared);
        const float LocalX = FMath::Cos(Angle) * Radius;
        const float LocalY = FMath::Sin(Angle) * Radius;
        // The native matrix multiply does not normalize the result.
        return FVector3f(
            static_cast<float>(static_cast<double>(Right.X) * LocalX +
                static_cast<double>(Up.X) * LocalY + static_cast<double>(Forward.X) * Threshold),
            static_cast<float>(static_cast<double>(Right.Y) * LocalX +
                static_cast<double>(Up.Y) * LocalY + static_cast<double>(Forward.Y) * Threshold),
            static_cast<float>(static_cast<double>(Right.Z) * LocalX +
                static_cast<double>(Up.Z) * LocalY + static_cast<double>(Forward.Z) * Threshold));
    }

    bool ContainsProjectedPoint(
        const TConstArrayView<FVector3f> Positions,
        const FVector3f& Normal,
        const FVector3f& Point)
    {
        if (Positions.Num() < 3)
        {
            return false;
        }
        // 558BA0 ties prefer RF Z, then Y, then X; 663E68 supplies the pairs.
        const FVector3f AbsoluteNormal = Normal.GetAbs();
        const int32 DroppedAxis =
            AbsoluteNormal.Z >= AbsoluteNormal.X && AbsoluteNormal.Z >= AbsoluteNormal.Y
            ? 2 : (AbsoluteNormal.Y >= AbsoluteNormal.X ? 1 : 0);
        constexpr int32 Axes[3][2] = {{2, 1}, {0, 2}, {1, 0}};
        const int32 X = Axes[DroppedAxis][Normal[DroppedAxis] > 0.0f ? 0 : 1];
        const int32 Y = Axes[DroppedAxis][Normal[DroppedAxis] > 0.0f ? 1 : 0];
        bool bInside = false;
        FVector3f Previous = Positions[Positions.Num() - 1];
        for (const FVector3f& Current : Positions)
        {
            // 5337E0 compares the crossing expression without an intervening
            // float store. It does not turn a nearby boundary into containment.
            if (((Point[Y] >= Current[Y] && Previous[Y] > Point[Y]) ||
                    (Point[Y] >= Previous[Y] && Current[Y] > Point[Y])) &&
                Point[X] <
                    (static_cast<double>(Previous[X]) - Current[X]) *
                    (static_cast<double>(Point[Y]) - Current[Y]) /
                    (static_cast<double>(Previous[Y]) - Current[Y]) + Current[X])
            {
                bInside = !bInside;
            }
            Previous = Current;
        }
        return bInside;
    }

    bool IsPointNearBoundary(
        const TConstArrayView<FVector3f> Positions,
        const FVector3f& Point)
    {
        // 5317F0 calls 531890 for every ordered edge. Its projection is on
        // the supporting line; no endpoint clamp is applied to a valid edge.
        for (int32 Index = 0; Index < Positions.Num(); ++Index)
        {
            const FVector3f& Start = Positions[Index];
            const FVector3f Edge = Positions[(Index + 1) % Positions.Num()] - Start;
            const float EdgeLengthSquared = static_cast<float>(
                static_cast<double>(Edge.X) * Edge.X +
                static_cast<double>(Edge.Y) * Edge.Y +
                static_cast<double>(Edge.Z) * Edge.Z);
            const float EdgeLength = FMath::Sqrt(EdgeLengthSquared);
            FVector3f Closest = Start;
            if (EdgeLength >= 0.0001f)
            {
                const FVector3f Direction = Edge * (1.0f / EdgeLength);
                const float PlaneD = static_cast<float>(-(
                    static_cast<double>(Direction.X) * Point.X +
                    static_cast<double>(Direction.Y) * Point.Y +
                    static_cast<double>(Direction.Z) * Point.Z));
                const float Distance = static_cast<float>(
                    static_cast<double>(Direction.X) * Start.X +
                    static_cast<double>(Direction.Y) * Start.Y +
                    static_cast<double>(Direction.Z) * Start.Z + PlaneD);
                Closest = Start - Direction * Distance;
            }
            const FVector3f Offset = Closest - Point;
            const float DistanceSquared = static_cast<float>(
                static_cast<double>(Offset.X) * Offset.X +
                static_cast<double>(Offset.Y) * Offset.Y +
                static_cast<double>(Offset.Z) * Offset.Z);
            if (DistanceSquared < 9.999999051046871e-9)
            {
                return true;
            }
        }
        return false;
    }
}
