#include "RedFactionLimbCut.h"

namespace RedFactionLimbCutPrivate
{
    struct FSkinVertex
    {
        FVector Position = FVector::ZeroVector;
        FVector Normal = FVector::UpVector;
        FVector2D UV0 = FVector2D::ZeroVector;
        FVector2D UV1 = FVector2D::ZeroVector;
        FLinearColor Color = FLinearColor::White;
        FRedFactionSkinWeights Weights;
        // How much of it belongs to the limb.
        double Limb = 0.0;
    };

    void AddWeight(FRedFactionSkinWeights& Weights, const int32 Bone, const double Weight)
    {
        if (Weight <= 0.0) return;
        for (TPair<int32, double>& Known : Weights)
            if (Known.Key == Bone) { Known.Value += Weight; return; }
        Weights.Emplace(Bone, Weight);
    }

    FRedFactionSkinWeights KeepSide(const FRedFactionSkinWeights& Weights, const TBitArray<>& LimbBones, const bool bLimb)
    {
        FRedFactionSkinWeights Result;
        double Sum = 0.0;
        for (const TPair<int32, double>& Weight : Weights)
            if (LimbBones.IsValidIndex(Weight.Key) && LimbBones[Weight.Key] == bLimb)
            {
                Result.Add(Weight);
                Sum += Weight.Value;
            }
        Result.Sort([](const TPair<int32, double>& A, const TPair<int32, double>& B) { return A.Value > B.Value; });
        if (Result.Num() > 4)
        {
            Result.SetNum(4);
            Sum = 0.0;
            for (const TPair<int32, double>& Weight : Result) Sum += Weight.Value;
        }
        for (TPair<int32, double>& Weight : Result) Weight.Value /= FMath::Max(Sum, UE_DOUBLE_SMALL_NUMBER);
        return Result;
    }

    FSkinVertex Between(const FSkinVertex& A, const FSkinVertex& B)
    {
        const double T = FMath::Clamp((0.5 - A.Limb) / (B.Limb - A.Limb), 0.0, 1.0);
        FSkinVertex Result;
        Result.Position = FMath::Lerp(A.Position, B.Position, T);
        Result.Normal = FMath::Lerp(A.Normal, B.Normal, T).GetSafeNormal(UE_SMALL_NUMBER, A.Normal);
        Result.UV0 = FMath::Lerp(A.UV0, B.UV0, T);
        Result.UV1 = FMath::Lerp(A.UV1, B.UV1, T);
        Result.Color = FMath::Lerp(A.Color, B.Color, static_cast<float>(T));
        for (const TPair<int32, double>& Weight : A.Weights) AddWeight(Result.Weights, Weight.Key, Weight.Value * (1.0 - T));
        for (const TPair<int32, double>& Weight : B.Weights) AddWeight(Result.Weights, Weight.Key, Weight.Value * T);
        Result.Limb = 0.5;
        return Result;
    }

    struct FRimPiece { FSkinVertex A, B; };

