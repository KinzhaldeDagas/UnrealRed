#include "RedFactionUnrealGeoDebrisGeometry.h"

#include "CompGeom/ConvexDecomposition3.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr double GeometryPositionScale = 100.0;
    constexpr double GeometryAttributeScale = 1000000.0;
    constexpr double GeometryConvexToleranceCentimeters = 0.05;
    constexpr double GeometryMinimumVolumeCubicCentimeters = 0.001;
    constexpr double GeometryMaximumCoordinateCentimeters = 1000000.0;
    constexpr uint64 FnvOffsetBasis = 14695981039346656037ull;
    constexpr uint64 FnvPrime = 1099511628211ull;

    struct FQuantizedGeometryPosition
    {
        int64 X = 0;
        int64 Y = 0;
        int64 Z = 0;

        bool operator==(const FQuantizedGeometryPosition& Other) const
        {
            return X == Other.X && Y == Other.Y && Z == Other.Z;
        }

        friend uint32 GetTypeHash(const FQuantizedGeometryPosition& Position)
        {
            return HashCombineFast(
                HashCombineFast(::GetTypeHash(Position.X), ::GetTypeHash(Position.Y)),
                ::GetTypeHash(Position.Z));
        }
    };

    struct FGeometryEdgeKey
    {
        int32 A = INDEX_NONE;
        int32 B = INDEX_NONE;

        bool operator==(const FGeometryEdgeKey& Other) const
        {
            return A == Other.A && B == Other.B;
        }

        friend uint32 GetTypeHash(const FGeometryEdgeKey& Edge)
        {
            return HashCombineFast(::GetTypeHash(Edge.A), ::GetTypeHash(Edge.B));
        }
    };

    struct FGeometryEdgeUse
    {
        int32 TriangleIndex = INDEX_NONE;
        int32 OriginVertexIndex = INDEX_NONE;
        int32 DestinationVertexIndex = INDEX_NONE;
    };

    struct FGeometryTriangle
    {
        int32 VertexIndices[3] = {INDEX_NONE, INDEX_NONE, INDEX_NONE};
        FVector Normal = FVector::ZeroVector;
    };

    bool IsFiniteGeometryVector(const FVector& Vector)
    {
        return FMath::IsFinite(Vector.X) &&
            FMath::IsFinite(Vector.Y) &&
            FMath::IsFinite(Vector.Z);
    }

    bool IsFiniteGeometryVector2(const FVector2D& Vector)
    {
        return FMath::IsFinite(Vector.X) && FMath::IsFinite(Vector.Y);
    }

    bool IsFiniteGeometryColor(const FLinearColor& Color)
    {
        return FMath::IsFinite(Color.R) &&
            FMath::IsFinite(Color.G) &&
            FMath::IsFinite(Color.B) &&
            FMath::IsFinite(Color.A);
    }

    FQuantizedGeometryPosition QuantizeGeometryPosition(const FVector& Position)
    {
        return {
            FMath::RoundToInt64(Position.X * GeometryPositionScale),
            FMath::RoundToInt64(Position.Y * GeometryPositionScale),
            FMath::RoundToInt64(Position.Z * GeometryPositionScale),
        };
    }

    FVector DequantizeGeometryPosition(const FQuantizedGeometryPosition& Position)
    {
        return FVector(
            static_cast<double>(Position.X) / GeometryPositionScale,
            static_cast<double>(Position.Y) / GeometryPositionScale,
            static_cast<double>(Position.Z) / GeometryPositionScale);
    }

    void HashGeometryByte(uint64& Hash, const uint8 Value)
    {
        Hash ^= Value;
        Hash *= FnvPrime;
    }

    void HashGeometryUInt64(uint64& Hash, const uint64 Value)
    {
        for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
        {
            HashGeometryByte(Hash, static_cast<uint8>((Value >> (ByteIndex * 8)) & 0xffu));
        }
    }

    void HashGeometryInt64(uint64& Hash, const int64 Value)
    {
        HashGeometryUInt64(Hash, static_cast<uint64>(Value));
    }

    void HashGeometryInt32(uint64& Hash, const int32 Value)
    {
        HashGeometryUInt64(Hash, static_cast<uint32>(Value));
    }

    void HashGeometryString(uint64& Hash, const FString& Value)
    {
        FString Normalized = Value;
        Normalized.TrimStartAndEndInline();
        Normalized.ToLowerInline();
        FTCHARToUTF8 Utf8(*Normalized);
        HashGeometryInt32(Hash, Utf8.Length());
        for (int32 CharacterIndex = 0; CharacterIndex < Utf8.Length(); ++CharacterIndex)
        {
            HashGeometryByte(Hash, static_cast<uint8>(Utf8.Get()[CharacterIndex]));
        }
    }

    int64 ComputeDetachedSolidGeometryHash(
        const TArray<FUnrealGeoDebrisMeshSection>& Sections)
    {
        uint64 Hash = FnvOffsetBasis;
        HashGeometryInt32(Hash, Sections.Num());
        for (const FUnrealGeoDebrisMeshSection& Section : Sections)
        {
            HashGeometryString(Hash, Section.TextureName);
            HashGeometryInt32(Hash, Section.Positions.Num());
            for (const FVector& Position : Section.Positions)
            {
                const FQuantizedGeometryPosition Quantized =
                    QuantizeGeometryPosition(Position);
                HashGeometryInt64(Hash, Quantized.X);
                HashGeometryInt64(Hash, Quantized.Y);
                HashGeometryInt64(Hash, Quantized.Z);
            }
            HashGeometryInt32(Hash, Section.Indices.Num());
            for (const int32 Index : Section.Indices)
            {
                HashGeometryInt32(Hash, Index);
            }
            HashGeometryInt32(Hash, Section.Normals.Num());
            for (const FVector& Normal : Section.Normals)
            {
                HashGeometryInt64(Hash, FMath::RoundToInt64(Normal.X * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Normal.Y * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Normal.Z * GeometryAttributeScale));
            }
            HashGeometryInt32(Hash, Section.UV0.Num());
            for (const FVector2D& Uv : Section.UV0)
            {
                HashGeometryInt64(Hash, FMath::RoundToInt64(Uv.X * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Uv.Y * GeometryAttributeScale));
            }
            HashGeometryInt32(Hash, Section.VertexColors.Num());
            for (const FLinearColor& Color : Section.VertexColors)
            {
                HashGeometryInt64(Hash, FMath::RoundToInt64(Color.R * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Color.G * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Color.B * GeometryAttributeScale));
                HashGeometryInt64(Hash, FMath::RoundToInt64(Color.A * GeometryAttributeScale));
            }
            HashGeometryInt32(Hash, Section.bUseVertexColorsAsSurfaceShading ? 1 : 0);
        }

        const int64 FinalHash = static_cast<int64>(Hash & 0x7fffffffffffffffull);
        return FinalHash == 0 ? 1 : FinalHash;
    }

    FGeometryEdgeKey MakeGeometryEdgeKey(const int32 A, const int32 B)
    {
        return {FMath::Min(A, B), FMath::Max(A, B)};
    }

    bool IsGeometryKernelPoint(
        const FVector& Point,
        const TArray<FVector>& Positions,
        const TArray<FGeometryTriangle>& Triangles,
        const double InteriorMargin)
    {
        for (const FGeometryTriangle& Triangle : Triangles)
        {
            const FVector& PlaneOrigin =
                Positions[Triangle.VertexIndices[0]];
            if (FVector::DotProduct(
                    Triangle.Normal,
                    Point - PlaneOrigin) > -InteriorMargin)
            {
                return false;
            }
        }
        return true;
    }

    bool FindGeometryKernelPoint(
        const TArray<FVector>& Positions,
        const TArray<FGeometryTriangle>& Triangles,
        const FBox& Bounds,
        FVector& OutKernelPoint)
    {
        FVector AveragePosition = FVector::ZeroVector;
        for (const FVector& Position : Positions)
        {
            AveragePosition += Position;
        }
        AveragePosition /= static_cast<double>(Positions.Num());
        const FVector InitialCandidates[] = {
            AveragePosition,
            Bounds.GetCenter(),
        };
        const double Margins[] = {0.01, 0.001};
        for (const double Margin : Margins)
        {
            for (const FVector& InitialCandidate : InitialCandidates)
            {
                FVector Candidate = InitialCandidate;
                for (int32 Iteration = 0; Iteration < 4096; ++Iteration)
                {
                    bool bProjected = false;
                    for (const FGeometryTriangle& Triangle : Triangles)
                    {
                        const FVector& PlaneOrigin =
                            Positions[Triangle.VertexIndices[0]];
                        const double SignedDistance = FVector::DotProduct(
                            Triangle.Normal,
                            Candidate - PlaneOrigin);
                        const double Correction = SignedDistance + Margin;
                        if (Correction > 0.0)
                        {
                            Candidate -= Triangle.Normal * Correction;
                            bProjected = true;
                        }
                    }
                    if ((!bProjected || (Iteration & 15) == 15) &&
                        IsGeometryKernelPoint(
                            Candidate,
                            Positions,
                            Triangles,
                            Margin * 0.5))
                    {
                        OutKernelPoint = Candidate;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool BuildExactKernelTetrahedra(
        const TArray<FVector>& Positions,
        const TArray<FGeometryTriangle>& Triangles,
        const FBox& Bounds,
        const double ExpectedVolume,
        TArray<TArray<FVector>>& OutHulls,
        FVector& OutKernelPoint)
    {
        OutHulls.Reset();
        OutKernelPoint = FVector::ZeroVector;
        if (Triangles.Num() > UnrealGeoMaximumDetachedSolidCollisionHulls)
        {
            return false;
        }

        FVector KernelPoint = FVector::ZeroVector;
        if (!FindGeometryKernelPoint(
                Positions,
                Triangles,
                Bounds,
                KernelPoint))
        {
            return false;
        }

        double DecomposedVolume = 0.0;
        OutHulls.Reserve(Triangles.Num());
        for (const FGeometryTriangle& Triangle : Triangles)
        {
            const FVector& A = Positions[Triangle.VertexIndices[0]];
            const FVector& B = Positions[Triangle.VertexIndices[1]];
            const FVector& C = Positions[Triangle.VertexIndices[2]];
            const double SignedVolumeTimesSix = FVector::DotProduct(
                A - KernelPoint,
                FVector::CrossProduct(
                    B - KernelPoint,
                    C - KernelPoint));
            if (!FMath::IsFinite(SignedVolumeTimesSix) ||
                SignedVolumeTimesSix <=
                    GeometryMinimumVolumeCubicCentimeters * 6.0)
            {
                OutHulls.Reset();
                return false;
            }
            DecomposedVolume += SignedVolumeTimesSix / 6.0;
            OutHulls.Add({KernelPoint, A, B, C});
        }

        const double VolumeTolerance = FMath::Max(
            GeometryMinimumVolumeCubicCentimeters,
            ExpectedVolume * 1.0e-6);
        if (FMath::Abs(DecomposedVolume - ExpectedVolume) >
            VolumeTolerance)
        {
            OutHulls.Reset();
            return false;
        }
        OutKernelPoint = KernelPoint;
        return !OutHulls.IsEmpty();
    }

    bool IsGeometryPositionLess(const FVector& A, const FVector& B)
    {
        const FQuantizedGeometryPosition QuantizedA =
            QuantizeGeometryPosition(A);
        const FQuantizedGeometryPosition QuantizedB =
            QuantizeGeometryPosition(B);
        if (QuantizedA.X != QuantizedB.X)
        {
            return QuantizedA.X < QuantizedB.X;
        }
        if (QuantizedA.Y != QuantizedB.Y)
        {
            return QuantizedA.Y < QuantizedB.Y;
        }
        return QuantizedA.Z < QuantizedB.Z;
    }

    double ComputeConvexDynamicMeshVolume(
        const UE::Geometry::FDynamicMesh3& Mesh)
    {
        if (Mesh.VertexCount() < 4 || Mesh.TriangleCount() < 4)
        {
            return 0.0;
        }

        double VolumeTimesSix = 0.0;
        for (const int32 TriangleIndex : Mesh.TriangleIndicesItr())
        {
            const UE::Geometry::FIndex3i Triangle =
                Mesh.GetTriangle(TriangleIndex);
            const FVector3d A = Mesh.GetVertex(Triangle.A);
            const FVector3d B = Mesh.GetVertex(Triangle.B);
            const FVector3d C = Mesh.GetVertex(Triangle.C);
            VolumeTimesSix += FVector3d::DotProduct(
                A,
                FVector3d::CrossProduct(B, C));
        }
        return FMath::Abs(VolumeTimesSix) / 6.0;
    }

    bool BuildVerifiedGeneralConvexDecomposition(
        const TArray<FVector>& Positions,
        const TArray<FGeometryTriangle>& Triangles,
        const double ExpectedVolume,
        TArray<TArray<FVector>>& OutHulls,
        FString& OutReason)
    {
        OutHulls.Reset();
        OutReason.Reset();
        TArray<FVector3f> InputPositions;
        InputPositions.Reserve(Positions.Num());
        for (const FVector& Position : Positions)
        {
            InputPositions.Add(FVector3f(Position));
        }

        TArray<FIntVector> InputTriangles;
        InputTriangles.Reserve(Triangles.Num());
        for (const FGeometryTriangle& Triangle : Triangles)
        {
            // The authentication pass already proved outward, reciprocal
            // winding. GeometryCore's solid decomposition consumes that same
            // orientation; reversing it changes which volume is decomposed.
            InputTriangles.Add(FIntVector(
                Triangle.VertexIndices[0],
                Triangle.VertexIndices[1],
                Triangle.VertexIndices[2]));
        }

        UE::Geometry::FConvexDecomposition3 Decomposition;
        UE::Geometry::FConvexDecomposition3::FPreprocessMeshOptions Options;
        Options.bMergeEdges = true;
        Options.ThickenInputAfterHullFailure = 0.0;
        Decomposition.InitializeFromIndexMesh(
            InputPositions,
            InputTriangles,
            Options);
        if (!Decomposition.IsInputSolid())
        {
            OutReason = TEXT("GeometryCore preprocessing did not preserve a closed solid");
            return false;
        }

        Decomposition.bTreatAsSolid = true;
        Decomposition.bSplitDisconnectedComponents = true;
        Decomposition.MaxConvexEdgePlanes =
            UnrealGeoMaximumDetachedSolidCollisionHulls;
        constexpr double ExactCollisionErrorToleranceCentimeters = 0.001;
        Decomposition.Compute(
            UnrealGeoMaximumDetachedSolidCollisionHulls,
            0,
            ExactCollisionErrorToleranceCentimeters,
            GeometryConvexToleranceCentimeters,
            UnrealGeoMaximumDetachedSolidCollisionHulls);
        if (Decomposition.NumHulls() <= 0 ||
            Decomposition.NumHulls() >
                UnrealGeoMaximumDetachedSolidCollisionHulls)
        {
            OutReason = FString::Printf(
                TEXT("GeometryCore produced %d hulls"),
                Decomposition.NumHulls());
            return false;
        }

        double DecomposedVolume = 0.0;
        OutHulls.Reserve(Decomposition.NumHulls());
        for (int32 HullIndex = 0;
             HullIndex < Decomposition.NumHulls();
             ++HullIndex)
        {
            UE::Geometry::FDynamicMesh3 HullMesh =
                Decomposition.GetHullMesh(HullIndex);
            if (HullMesh.VertexCount() == 0 &&
                HullMesh.TriangleCount() == 0)
            {
                continue;
            }
            const double HullVolume =
                ComputeConvexDynamicMeshVolume(HullMesh);
            TSet<int32> ReferencedHullVertexIndices;
            for (const int32 TriangleIndex :
                 HullMesh.TriangleIndicesItr())
            {
                const UE::Geometry::FIndex3i Triangle =
                    HullMesh.GetTriangle(TriangleIndex);
                ReferencedHullVertexIndices.Add(Triangle.A);
                ReferencedHullVertexIndices.Add(Triangle.B);
                ReferencedHullVertexIndices.Add(Triangle.C);
            }
            if (!FMath::IsFinite(HullVolume) ||
                HullVolume <= GeometryMinimumVolumeCubicCentimeters ||
                ReferencedHullVertexIndices.Num() < 4)
            {
                OutHulls.Reset();
                OutReason = FString::Printf(
                    TEXT("GeometryCore hull %d is degenerate (vertices=%d triangles=%d closed=%s volume=%.9f)"),
                    HullIndex,
                    HullMesh.VertexCount(),
                    HullMesh.TriangleCount(),
                    HullMesh.IsClosed() ? TEXT("true") : TEXT("false"),
                    HullVolume);
                return false;
            }
            DecomposedVolume += HullVolume;

            TArray<FVector>& Hull = OutHulls.AddDefaulted_GetRef();
            Hull.Reserve(ReferencedHullVertexIndices.Num());
            for (const int32 VertexIndex : ReferencedHullVertexIndices)
            {
                Hull.Add(FVector(HullMesh.GetVertex(VertexIndex)));
            }
            Hull.Sort(IsGeometryPositionLess);
        }

        const double VolumeTolerance = FMath::Max(
            GeometryMinimumVolumeCubicCentimeters,
            ExpectedVolume * 1.0e-6);
        if (FMath::Abs(DecomposedVolume - ExpectedVolume) >
            VolumeTolerance)
        {
            OutHulls.Reset();
            OutReason = FString::Printf(
                TEXT("GeometryCore hull volume %.9f differs from source volume %.9f by %.9f (tolerance %.9f)"),
                DecomposedVolume,
                ExpectedVolume,
                FMath::Abs(DecomposedVolume - ExpectedVolume),
                VolumeTolerance);
            return false;
        }

        OutHulls.Sort([](
            const TArray<FVector>& A,
            const TArray<FVector>& B)
        {
            const int32 SharedCount = FMath::Min(A.Num(), B.Num());
            for (int32 PositionIndex = 0;
                 PositionIndex < SharedCount;
                 ++PositionIndex)
            {
                if (A[PositionIndex].Equals(B[PositionIndex], 0.005))
                {
                    continue;
                }
                return IsGeometryPositionLess(
                    A[PositionIndex],
                    B[PositionIndex]);
            }
            return A.Num() < B.Num();
        });
        return !OutHulls.IsEmpty();
    }
}

bool ValidateRedFactionUnrealGeoDetachedSolidGeometry(
    const TArray<FUnrealGeoDebrisMeshSection>& Sections,
    FUnrealGeoValidatedDetachedSolid& OutGeometry,
    FString& OutError,
    const bool bBuildCollisionGeometry,
    const double MinimumNormalWindingDot,
    const bool bOnlyWithKernel)
{
    OutGeometry = FUnrealGeoValidatedDetachedSolid();
    if (Sections.IsEmpty() ||
        Sections.Num() > UnrealGeoMaximumDetachedSolidSections ||
        !FMath::IsFinite(MinimumNormalWindingDot) ||
        MinimumNormalWindingDot < -1.0 ||
        MinimumNormalWindingDot >= 1.0)
    {
        OutError = TEXT("Detached UnrealGeo geometry has no sections or exceeds the section limit.");
        return false;
    }

    TArray<FVector> WeldedPositions;
    TMap<FQuantizedGeometryPosition, int32> WeldedIndexByPosition;
    TArray<FGeometryTriangle> Triangles;
    TMap<FGeometryEdgeKey, TArray<FGeometryEdgeUse>> EdgeUses;
    int32 TotalPayloadVertices = 0;

    for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
    {
        const FUnrealGeoDebrisMeshSection& Section = Sections[SectionIndex];
        TotalPayloadVertices += Section.Positions.Num();
        if (Section.TextureName.TrimStartAndEnd().IsEmpty() ||
            Section.Positions.Num() < 3 ||
            Section.Indices.IsEmpty() ||
            Section.Indices.Num() % 3 != 0 ||
            Section.Normals.Num() != Section.Positions.Num() ||
            Section.UV0.Num() != Section.Positions.Num() ||
            (!Section.VertexColors.IsEmpty() &&
                Section.VertexColors.Num() != Section.Positions.Num()) ||
            TotalPayloadVertices > UnrealGeoMaximumDetachedSolidVertices ||
            Triangles.Num() + Section.Indices.Num() / 3 >
                UnrealGeoMaximumDetachedSolidTriangles)
        {
            OutError = FString::Printf(
                TEXT("Detached UnrealGeo mesh section %d has inconsistent or excessive arrays."),
                SectionIndex);
            return false;
        }

        TArray<int32> WeldedSectionVertexIndices;
        WeldedSectionVertexIndices.Reserve(Section.Positions.Num());
        for (int32 VertexIndex = 0; VertexIndex < Section.Positions.Num(); ++VertexIndex)
        {
            const FVector& Position = Section.Positions[VertexIndex];
            const FVector& Normal = Section.Normals[VertexIndex];
            if (!IsFiniteGeometryVector(Position) ||
                Position.GetAbsMax() > GeometryMaximumCoordinateCentimeters ||
                !IsFiniteGeometryVector(Normal) ||
                Normal.SizeSquared() < 0.25 ||
                Normal.SizeSquared() > 4.0 ||
                !IsFiniteGeometryVector2(Section.UV0[VertexIndex]) ||
                FMath::Max(
                    FMath::Abs(Section.UV0[VertexIndex].X),
                    FMath::Abs(Section.UV0[VertexIndex].Y)) > 1.0e9 ||
                (!Section.VertexColors.IsEmpty() &&
                    (!IsFiniteGeometryColor(Section.VertexColors[VertexIndex]) ||
                        FMath::Max(
                            FMath::Max(
                                FMath::Abs(Section.VertexColors[VertexIndex].R),
                                FMath::Abs(Section.VertexColors[VertexIndex].G)),
                            FMath::Max(
                                FMath::Abs(Section.VertexColors[VertexIndex].B),
                                FMath::Abs(Section.VertexColors[VertexIndex].A))) >
                            1.0e6)))
            {
                OutError = FString::Printf(
                    TEXT("Detached UnrealGeo mesh section %d has an invalid vertex attribute."),
                    SectionIndex);
                return false;
            }

            const FQuantizedGeometryPosition QuantizedPosition =
                QuantizeGeometryPosition(Position);
            int32* WeldedVertexIndex = WeldedIndexByPosition.Find(QuantizedPosition);
            if (!WeldedVertexIndex)
            {
                const int32 NewWeldedVertexIndex = WeldedPositions.Add(
                    DequantizeGeometryPosition(QuantizedPosition));
                WeldedIndexByPosition.Add(QuantizedPosition, NewWeldedVertexIndex);
                WeldedVertexIndex = WeldedIndexByPosition.Find(QuantizedPosition);
            }
            WeldedSectionVertexIndices.Add(*WeldedVertexIndex);
        }

        for (int32 TriangleBaseIndex = 0;
             TriangleBaseIndex < Section.Indices.Num();
             TriangleBaseIndex += 3)
        {
            const int32 LocalIndices[] = {
                Section.Indices[TriangleBaseIndex + 0],
                Section.Indices[TriangleBaseIndex + 1],
                Section.Indices[TriangleBaseIndex + 2],
            };
            if (!Section.Positions.IsValidIndex(LocalIndices[0]) ||
                !Section.Positions.IsValidIndex(LocalIndices[1]) ||
                !Section.Positions.IsValidIndex(LocalIndices[2]))
            {
                OutError = FString::Printf(
                    TEXT("Detached UnrealGeo mesh section %d has an invalid triangle index."),
                    SectionIndex);
                return false;
            }

            FGeometryTriangle& Triangle = Triangles.AddDefaulted_GetRef();
            const int32 TriangleIndex = Triangles.Num() - 1;
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                Triangle.VertexIndices[CornerIndex] =
                    WeldedSectionVertexIndices[LocalIndices[CornerIndex]];
            }
            if (Triangle.VertexIndices[0] == Triangle.VertexIndices[1] ||
                Triangle.VertexIndices[1] == Triangle.VertexIndices[2] ||
                Triangle.VertexIndices[2] == Triangle.VertexIndices[0])
            {
                OutError = TEXT("Detached UnrealGeo geometry contains a collapsed triangle.");
                return false;
            }

            const FVector& A = WeldedPositions[Triangle.VertexIndices[0]];
            const FVector& B = WeldedPositions[Triangle.VertexIndices[1]];
            const FVector& C = WeldedPositions[Triangle.VertexIndices[2]];
            Triangle.Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (Triangle.Normal.IsNearlyZero())
            {
                OutError = TEXT("Detached UnrealGeo geometry contains a zero-area triangle.");
                return false;
            }
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                const double NormalDot = FVector::DotProduct(
                    Section.Normals[LocalIndices[CornerIndex]].GetSafeNormal(),
                    Triangle.Normal);
                if (NormalDot <= MinimumNormalWindingDot)
                {
                    OutError = FString::Printf(
                        TEXT("Detached UnrealGeo geometry section %d triangle %d corner %d has a normal opposed to its winding (dot=%.6f)."),
                        SectionIndex,
                        TriangleIndex,
                        CornerIndex,
                        NormalDot);
                    return false;
                }
            }

            for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
            {
                const int32 OriginVertexIndex = Triangle.VertexIndices[EdgeIndex];
                const int32 DestinationVertexIndex =
                    Triangle.VertexIndices[(EdgeIndex + 1) % 3];
                TArray<FGeometryEdgeUse>& Uses = EdgeUses.FindOrAdd(
                    MakeGeometryEdgeKey(OriginVertexIndex, DestinationVertexIndex));
                if (Uses.Num() >= 2)
                {
                    OutError = TEXT("Detached UnrealGeo geometry contains a non-manifold edge.");
                    return false;
                }
                Uses.Add({TriangleIndex, OriginVertexIndex, DestinationVertexIndex});
            }
        }
    }

    if (WeldedPositions.Num() < 4 || Triangles.Num() < 4)
    {
        OutError = TEXT("Detached UnrealGeo geometry cannot enclose a solid.");
        return false;
    }

    TArray<TArray<int32>> TriangleNeighbors;
    TriangleNeighbors.SetNum(Triangles.Num());
    for (const TPair<FGeometryEdgeKey, TArray<FGeometryEdgeUse>>& EdgeEntry : EdgeUses)
    {
        const TArray<FGeometryEdgeUse>& Uses = EdgeEntry.Value;
        if (Uses.Num() != 2)
        {
            OutError = TEXT("Detached UnrealGeo geometry contains an open boundary edge.");
            return false;
        }
        if (Uses[0].OriginVertexIndex != Uses[1].DestinationVertexIndex ||
            Uses[0].DestinationVertexIndex != Uses[1].OriginVertexIndex)
        {
            OutError = TEXT("Detached UnrealGeo geometry has inconsistent edge winding.");
            return false;
        }
        TriangleNeighbors[Uses[0].TriangleIndex].Add(Uses[1].TriangleIndex);
        TriangleNeighbors[Uses[1].TriangleIndex].Add(Uses[0].TriangleIndex);
    }

    TBitArray<> VisitedTriangles(false, Triangles.Num());
    TArray<int32> PendingTriangles = {0};
    VisitedTriangles[0] = true;
    for (int32 PendingIndex = 0; PendingIndex < PendingTriangles.Num(); ++PendingIndex)
    {
        for (const int32 NeighborTriangleIndex :
             TriangleNeighbors[PendingTriangles[PendingIndex]])
        {
            if (!VisitedTriangles[NeighborTriangleIndex])
            {
                VisitedTriangles[NeighborTriangleIndex] = true;
                PendingTriangles.Add(NeighborTriangleIndex);
            }
        }
    }
    if (PendingTriangles.Num() != Triangles.Num())
    {
        OutError = TEXT("Detached UnrealGeo geometry contains more than one connected solid.");
        return false;
    }

    FVector ReferencePoint = FVector::ZeroVector;
    for (const FVector& Position : WeldedPositions)
    {
        ReferencePoint += Position;
        OutGeometry.LocalBounds += Position;
    }
    ReferencePoint /= static_cast<double>(WeldedPositions.Num());

    double SignedVolumeTimesSix = 0.0;
    for (const FGeometryTriangle& Triangle : Triangles)
    {
        const FVector A = WeldedPositions[Triangle.VertexIndices[0]] - ReferencePoint;
        const FVector B = WeldedPositions[Triangle.VertexIndices[1]] - ReferencePoint;
        const FVector C = WeldedPositions[Triangle.VertexIndices[2]] - ReferencePoint;
        SignedVolumeTimesSix += FVector::DotProduct(A, FVector::CrossProduct(B, C));
    }
    OutGeometry.SignedVolumeCubicCentimeters = SignedVolumeTimesSix / 6.0;
    if (OutGeometry.SignedVolumeCubicCentimeters <=
        GeometryMinimumVolumeCubicCentimeters)
    {
        OutError = TEXT("Detached UnrealGeo geometry is inward-wound or has no positive enclosed volume.");
        OutGeometry = FUnrealGeoValidatedDetachedSolid();
        return false;
    }

    if (!bBuildCollisionGeometry)
    {
        OutGeometry.GeometryHash =
            ComputeDetachedSolidGeometryHash(Sections);
        OutGeometry.TriangleCount = Triangles.Num();
        OutError.Reset();
        return true;
    }

    bool bConvex = true;
    for (const FGeometryTriangle& Triangle : Triangles)
    {
        const FVector& PlaneOrigin = WeldedPositions[Triangle.VertexIndices[0]];
        for (const FVector& Position : WeldedPositions)
        {
            if (FVector::DotProduct(Triangle.Normal, Position - PlaneOrigin) >
                GeometryConvexToleranceCentimeters)
            {
                bConvex = false;
                break;
            }
        }
        if (!bConvex)
        {
            break;
        }
    }
    if (bConvex)
    {
        OutGeometry.ConvexCollisionVertices = WeldedPositions;
        OutGeometry.ConvexCollisionHulls.Add(WeldedPositions);
        OutGeometry.InteriorKernelPoint = ReferencePoint;
        OutGeometry.bHasInteriorKernelPoint = true;
    }
    else
    {
        FVector KernelPoint = FVector::ZeroVector;
        if (BuildExactKernelTetrahedra(
                WeldedPositions,
                Triangles,
                OutGeometry.LocalBounds,
                OutGeometry.SignedVolumeCubicCentimeters,
                OutGeometry.ConvexCollisionHulls,
                KernelPoint))
        {
            OutGeometry.InteriorKernelPoint = KernelPoint;
            OutGeometry.bHasInteriorKernelPoint = true;
        }
        else if (!bOnlyWithKernel)
        {
            FString DecompositionReason;
            if (!BuildVerifiedGeneralConvexDecomposition(
                    WeldedPositions,
                    Triangles,
                    OutGeometry.SignedVolumeCubicCentimeters,
                    OutGeometry.ConvexCollisionHulls,
                    DecompositionReason))
            {
                OutError = FString::Printf(
                    TEXT("Detached UnrealGeo geometry is concave and has no bounded volume-exact convex decomposition: %s."),
                    *DecompositionReason);
                OutGeometry = FUnrealGeoValidatedDetachedSolid();
                return false;
            }
        }
    }

    OutGeometry.GeometryHash = ComputeDetachedSolidGeometryHash(Sections);
    OutGeometry.TriangleCount = Triangles.Num();
    OutError.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
    void AppendTestCubeFace(
        FUnrealGeoDebrisMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal)
    {
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({A, B, C, D});
        Section.Normals.Append({Normal, Normal, Normal, Normal});
        Section.UV0.Append({
            FVector2D(0.0, 0.0),
            FVector2D(1.0, 0.0),
            FVector2D(1.0, 1.0),
            FVector2D(0.0, 1.0),
        });
        Section.VertexColors.Append({
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White,
        });
        Section.Indices.Append({
            BaseVertex + 0,
            BaseVertex + 1,
            BaseVertex + 2,
            BaseVertex + 0,
            BaseVertex + 2,
            BaseVertex + 3,
        });
    }

    FUnrealGeoDebrisMeshSection BuildTestCubeSection(const FVector& Center)
    {
        const FVector Minimum = Center - FVector(10.0);
        const FVector Maximum = Center + FVector(10.0);
        FUnrealGeoDebrisMeshSection Section;
        Section.TextureName = TEXT("rck_detached_test.tga");
        Section.bUseVertexColorsAsSurfaceShading = true;
        AppendTestCubeFace(
            Section,
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector::ForwardVector);
        AppendTestCubeFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            -FVector::ForwardVector);
        AppendTestCubeFace(
            Section,
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector::RightVector);
        AppendTestCubeFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            -FVector::RightVector);
        AppendTestCubeFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector::UpVector);
        AppendTestCubeFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            -FVector::UpVector);
        return Section;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoDetachedSolidGeometryContractTest,
    "UnrealRed.UnrealGeo.Chaos.DetachedSolidGeometryContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoDetachedSolidGeometryContractTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);

    const FUnrealGeoDebrisMeshSection Cube = BuildTestCubeSection(FVector::ZeroVector);
    FUnrealGeoValidatedDetachedSolid Geometry;
    FString Error;
    if (!TestTrue(
            TEXT("A connected outward convex cube is a valid exact detached solid"),
            ValidateRedFactionUnrealGeoDetachedSolidGeometry({Cube}, Geometry, Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("The cube retains twelve triangles"), Geometry.TriangleCount, 12);
    TestEqual(TEXT("A convex cube produces one exact Chaos hull"), Geometry.ConvexCollisionHulls.Num(), 1);
    TestEqual(TEXT("The cube collision hull welds to eight exact corners"), Geometry.ConvexCollisionVertices.Num(), 8);
    TestTrue(TEXT("The convex cube publishes an authenticated interior kernel"), Geometry.bHasInteriorKernelPoint);
    TestTrue(TEXT("The cube geometry hash is positive"), Geometry.GeometryHash > 0);
    TestTrue(TEXT("The cube volume is exact"), FMath::IsNearlyEqual(Geometry.SignedVolumeCubicCentimeters, 8000.0, 0.001));
    TestTrue(TEXT("The cube bounds remain exact"), Geometry.LocalBounds.GetExtent().Equals(FVector(10.0), 0.001));

    FUnrealGeoValidatedDetachedSolid RepeatedGeometry;
    TestTrue(
        TEXT("Repeated validation succeeds"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({Cube}, RepeatedGeometry, Error));
    TestEqual(TEXT("Detached geometry hashing is deterministic"), RepeatedGeometry.GeometryHash, Geometry.GeometryHash);

    FUnrealGeoDebrisMeshSection OpenCube = Cube;
    OpenCube.Indices.SetNum(OpenCube.Indices.Num() - 3);
    TestFalse(
        TEXT("An open shell is rejected"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({OpenCube}, RepeatedGeometry, Error));

    FUnrealGeoDebrisMeshSection MiswoundCube = Cube;
    Swap(MiswoundCube.Indices[0], MiswoundCube.Indices[1]);
    TestFalse(
        TEXT("A locally reversed face is rejected"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({MiswoundCube}, RepeatedGeometry, Error));

    FUnrealGeoDebrisMeshSection InwardCube = Cube;
    for (int32 TriangleBaseIndex = 0;
         TriangleBaseIndex < InwardCube.Indices.Num();
         TriangleBaseIndex += 3)
    {
        Swap(InwardCube.Indices[TriangleBaseIndex], InwardCube.Indices[TriangleBaseIndex + 1]);
    }
    for (FVector& Normal : InwardCube.Normals)
    {
        Normal *= -1.0;
    }
    TestFalse(
        TEXT("A completely inward shell is rejected"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({InwardCube}, RepeatedGeometry, Error));

    const FUnrealGeoDebrisMeshSection SecondCube = BuildTestCubeSection(FVector(40.0, 0.0, 0.0));
    TestFalse(
        TEXT("Two closed islands cannot masquerade as one detached solid"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({Cube, SecondCube}, RepeatedGeometry, Error));

    FUnrealGeoDebrisMeshSection ConcaveCube = Cube;
    for (FVector& Position : ConcaveCube.Positions)
    {
        if (Position.Equals(FVector(10.0, 10.0, 10.0), 0.001))
        {
            Position = FVector::ZeroVector;
        }
    }
    TestTrue(
        TEXT("A star-shaped concave solid receives an exact kernel decomposition"),
        ValidateRedFactionUnrealGeoDetachedSolidGeometry({ConcaveCube}, RepeatedGeometry, Error));
    TestTrue(
        TEXT("Concavity uses multiple bounded Chaos hulls"),
        RepeatedGeometry.ConvexCollisionHulls.Num() > 1 &&
            RepeatedGeometry.ConvexCollisionHulls.Num() <=
                UnrealGeoMaximumDetachedSolidCollisionHulls);
    TestTrue(
        TEXT("Every concave collision piece is an exact tetrahedron"),
        !RepeatedGeometry.ConvexCollisionHulls.ContainsByPredicate(
            [](const TArray<FVector>& Hull)
            {
                return Hull.Num() != 4;
            }));
    TestTrue(
        TEXT("The concave path does not expose the one-hull compatibility alias"),
        RepeatedGeometry.ConvexCollisionVertices.IsEmpty());
    TestTrue(
        TEXT("The star-shaped concave solid publishes its authenticated interior kernel"),
        RepeatedGeometry.bHasInteriorKernelPoint);
    return !HasAnyErrors();
}
#endif
