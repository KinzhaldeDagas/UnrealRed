#include "RedFactionBodyWound.h"

bool BuildRedFactionWoundPatch(const TArray<FRedFactionMeshSection>& Sections, const FRedFactionReadSkin ReadSkin,
    const FRedFactionPoseSkin PoseSkin, const FRedFactionWoundRay& Ray, const FVector& Down,
    FRedFactionLimbCap& OutPatch, FVector& OutPoint)
{
    OutPatch = FRedFactionLimbCap();
    const FVector Way = Ray.Direction.GetSafeNormal();
    if (Way.IsNearlyZero() || Ray.Point.ContainsNaN() || !(Ray.Radius > 0.1f)) return false;
    struct FCorner { FVector Bind, BindNormal, Now, Normal; FRedFactionSkinWeights Weights; };
    TArray<FCorner> Corners;
    TArray<FIntVector> Faces;
    for (const FRedFactionMeshSection& Section : Sections)
    {
        if (!Section.bSkinned) continue;
        const int32 First = Corners.Num();
        bool bUsable = true;
        for (int32 Index = 0; Index < Section.Positions.Num() && bUsable; ++Index)
        {
            FCorner& Corner = Corners.AddDefaulted_GetRef();
            bUsable = ReadSkin(Section, Index, Corner.Bind, Corner.BindNormal, Corner.Weights) && !Corner.Weights.IsEmpty();
            Corner.Now = Corner.Bind;
            Corner.Normal = Corner.BindNormal;
            if (bUsable) PoseSkin(Corner.Now, Corner.Normal, Corner.Weights);
        }
        if (!bUsable)
        {
            Corners.SetNum(First);
            continue;
        }
        for (int32 Index = 0; Index + 2 < Section.Indices.Num(); Index += 3)
        {
            const FIntVector Face(First + Section.Indices[Index], First + Section.Indices[Index + 1], First + Section.Indices[Index + 2]);
            if (Corners.IsValidIndex(Face.X) && Corners.IsValidIndex(Face.Y) && Corners.IsValidIndex(Face.Z)) Faces.Add(Face);
        }
    }

    // The skin the shot goes through. One that only grazes marks the nearest skin.
    const auto Facing = [&](const FIntVector& Face)
    {
        return (Corners[Face.X].Normal + Corners[Face.Y].Normal + Corners[Face.Z].Normal).GetSafeNormal();
    };
    constexpr double Reach = 70.0;
    const FVector From = Ray.Point - Way * Reach, To = Ray.Point + Way * Reach;
    FVector Middle = FVector::ZeroVector, Normal = FVector::ZeroVector;
    double Best = Ray.bExit ? -1.0 : 1.e9;
    for (const FIntVector& Face : Faces)
    {
        const FVector Side = Facing(Face);
        if (((Side | Way) > 0.0) != Ray.bExit) continue;
        FVector Hit, HitNormal;
        if (!FMath::SegmentTriangleIntersection(From, To, Corners[Face.X].Now, Corners[Face.Y].Now, Corners[Face.Z].Now, Hit, HitNormal)) continue;
        const double Away = FVector::Dist(From, Hit);
        if (Ray.bExit ? Away <= Best : Away >= Best) continue;
        Best = Away;
        Middle = Hit;
        Normal = Side;
    }
    if (Normal.IsNearlyZero())
    {
        if (Ray.bExit) return false;
        Best = FMath::Square(30.0);
        for (const FCorner& Corner : Corners)
        {
            const double Away = FMath::PointDistToSegmentSquared(Corner.Now, Ray.Point - Way * 12.0, Ray.Point + Way * 40.0);
            if (Away >= Best) continue;
            Best = Away;
            Middle = Corner.Now;
            Normal = Corner.Normal;
        }
        if (Normal.IsNearlyZero()) return false;
    }

    FVector DownOnSkin = FVector::VectorPlaneProject(Down, Normal).GetSafeNormal();
    if (DownOnSkin.IsNearlyZero())
    {
        FVector Other;
        Normal.FindBestAxisVectors(DownOnSkin, Other);
    }
    const FVector Right = FVector::CrossProduct(Normal, DownOnSkin);
    TMap<int32, int32> Taken;
    for (const FIntVector& Face : Faces)
    {
        if ((Facing(Face) | Normal) < 0.05) continue;
        const FVector Near = FMath::ClosestPointOnTriangleToPoint(Middle, Corners[Face.X].Now, Corners[Face.Y].Now, Corners[Face.Z].Now);
        if (FVector::Dist(Near, Middle) > Ray.Radius * 1.3) continue;
        for (int32 Index = 0; Index < 3; ++Index)
        {
            const FCorner& Corner = Corners[Face[Index]];
            int32* Known = Taken.Find(Face[Index]);
            if (!Known)
            {
                const FVector Offset = Corner.Now - Middle;
                const FVector Lift = Corner.BindNormal.GetSafeNormal();
                OutPatch.Positions.Add(Corner.Bind + Lift * 0.25);
                OutPatch.Normals.Add(Lift);
                OutPatch.UVs.Add(FVector2D(0.5 + (Offset | Right) / (2.0 * Ray.Radius), 0.5 + (Offset | DownOnSkin) / (2.0 * Ray.Radius)));
                OutPatch.Weights.Add(Corner.Weights);
                Known = &Taken.Add(Face[Index], OutPatch.Positions.Num() - 1);
            }
            OutPatch.Indices.Add(*Known);
        }
    }
    OutPatch.Normal = Normal;
    OutPoint = Middle;
    return !OutPatch.Indices.IsEmpty();
}