    void BuildCap(const TArray<FRimPiece>& Rim, const TBitArray<>& LimbBones, const bool bLimb,
        const FVector& Middle, const FVector& Outward, FRedFactionLimbCap& Out)
    {
        Out = FRedFactionLimbCap();
        Out.Normal = Outward;
        FVector Right, Up;
        Outward.FindBestAxisVectors(Right, Up);
        const auto Add = [&](const FVector& Position, const FVector2D& UV, const FRedFactionSkinWeights& Weights)
        {
            Out.Positions.Add(Position);
            Out.Normals.Add(Outward);
            Out.UVs.Add(UV);
            Out.Weights.Add(Weights);
            return Out.Positions.Num() - 1;
        };
        // The middle follows the bone that carries most of the rim.
        FRedFactionSkinWeights All;
        for (const FRimPiece& Piece : Rim)
        {
            for (const TPair<int32, double>& Weight : Piece.A.Weights) AddWeight(All, Weight.Key, Weight.Value);
            for (const TPair<int32, double>& Weight : Piece.B.Weights) AddWeight(All, Weight.Key, Weight.Value);
        }
        All = KeepSide(All, LimbBones, bLimb);
        const int32 Centre = Add(Middle + Outward * 1.2, FVector2D(0.5, 0.5), All);
        for (const FRimPiece& Piece : Rim)
        {
            int32 Outer[2], Inner[2];
            const FSkinVertex* Ends[2] = {&Piece.A, &Piece.B};
            for (int32 End = 0; End < 2; ++End)
            {
                const FVector Offset = Ends[End]->Position - Middle;
                const FVector2D Way = FVector2D(Offset | Right, Offset | Up).GetSafeNormal() * 0.5;
                const FRedFactionSkinWeights Own = KeepSide(Ends[End]->Weights, LimbBones, bLimb);
                Outer[End] = Add(Ends[End]->Position, FVector2D(0.5, 0.5) + Way, Own);
                // Torn flesh swells a little and is never quite flat.
                const double Uneven = 0.7 + 0.5 * FMath::Sin(Offset.X * 1.7 + Offset.Y * 2.3 + Offset.Z * 1.3);
                Inner[End] = Add(Middle + Offset * 0.62 + Outward * Uneven, FVector2D(0.5, 0.5) + Way * 0.62, Own);
            }
            Out.Indices.Append({Outer[0], Outer[1], Inner[1], Outer[0], Inner[1], Inner[0], Inner[0], Inner[1], Centre});
        }

        // Nothing tears off cleanly: shreds hang from the edge, and a broken bone stands out.
        double Radius = 0.0;
        for (const FRimPiece& Piece : Rim) Radius += FVector::Dist(Piece.A.Position, Middle) / Rim.Num();
        FRandomStream Random(FMath::RoundToInt32(Middle.X * 7.0 + Middle.Y * 13.0 + Middle.Z * 29.0) * 2 + (bLimb ? 1 : 0));
        const int32 Every = FMath::Max(Rim.Num() / 9, 1);
        for (int32 Index = 0; Index < Rim.Num(); Index += Every)
        {
            const FRimPiece& Piece = Rim[Index];
            const FVector Offset = 0.5 * (Piece.A.Position + Piece.B.Position) - Middle;
            const FVector Along = FVector::CrossProduct(Outward, Offset).GetSafeNormal() * FMath::Min(Radius * 0.22, 1.6);
            const FVector2D Way = FVector2D(Offset | Right, Offset | Up).GetSafeNormal() * 0.5;
            const FRedFactionSkinWeights Own = KeepSide(Piece.A.Weights, LimbBones, bLimb);
            const int32 First = Add(Middle + Offset * 0.97 - Along, FVector2D(0.5, 0.5) + Way * 0.92, Own);
            Add(Middle + Offset * 0.97 + Along, FVector2D(0.5, 0.5) + Way * 0.80, Own);
            Add(Middle + Offset * Random.FRandRange(0.75f, 1.10f) + Outward * Radius * Random.FRandRange(0.25f, 0.75f) +
                Along * Random.FRandRange(-0.8f, 0.8f), FVector2D(0.5, 0.5) + Way * 0.60, Own);
            for (int32 Corner = 0; Corner < 3; ++Corner)
                Out.Normals[First + Corner] = (Offset.GetSafeNormal() + Outward * 0.5).GetSafeNormal();
            Out.Indices.Append({First, First + 1, First + 2});
        }
        constexpr int32 Sides = 7;
        const double Thick = FMath::Clamp(Radius * 0.20, 0.6, 2.0);
        const double Length = Thick * (bLimb ? 1.6 : 2.6);
        const int32 Foot = Out.Positions.Num();
        for (int32 Side = 0; Side < Sides; ++Side)
        {
            const double Angle = UE_DOUBLE_TWO_PI * Side / Sides;
            const FVector Out2 = Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
            const FVector2D Way(FMath::Cos(Angle), FMath::Sin(Angle));
            // The picture has bone in a ring around the marrow.
            Add(Middle + Out2 * Thick, FVector2D(0.5, 0.5) + Way * 0.105, All);
            Add(Middle + Out2 * Thick * 0.85 + Outward * Length * Random.FRandRange(0.55f, 1.25f), FVector2D(0.5, 0.5) + Way * 0.085, All);
            Out.Normals[Foot + Side * 2] = Out.Normals[Foot + Side * 2 + 1] = Out2;
        }
        const int32 Marrow = Add(Middle + Outward * Length * 0.45, FVector2D(0.5, 0.5), All);
        for (int32 Side = 0; Side < Sides; ++Side)
        {
            const int32 A = Foot + Side * 2, B = Foot + (Side + 1) % Sides * 2;
            Out.Indices.Append({A, B, B + 1, A, B + 1, A + 1, A + 1, B + 1, Marrow});
        }
    }
}

