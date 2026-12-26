#include "RedFactionMultiplayerSpawnSlots.h"

#include "RedFactionBrowserCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace RedFactionMultiplayerSpawnSlots
{
namespace
{
    constexpr float CenterLift = 8.0f;
    constexpr float BodyGap = 16.0f;
    constexpr float StepUp = 45.0f;
    constexpr float StepDown = 150.0f;
    constexpr float WalkableNormalZ = 0.7f;
    constexpr int32 MaximumCellsPerAnchor = 1500;

    struct FCell
    {
        FIntPoint Grid = FIntPoint::ZeroValue;
        FVector Floor = FVector::ZeroVector;
    };

    struct FFlood
    {
        TArray<FCell> Open;
        TSet<FIntVector> Seen;
        int32 Next = 0;
        bool bAnchorOffered = false;
    };

    FIntVector SeenKey(const FIntPoint& Grid, const double FloorZ)
    {
        return FIntVector(Grid.X, Grid.Y, FMath::RoundToInt32(FloorZ / 150.0));
    }
}

TArray<FSlot> Find(UWorld* World, const TConstArrayView<FVector> Anchors, const int32 Count,
    const ARedFactionBrowserCharacter* Ignore, const TConstArrayView<FVector> Reserved)
{
    TArray<FSlot> Result;
    if (!World || Count <= 0 || Anchors.IsEmpty()) return Result;

    const ARedFactionBrowserCharacter* Defaults = GetDefault<ARedFactionBrowserCharacter>();
    const float Radius = Defaults->GetSimpleCollisionRadius();
    const float HalfHeight = Defaults->GetSimpleCollisionHalfHeight();
    const float Step = Radius * 2.0f + BodyGap;

    // Living bodies are handled by distance below, so world queries skip them.
    FCollisionQueryParams Params(SCENE_QUERY_STAT(RedFactionSpawnSlot), false);
    TArray<FVector> Taken;
    for (const FVector& Foot : Reserved)
    {
        Taken.Add(Foot + FVector::UpVector * (HalfHeight + CenterLift));
    }
    for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
    {
        ARedFactionBrowserCharacter* Body = *It;
        Params.AddIgnoredActor(Body);
        if (Body != Ignore && IsValid(Body) && !Body->IsActorBeingDestroyed() &&
            !Body->IsCombatDead() && !Body->IsMultiplayerCorpse())
        {
            Taken.Add(Body->GetActorLocation());
        }
    }

    const auto Occupied = [&](const FVector& Foot)
    {
        const FVector Center = Foot + FVector::UpVector * (HalfHeight + CenterLift);
        return Taken.ContainsByPredicate([&](const FVector& Other)
        {
            return FVector::DistSquaredXY(Center, Other) < FMath::Square(Radius * 2.0f + 2.0f) &&
                FMath::Abs(Center.Z - Other.Z) < HalfHeight * 2.0f;
        });
    };
    const auto Take = [&](const FVector& Foot, const int32 Anchor)
    {
        Taken.Add(Foot + FVector::UpVector * (HalfHeight + CenterLift));
        Result.Add({Foot, Anchor});
    };

    const auto FindFloor = [&](const FVector& Above, const FVector& Below, FVector& OutFloor)
    {
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit, Above, Below, ECC_Pawn, Params) ||
            Hit.bStartPenetrating || Hit.ImpactNormal.Z < WalkableNormalZ)
        {
            return false;
        }
        OutFloor = Hit.ImpactPoint;
        return true;
    };

    // A neighbor is admitted only when the body fits there and can be swept to
    // it from the parent without crossing level geometry. The swept capsule is
    // raised above step height so stairs and ramps do not read as walls.
    const auto Reachable = [&](const FVector& FromFloor, const FVector& ToFloor)
    {
        const FVector ToCenter = ToFloor + FVector::UpVector * (HalfHeight + CenterLift);
        if (World->OverlapBlockingTestByChannel(ToCenter, FQuat::Identity, ECC_Pawn,
                FCollisionShape::MakeCapsule(Radius, HalfHeight), Params))
        {
            return false;
        }
        const float SweptHalfHeight = FMath::Max(Radius, HalfHeight - StepUp * 0.5f);
        const float Lift = CenterLift + StepUp + SweptHalfHeight;
        FHitResult Hit;
        return !World->SweepSingleByChannel(Hit,
            FromFloor + FVector::UpVector * Lift, ToFloor + FVector::UpVector * Lift,
            FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(Radius, SweptHalfHeight), Params);
    };

    TArray<FFlood> Floods;
    Floods.SetNum(Anchors.Num());
    for (int32 Index = 0; Index < Anchors.Num(); ++Index)
    {
        const FVector& Anchor = Anchors[Index];
        FVector Floor;
        if (!Anchor.ContainsNaN() && FindFloor(Anchor + FVector::UpVector * HalfHeight,
                Anchor - FVector::UpVector * 400.0, Floor))
        {
            Floods[Index].Open.Add({FIntPoint::ZeroValue, Floor});
            Floods[Index].Seen.Add(SeenKey(FIntPoint::ZeroValue, Floor.Z));
        }
    }

    const auto NextSlot = [&](const int32 Index)
    {
        FFlood& Flood = Floods[Index];
        const FVector& Anchor = Anchors[Index];
        if (!Flood.bAnchorOffered)
        {
            Flood.bAnchorOffered = true;
            // The authored point is trusted exactly as before when it is free.
            if (!Anchor.ContainsNaN() && !Occupied(Anchor))
            {
                Take(Anchor, Index);
                return true;
            }
        }
        while (Flood.Next < Flood.Open.Num())
        {
            const FCell Cell = Flood.Open[Flood.Next++];
            for (int32 X = -1; X <= 1; ++X)
            {
                for (int32 Y = -1; Y <= 1; ++Y)
                {
                    if ((X == 0 && Y == 0) || Flood.Open.Num() >= MaximumCellsPerAnchor) continue;
                    const FIntPoint Grid = Cell.Grid + FIntPoint(X, Y);
                    const FVector Column(Anchor.X + Grid.X * Step, Anchor.Y + Grid.Y * Step, Cell.Floor.Z);
                    FVector Floor;
                    if (!FindFloor(Column + FVector::UpVector * (StepUp + CenterLift),
                            Column - FVector::UpVector * StepDown, Floor) ||
                        Flood.Seen.Contains(SeenKey(Grid, Floor.Z)) || !Reachable(Cell.Floor, Floor))
                    {
                        continue;
                    }
                    Flood.Seen.Add(SeenKey(Grid, Floor.Z));
                    Flood.Open.Add({Grid, Floor});
                }
            }
            if (!Occupied(Cell.Floor))
            {
                Take(Cell.Floor, Index);
                return true;
            }
        }
        return false;
    };

    bool bProgress = true;
    while (bProgress && Result.Num() < Count)
    {
        bProgress = false;
        for (int32 Index = 0; Index < Anchors.Num() && Result.Num() < Count; ++Index)
        {
            bProgress |= NextSlot(Index);
        }
    }
    return Result;
}
}