void KeepRedFactionCapOnOneSide(FRedFactionLimbCap& Cap, const TBitArray<>& LimbBones)
{
    const auto IsLimb = [&](const int32 Bone) { return LimbBones.IsValidIndex(Bone) && LimbBones[Bone]; };
    double Limb = 0.0, Rest = 0.0;
    TMap<int32, double> Bones;
    for (const FRedFactionSkinWeights& Weights : Cap.Weights)
        for (const TPair<int32, double>& Weight : Weights)
        {
            (IsLimb(Weight.Key) ? Limb : Rest) += Weight.Value;
            Bones.FindOrAdd(Weight.Key) += Weight.Value;
        }
    if (Limb <= 0.0 || Rest <= 0.0) return;
    const bool bLimb = Limb > Rest;
    int32 Strongest = INDEX_NONE;
    for (const TPair<int32, double>& Bone : Bones)
        if (IsLimb(Bone.Key) == bLimb && (Strongest == INDEX_NONE || Bone.Value > Bones[Strongest])) Strongest = Bone.Key;
    for (FRedFactionSkinWeights& Weights : Cap.Weights)
    {
        Weights.RemoveAll([&](const TPair<int32, double>& Weight) { return IsLimb(Weight.Key) != bLimb; });
        double Sum = 0.0;
        for (const TPair<int32, double>& Weight : Weights) Sum += Weight.Value;
        if (Sum < 0.02)
        {
            Weights.Reset();
            Weights.Emplace(Strongest, 1.0);
            continue;
        }
        for (TPair<int32, double>& Weight : Weights) Weight.Value /= Sum;
    }
}

void SplitRedFactionWoundPatch(FRedFactionLimbCap& Patch, const TBitArray<>& LimbBones, const bool bDropLimb)
{
    TArray<bool> OnLimb;
    for (FRedFactionSkinWeights& Weights : Patch.Weights)
    {
        double Limb = 0.0, Sum = 0.0;
        for (const TPair<int32, double>& Weight : Weights)
        {
            Sum += Weight.Value;
            if (LimbBones.IsValidIndex(Weight.Key) && LimbBones[Weight.Key]) Limb += Weight.Value;
        }
        const bool bLimb = Limb >= 0.5 * Sum;
        OnLimb.Add(bLimb);
        Weights.RemoveAll([&](const TPair<int32, double>& Weight)
            { return (LimbBones.IsValidIndex(Weight.Key) && LimbBones[Weight.Key]) != bLimb; });
        const double Kept = bLimb ? Limb : Sum - Limb;
        for (TPair<int32, double>& Weight : Weights) Weight.Value /= FMath::Max(Kept, UE_DOUBLE_SMALL_NUMBER);
    }
    TArray<int32> Kept;
    for (int32 First = 0; First + 2 < Patch.Indices.Num(); First += 3)
    {
        const bool bLimb = OnLimb[Patch.Indices[First]];
        if (OnLimb[Patch.Indices[First + 1]] != bLimb || OnLimb[Patch.Indices[First + 2]] != bLimb || (bLimb && bDropLimb)) continue;
        Kept.Append({Patch.Indices[First], Patch.Indices[First + 1], Patch.Indices[First + 2]});
    }
    Patch.Indices = MoveTemp(Kept);
}