bool CutRedFactionLimb(
    TArray<FRedFactionMeshSection>& Sections, const TBitArray<>& LimbBones, const FRedFactionReadSkin ReadSkin,
    FRedFactionLimbCap& OutBodyCap, FRedFactionLimbCap& OutLimbCap)
{
    using namespace RedFactionLimbCutPrivate;
    TArray<FRimPiece> Rim;
    FVector LimbSum = FVector::ZeroVector;
    int32 LimbCount = 0;
    for (FRedFactionMeshSection& Section : Sections)
    {
        if (!Section.bSkinned) continue;
        const int32 VertexCount = Section.Positions.Num();
        TArray<FSkinVertex> Source;
        Source.SetNum(VertexCount);
        bool bBody = false, bLimb = false, bUsable = true;
        for (int32 Index = 0; Index < VertexCount && bUsable; ++Index)
        {
            FSkinVertex& Vertex = Source[Index];
            bUsable = ReadSkin(Section, Index, Vertex.Position, Vertex.Normal, Vertex.Weights);
            if (Section.UV0.IsValidIndex(Index)) Vertex.UV0 = Section.UV0[Index];
            if (Section.UV1.IsValidIndex(Index)) Vertex.UV1 = Section.UV1[Index];
            if (Section.VertexColors.IsValidIndex(Index)) Vertex.Color = Section.VertexColors[Index];
            double Sum = 0.0;
            for (const TPair<int32, double>& Weight : Vertex.Weights)
            {
                Sum += Weight.Value;
                if (LimbBones.IsValidIndex(Weight.Key) && LimbBones[Weight.Key]) Vertex.Limb += Weight.Value;
            }
            Vertex.Limb /= FMath::Max(Sum, UE_DOUBLE_SMALL_NUMBER);
            // Exactly half and half belongs to the limb.
            (Vertex.Limb >= 0.5 ? bLimb : bBody) = true;
        }
        if (!bUsable || !bLimb) continue;

        TArray<FSkinVertex> Result;
        TArray<int32> Indices, Flags;
        TMap<TPair<int32, bool>, int32> Copies;
        const auto Emit = [&](const FSkinVertex& Vertex, const bool bOnLimb)
        {
            FSkinVertex& Copy = Result.Add_GetRef(Vertex);
            Copy.Weights = KeepSide(Vertex.Weights, LimbBones, bOnLimb);
            if (bOnLimb) { LimbSum += Vertex.Position; ++LimbCount; }
            return Result.Num() - 1;
        };
        const auto Own = [&](const int32 Index)
        {
            const bool bOnLimb = Source[Index].Limb >= 0.5;
            if (const int32* Known = Copies.Find({Index, bOnLimb})) return *Known;
            return Copies.Add({Index, bOnLimb}, Emit(Source[Index], bOnLimb));
        };
        for (int32 First = 0; First + 2 < Section.Indices.Num(); First += 3)
        {
            const int32 V[3] = {Section.Indices[First], Section.Indices[First + 1], Section.Indices[First + 2]};
            if (!Source.IsValidIndex(V[0]) || !Source.IsValidIndex(V[1]) || !Source.IsValidIndex(V[2])) continue;
            const int32 Flag = Section.TriangleFlags.IsValidIndex(First / 3) ? Section.TriangleFlags[First / 3] : 0;
            const auto AddTriangle = [&](const int32 A, const int32 B, const int32 C)
            {
                Indices.Append({A, B, C});
                Flags.Add(Flag);
            };
            const bool Side[3] = {Source[V[0]].Limb >= 0.5, Source[V[1]].Limb >= 0.5, Source[V[2]].Limb >= 0.5};
            if (Side[0] == Side[1] && Side[1] == Side[2])
            {
                AddTriangle(Own(V[0]), Own(V[1]), Own(V[2]));
                continue;
            }
            // One corner lies alone on its side.
            const int32 Lone = Side[0] == Side[1] ? 2 : (Side[1] == Side[2] ? 0 : 1);
            const int32 A = V[Lone], B = V[(Lone + 1) % 3], C = V[(Lone + 2) % 3];
            const FSkinVertex AB = Between(Source[A], Source[B]), AC = Between(Source[A], Source[C]);
            AddTriangle(Own(A), Emit(AB, Side[Lone]), Emit(AC, Side[Lone]));
            const int32 OtherAB = Emit(AB, !Side[Lone]), OtherAC = Emit(AC, !Side[Lone]);
            AddTriangle(OtherAB, Own(B), Own(C));
            AddTriangle(OtherAB, Own(C), OtherAC);
            Rim.Add({AB, AC});
        }

        // Tables that name old vertices or faces no longer fit.
        Section.BonePalette.Reset(); Section.PaletteBoneIndices.Reset(); Section.RawBoneWeightBytes.Reset();
        Section.SamePositionVertexOffsets.Reset(); Section.OriginalVertexIndexMap.Reset(); Section.MorphVertexMap.Reset();
        Section.RawTailFloatPairs.Reset(); Section.RawTailBytes.Reset(); Section.TrianglePlanes.Reset();
        Section.bRawTailDecodedAsFloatPairs = Section.bTailRepresentsMorphVertexMap = false;
        const bool bUV1 = !Section.UV1.IsEmpty(), bColors = !Section.VertexColors.IsEmpty();
        Section.Positions.Reset(); Section.Normals.Reset(); Section.UV0.Reset(); Section.UV1.Reset();
        Section.VertexColors.Reset(); Section.BoneIndices.Reset(); Section.BoneWeights.Reset();
        for (const FSkinVertex& Vertex : Result)
        {
            Section.Positions.Add(Vertex.Position);
            Section.Normals.Add(Vertex.Normal);
            Section.UV0.Add(Vertex.UV0);
            if (bUV1) Section.UV1.Add(Vertex.UV1);
            if (bColors) Section.VertexColors.Add(Vertex.Color);
            uint8 Bones[4] = {255, 255, 255, 255};
            double Weights[4] = {};
            for (int32 Index = 0; Index < Vertex.Weights.Num(); ++Index)
            {
                Bones[Index] = static_cast<uint8>(FMath::Clamp(Vertex.Weights[Index].Key, 0, 255));
                Weights[Index] = Vertex.Weights[Index].Value;
            }
            Section.BoneIndices.Add(FColor(Bones[0], Bones[1], Bones[2], Bones[3]));
            Section.BoneWeights.Add(FVector4(Weights[0], Weights[1], Weights[2], Weights[3]));
        }
        Section.Indices = MoveTemp(Indices);
        Section.TriangleFlags = MoveTemp(Flags);
    }
    if (Rim.Num() < 3 || LimbCount == 0) return false;

    FVector Middle = FVector::ZeroVector;
    double Length = 0.0;
    for (const FRimPiece& Piece : Rim)
    {
        const double Weight = FVector::Dist(Piece.A.Position, Piece.B.Position) + 0.001;
        Middle += Weight * 0.5 * (Piece.A.Position + Piece.B.Position);
        Length += Weight;
    }
    Middle /= Length;
    const FVector Outward = (LimbSum / LimbCount - Middle).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    BuildCap(Rim, LimbBones, false, Middle, Outward, OutBodyCap);
    BuildCap(Rim, LimbBones, true, Middle, -Outward, OutLimbCap);
    return true;
}
