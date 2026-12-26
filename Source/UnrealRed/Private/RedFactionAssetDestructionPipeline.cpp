#include "RedFactionAssetDestructionPipeline.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionAssetDestruction, Log, All);

namespace
{
    constexpr double SourceFracturePositionScale = 100.0;
    constexpr double SourceFractureMinimumVolume = 0.001;
    constexpr uint64 FnvOffsetBasis = 14695981039346656037ull;
    constexpr uint64 FnvPrime = 1099511628211ull;

    struct FSourceFractureQuantizedPosition
    {
        int64 X = 0;
        int64 Y = 0;
        int64 Z = 0;

        bool operator==(const FSourceFractureQuantizedPosition& Other) const
        {
            return X == Other.X && Y == Other.Y && Z == Other.Z;
        }

        bool operator<(const FSourceFractureQuantizedPosition& Other) const
        {
            if (X != Other.X)
            {
                return X < Other.X;
            }
            if (Y != Other.Y)
            {
                return Y < Other.Y;
            }
            return Z < Other.Z;
        }

        friend uint32 GetTypeHash(const FSourceFractureQuantizedPosition& Position)
        {
            return HashCombineFast(
                HashCombineFast(::GetTypeHash(Position.X), ::GetTypeHash(Position.Y)),
                ::GetTypeHash(Position.Z));
        }
    };

    struct FSourceFractureEdgeKey
    {
        FSourceFractureQuantizedPosition A;
        FSourceFractureQuantizedPosition B;

        bool operator==(const FSourceFractureEdgeKey& Other) const
        {
            return A == Other.A && B == Other.B;
        }

        friend uint32 GetTypeHash(const FSourceFractureEdgeKey& Edge)
        {
            return HashCombineFast(GetTypeHash(Edge.A), GetTypeHash(Edge.B));
        }
    };

    struct FSourceFractureTriangle
    {
        int32 SourceSectionIndex = INDEX_NONE;
        int32 SourceTriangleIndex = INDEX_NONE;
        FVector Positions[3];
        FVector Normals[3];
        FVector2D UV0[3];
        FLinearColor Colors[3];
        FString TextureName;
        bool bUseVertexColorsAsSurfaceShading = false;
    };

    struct FSourceFracturePieceGroup
    {
        int32 ComponentIndex = INDEX_NONE;
        FVector InteriorAnchor = FVector::ZeroVector;
        TArray<int32> TriangleIndices;
        TSet<int32> SourceSectionIndices;
    };

    FSourceFractureQuantizedPosition QuantizeSourceFracturePosition(
        const FVector& Position)
    {
        return {
            FMath::RoundToInt64(Position.X * SourceFracturePositionScale),
            FMath::RoundToInt64(Position.Y * SourceFracturePositionScale),
            FMath::RoundToInt64(Position.Z * SourceFracturePositionScale)};
    }

    FVector DequantizeSourceFracturePosition(
        const FSourceFractureQuantizedPosition& Position)
    {
        return FVector(
            static_cast<double>(Position.X) / SourceFracturePositionScale,
            static_cast<double>(Position.Y) / SourceFracturePositionScale,
            static_cast<double>(Position.Z) / SourceFracturePositionScale);
    }

    FSourceFractureEdgeKey MakeSourceFractureEdgeKey(
        const FVector& PositionA,
        const FVector& PositionB)
    {
        FSourceFractureEdgeKey Edge{
            QuantizeSourceFracturePosition(PositionA),
            QuantizeSourceFracturePosition(PositionB)};
        if (Edge.B < Edge.A)
        {
            Swap(Edge.A, Edge.B);
        }
        return Edge;
    }

    bool IsFiniteSourceFractureVector(const FVector& Value)
    {
        return FMath::IsFinite(Value.X) &&
            FMath::IsFinite(Value.Y) &&
            FMath::IsFinite(Value.Z);
    }

    bool GatherSourceFractureTriangles(
        const TArray<FRedFactionMeshSection>& SourceSections,
        TArray<FSourceFractureTriangle>& OutTriangles,
        FString& OutError)
    {
        OutTriangles.Reset();
        if (SourceSections.IsEmpty() ||
            SourceSections.Num() > UnrealGeoMaximumDetachedSolidSections)
        {
            OutError = TEXT("UnrealGeo Assets requires one to thirty-two source mesh sections.");
            return false;
        }

        for (int32 SectionIndex = 0;
             SectionIndex < SourceSections.Num();
             ++SectionIndex)
        {
            const FRedFactionMeshSection& Section = SourceSections[SectionIndex];
            if (Section.Indices.IsEmpty() || Section.Indices.Num() % 3 != 0)
            {
                OutError = FString::Printf(
                    TEXT("UnrealGeo Assets source section %d has no complete triangles."),
                    SectionIndex);
                return false;
            }
            const bool bHasNormals =
                Section.Normals.Num() == Section.Positions.Num();
            const bool bHasUv0 = Section.UV0.Num() == Section.Positions.Num();
            const bool bHasColors =
                Section.VertexColors.Num() == Section.Positions.Num();
            for (int32 TriangleIndex = 0;
                 TriangleIndex < Section.Indices.Num() / 3;
                 ++TriangleIndex)
            {
                const int32 BaseIndex = TriangleIndex * 3;
                const int32 VertexIndices[3] = {
                    Section.Indices[BaseIndex + 0],
                    Section.Indices[BaseIndex + 1],
                    Section.Indices[BaseIndex + 2]};
                if (!Section.Positions.IsValidIndex(VertexIndices[0]) ||
                    !Section.Positions.IsValidIndex(VertexIndices[1]) ||
                    !Section.Positions.IsValidIndex(VertexIndices[2]))
                {
                    OutError = FString::Printf(
                        TEXT("UnrealGeo Assets source section %d triangle %d has an invalid vertex index."),
                        SectionIndex,
                        TriangleIndex);
                    return false;
                }

                FSourceFractureTriangle& Triangle =
                    OutTriangles.AddDefaulted_GetRef();
                Triangle.SourceSectionIndex = SectionIndex;
                Triangle.SourceTriangleIndex = TriangleIndex;
                Triangle.TextureName = Section.TextureName;
                Triangle.bUseVertexColorsAsSurfaceShading =
                    Section.bUseVertexColorsAsSurfaceShading;
                for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
                {
                    const int32 VertexIndex = VertexIndices[CornerIndex];
                    Triangle.Positions[CornerIndex] =
                        Section.Positions[VertexIndex];
                    Triangle.UV0[CornerIndex] = bHasUv0
                        ? Section.UV0[VertexIndex]
                        : FVector2D::ZeroVector;
                    Triangle.Colors[CornerIndex] = bHasColors
                        ? Section.VertexColors[VertexIndex]
                        : FLinearColor::White;
                }
                const FVector FaceNormal = FVector::CrossProduct(
                    Triangle.Positions[1] - Triangle.Positions[0],
                    Triangle.Positions[2] - Triangle.Positions[0]).GetSafeNormal();
                if (FaceNormal.IsNearlyZero() ||
                    !IsFiniteSourceFractureVector(Triangle.Positions[0]) ||
                    !IsFiniteSourceFractureVector(Triangle.Positions[1]) ||
                    !IsFiniteSourceFractureVector(Triangle.Positions[2]))
                {
                    OutError = FString::Printf(
                        TEXT("UnrealGeo Assets source section %d triangle %d is degenerate or non-finite."),
                        SectionIndex,
                        TriangleIndex);
                    return false;
                }
                for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
                {
                    Triangle.Normals[CornerIndex] = bHasNormals &&
                            IsFiniteSourceFractureVector(
                                Section.Normals[VertexIndices[CornerIndex]]) &&
                            !Section.Normals[VertexIndices[CornerIndex]].IsNearlyZero()
                        ? Section.Normals[VertexIndices[CornerIndex]].GetSafeNormal()
                        : FaceNormal;
                }
                const FVector AuthoredNormal = (
                    Triangle.Normals[0] +
                    Triangle.Normals[1] +
                    Triangle.Normals[2]).GetSafeNormal();
                if (bHasNormals &&
                    !AuthoredNormal.IsNearlyZero() &&
                    FVector::DotProduct(FaceNormal, AuthoredNormal) < 0.0)
                {
                    // Retail V3M faces commonly store clockwise indices with
                    // outward authored normals. Canonicalize solid winding
                    // while retaining each source corner's complete payload.
                    Swap(Triangle.Positions[1], Triangle.Positions[2]);
                    Swap(Triangle.Normals[1], Triangle.Normals[2]);
                    Swap(Triangle.UV0[1], Triangle.UV0[2]);
                    Swap(Triangle.Colors[1], Triangle.Colors[2]);
                }
            }
        }

        if (OutTriangles.IsEmpty() ||
            OutTriangles.Num() > UnrealGeoMaximumDetachedSolidTriangles)
        {
            OutError = FString::Printf(
                TEXT("UnrealGeo Assets source has %d triangles; exact source admission supports 1-%d before bounded connected grouping."),
                OutTriangles.Num(),
                UnrealGeoMaximumDetachedSolidTriangles);
            OutTriangles.Reset();
            return false;
        }
        OutError.Reset();
        return true;
    }

    bool BuildSourceFractureComponents(
        const TArray<FSourceFractureTriangle>& Triangles,
        TArray<TArray<int32>>& OutComponents,
        TArray<TArray<int32>>& OutTriangleNeighbors,
        FString& OutError)
    {
        TMap<FSourceFractureEdgeKey, TArray<int32>> TrianglesByEdge;
        for (int32 TriangleIndex = 0;
             TriangleIndex < Triangles.Num();
             ++TriangleIndex)
        {
            const FSourceFractureTriangle& Triangle = Triangles[TriangleIndex];
            for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
            {
                const FSourceFractureEdgeKey Edge = MakeSourceFractureEdgeKey(
                    Triangle.Positions[EdgeIndex],
                    Triangle.Positions[(EdgeIndex + 1) % 3]);
                TrianglesByEdge.FindOrAdd(Edge).Add(TriangleIndex);
            }
        }

        TArray<TArray<int32>> Neighbors;
        Neighbors.SetNum(Triangles.Num());
        for (const TPair<FSourceFractureEdgeKey, TArray<int32>>& EdgeEntry :
             TrianglesByEdge)
        {
            if (EdgeEntry.Value.Num() != 2)
            {
                OutError = FString::Printf(
                    TEXT("UnrealGeo Assets source is open or non-manifold at a welded edge with %d incident triangles."),
                    EdgeEntry.Value.Num());
                return false;
            }
            Neighbors[EdgeEntry.Value[0]].AddUnique(EdgeEntry.Value[1]);
            Neighbors[EdgeEntry.Value[1]].AddUnique(EdgeEntry.Value[0]);
        }

        OutComponents.Reset();
        TBitArray<> Visited(false, Triangles.Num());
        for (int32 SeedTriangleIndex = 0;
             SeedTriangleIndex < Triangles.Num();
             ++SeedTriangleIndex)
        {
            if (Visited[SeedTriangleIndex])
            {
                continue;
            }
            TArray<int32>& Component = OutComponents.AddDefaulted_GetRef();
            Component.Add(SeedTriangleIndex);
            Visited[SeedTriangleIndex] = true;
            for (int32 PendingIndex = 0;
                 PendingIndex < Component.Num();
                 ++PendingIndex)
            {
                for (const int32 NeighborIndex : Neighbors[Component[PendingIndex]])
                {
                    if (!Visited[NeighborIndex])
                    {
                        Visited[NeighborIndex] = true;
                        Component.Add(NeighborIndex);
                    }
                }
            }
            Component.Sort();
        }
        OutTriangleNeighbors = MoveTemp(Neighbors);
        OutError.Reset();
        return !OutComponents.IsEmpty();
    }

    void AppendPayloadTriangle(
        FUnrealGeoDebrisMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& NormalA,
        const FVector& NormalB,
        const FVector& NormalC,
        const FVector2D& UvA,
        const FVector2D& UvB,
        const FVector2D& UvC,
        const FLinearColor& ColorA,
        const FLinearColor& ColorB,
        const FLinearColor& ColorC)
    {
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({A, B, C});
        Section.Indices.Append({BaseVertex, BaseVertex + 1, BaseVertex + 2});
        Section.Normals.Append({NormalA, NormalB, NormalC});
        Section.UV0.Append({UvA, UvB, UvC});
        Section.VertexColors.Append({ColorA, ColorB, ColorC});
    }

    TArray<FUnrealGeoDebrisMeshSection> BuildSourceComponentPayload(
        const TArray<FSourceFractureTriangle>& Triangles,
        const TArray<int32>& ComponentTriangleIndices)
    {
        TArray<FUnrealGeoDebrisMeshSection> Sections;
        TMap<int32, int32> PayloadSectionBySourceSection;
        for (const int32 TriangleIndex : ComponentTriangleIndices)
        {
            const FSourceFractureTriangle& Triangle = Triangles[TriangleIndex];
            int32* PayloadSectionIndex = PayloadSectionBySourceSection.Find(
                Triangle.SourceSectionIndex);
            if (!PayloadSectionIndex)
            {
                FUnrealGeoDebrisMeshSection& NewSection =
                    Sections.AddDefaulted_GetRef();
                NewSection.TextureName = Triangle.TextureName;
                NewSection.bUseVertexColorsAsSurfaceShading =
                    Triangle.bUseVertexColorsAsSurfaceShading;
                PayloadSectionBySourceSection.Add(
                    Triangle.SourceSectionIndex,
                    Sections.Num() - 1);
                PayloadSectionIndex = PayloadSectionBySourceSection.Find(
                    Triangle.SourceSectionIndex);
            }
            AppendPayloadTriangle(
                Sections[*PayloadSectionIndex],
                Triangle.Positions[0],
                Triangle.Positions[1],
                Triangle.Positions[2],
                Triangle.Normals[0],
                Triangle.Normals[1],
                Triangle.Normals[2],
                Triangle.UV0[0],
                Triangle.UV0[1],
                Triangle.UV0[2],
                Triangle.Colors[0],
                Triangle.Colors[1],
                Triangle.Colors[2]);
        }
        return Sections;
    }

    void AppendOutwardTetrahedronFace(
        FUnrealGeoDebrisMeshSection& Section,
        FVector A,
        FVector B,
        FVector C,
        const FVector& OppositeVertex)
    {
        FVector Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
        if (FVector::DotProduct(Normal, OppositeVertex - A) > 0.0)
        {
            Swap(B, C);
            Normal *= -1.0;
        }
        const auto BuildUv = [](const FVector& Position)
        {
            return FVector2D(Position.X, Position.Y) * 0.01;
        };
        const FLinearColor InteriorColor(0.72f, 0.68f, 0.60f, 1.0f);
        AppendPayloadTriangle(
            Section,
            A,
            B,
            C,
            Normal,
            Normal,
            Normal,
            BuildUv(A),
            BuildUv(B),
            BuildUv(C),
            InteriorColor,
            InteriorColor,
            InteriorColor);
    }

    bool BuildSourceTriangleGroupPiece(
        const TArray<FSourceFractureTriangle>& SourceTriangles,
        const TArray<int32>& TriangleIndices,
        const FVector& InteriorAnchor,
        const FString& InteriorTextureName,
        const int32 PieceId,
        const ERedFactionMaterialId PhysicsMaterialId,
        FRedFactionSourceFracturePieceState& OutPiece,
        FUnrealGeoValidatedDetachedSolid& OutGeometry,
        FString& OutError)
    {
        if (TriangleIndices.IsEmpty())
        {
            OutError = TEXT("UnrealGeo Assets cannot build an empty connected source group.");
            return false;
        }

        TMap<FSourceFractureQuantizedPosition, FVector> UniquePositions;
        TSet<int32> SourceSectionIndices;
        TMap<FSourceFractureEdgeKey, int32> EdgeUseCounts;
        for (const int32 TriangleIndex : TriangleIndices)
        {
            if (!SourceTriangles.IsValidIndex(TriangleIndex))
            {
                OutError = TEXT("UnrealGeo Assets connected source group has an invalid triangle index.");
                return false;
            }
            const FSourceFractureTriangle& Triangle =
                SourceTriangles[TriangleIndex];
            SourceSectionIndices.Add(Triangle.SourceSectionIndex);
            const double SignedVolumeTimesSix = FVector::DotProduct(
                Triangle.Positions[0] - InteriorAnchor,
                FVector::CrossProduct(
                    Triangle.Positions[1] - InteriorAnchor,
                    Triangle.Positions[2] - InteriorAnchor));
            if (!FMath::IsFinite(SignedVolumeTimesSix) ||
                SignedVolumeTimesSix / 6.0 <= SourceFractureMinimumVolume)
            {
                OutError = FString::Printf(
                    TEXT("UnrealGeo Assets source group %d contains a triangle that cannot form non-degenerate source volume."),
                    PieceId);
                return false;
            }
            for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
            {
                UniquePositions.FindOrAdd(
                    QuantizeSourceFracturePosition(
                        Triangle.Positions[CornerIndex]),
                    Triangle.Positions[CornerIndex]);
                ++EdgeUseCounts.FindOrAdd(MakeSourceFractureEdgeKey(
                    Triangle.Positions[CornerIndex],
                    Triangle.Positions[(CornerIndex + 1) % 3]));
            }
        }

        int32 BoundaryEdgeCount = 0;
        for (const TPair<FSourceFractureEdgeKey, int32>& EdgeUse :
             EdgeUseCounts)
        {
            if (EdgeUse.Value == 1)
            {
                ++BoundaryEdgeCount;
            }
            else if (EdgeUse.Value != 2)
            {
                OutError = TEXT("UnrealGeo Assets connected source group has a non-manifold local edge.");
                return false;
            }
        }
        const int32 RequiredSectionCount =
            SourceSectionIndices.Num() + (BoundaryEdgeCount > 0 ? 1 : 0);
        if (RequiredSectionCount <= 0 ||
            RequiredSectionCount >
                RedFactionMaximumSourceFractureSectionsPerPiece)
        {
            OutError = TEXT("UnrealGeo Assets connected source group exceeds the bounded source/interior section count.");
            return false;
        }

        OutPiece = FRedFactionSourceFracturePieceState();
        OutPiece.PieceId = PieceId;
        OutPiece.PhysicsMaterialId = PhysicsMaterialId;
        TArray<FSourceFractureQuantizedPosition> OrderedPositions;
        UniquePositions.GenerateKeyArray(OrderedPositions);
        OrderedPositions.Sort();
        OutPiece.LocalCenter = InteriorAnchor;
        for (const FSourceFractureQuantizedPosition& Position :
             OrderedPositions)
        {
            OutPiece.LocalCenter += UniquePositions.FindChecked(Position);
        }
        OutPiece.LocalCenter /=
            static_cast<double>(UniquePositions.Num() + 1);
        // Keep every piece on the same weld lattice as the authenticated source.
        // Rendering still reconstructs the original positions exactly because the
        // unsnapped source corners are stored relative to this shared-grid origin.
        OutPiece.LocalCenter = DequantizeSourceFracturePosition(
            QuantizeSourceFracturePosition(OutPiece.LocalCenter));

        TMap<int32, int32> PieceSectionBySourceSection;
        for (const int32 TriangleIndex : TriangleIndices)
        {
            const FSourceFractureTriangle& Triangle =
                SourceTriangles[TriangleIndex];
            int32* PieceSectionIndex = PieceSectionBySourceSection.Find(
                Triangle.SourceSectionIndex);
            if (!PieceSectionIndex)
            {
                FUnrealGeoDebrisMeshSection& Exterior =
                    OutPiece.MeshSections.AddDefaulted_GetRef();
                Exterior.TextureName = Triangle.TextureName;
                Exterior.bUseVertexColorsAsSurfaceShading =
                    Triangle.bUseVertexColorsAsSurfaceShading;
                PieceSectionBySourceSection.Add(
                    Triangle.SourceSectionIndex,
                    OutPiece.MeshSections.Num() - 1);
                PieceSectionIndex = PieceSectionBySourceSection.Find(
                    Triangle.SourceSectionIndex);
            }
            AppendPayloadTriangle(
                OutPiece.MeshSections[*PieceSectionIndex],
                Triangle.Positions[0] - OutPiece.LocalCenter,
                Triangle.Positions[1] - OutPiece.LocalCenter,
                Triangle.Positions[2] - OutPiece.LocalCenter,
                Triangle.Normals[0],
                Triangle.Normals[1],
                Triangle.Normals[2],
                Triangle.UV0[0],
                Triangle.UV0[1],
                Triangle.UV0[2],
                Triangle.Colors[0],
                Triangle.Colors[1],
                Triangle.Colors[2]);
        }

        FUnrealGeoDebrisMeshSection* Interior = nullptr;
        if (BoundaryEdgeCount > 0)
        {
            Interior = &OutPiece.MeshSections.AddDefaulted_GetRef();
            const FSourceFractureTriangle& FirstTriangle =
                SourceTriangles[TriangleIndices[0]];
            Interior->TextureName = InteriorTextureName.IsEmpty()
                ? (FirstTriangle.TextureName.IsEmpty()
                    ? FString(TEXT("rck_default.tga"))
                    : FirstTriangle.TextureName)
                : InteriorTextureName;
            Interior->bUseVertexColorsAsSurfaceShading = true;
        }
        const FVector CenteredAnchor = InteriorAnchor - OutPiece.LocalCenter;
        for (const int32 TriangleIndex : TriangleIndices)
        {
            const FSourceFractureTriangle& Triangle =
                SourceTriangles[TriangleIndex];
            for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
            {
                if (EdgeUseCounts.FindRef(MakeSourceFractureEdgeKey(
                        Triangle.Positions[EdgeIndex],
                        Triangle.Positions[(EdgeIndex + 1) % 3])) != 1)
                {
                    continue;
                }
                AppendOutwardTetrahedronFace(
                    *Interior,
                    Triangle.Positions[EdgeIndex] - OutPiece.LocalCenter,
                    CenteredAnchor,
                    Triangle.Positions[(EdgeIndex + 1) % 3] -
                        OutPiece.LocalCenter,
                    Triangle.Positions[(EdgeIndex + 2) % 3] -
                        OutPiece.LocalCenter);
            }
        }

        if (!ValidateRedFactionSourceFracturePieceState(
                OutPiece,
                OutGeometry,
                OutError))
        {
            return false;
        }
        OutPiece.GeometryHash = OutGeometry.GeometryHash;
        return true;
    }

    bool ReduceSourceFracturePieceGroups(
        const TArray<TArray<int32>>& TriangleNeighbors,
        TArray<FSourceFracturePieceGroup>& Groups,
        FString& OutError)
    {
        if (Groups.Num() <= RedFactionMaximumSourceFracturePieces)
        {
            OutError.Reset();
            return true;
        }

        TArray<int32> GroupByTriangle;
        GroupByTriangle.Init(INDEX_NONE, TriangleNeighbors.Num());
        for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
        {
            for (const int32 TriangleIndex : Groups[GroupIndex].TriangleIndices)
            {
                if (!GroupByTriangle.IsValidIndex(TriangleIndex) ||
                    GroupByTriangle[TriangleIndex] != INDEX_NONE)
                {
                    OutError = TEXT("UnrealGeo Assets connected grouping has duplicate or invalid source-triangle ownership.");
                    return false;
                }
                GroupByTriangle[TriangleIndex] = GroupIndex;
            }
        }

        TArray<TSet<int32>> GroupNeighbors;
        GroupNeighbors.SetNum(Groups.Num());
        for (int32 TriangleIndex = 0;
             TriangleIndex < TriangleNeighbors.Num();
             ++TriangleIndex)
        {
            const int32 GroupIndex = GroupByTriangle[TriangleIndex];
            if (!Groups.IsValidIndex(GroupIndex))
            {
                OutError = TEXT("UnrealGeo Assets connected grouping did not cover every source triangle.");
                return false;
            }
            for (const int32 NeighborTriangle :
                 TriangleNeighbors[TriangleIndex])
            {
                const int32 NeighborGroup =
                    GroupByTriangle[NeighborTriangle];
                if (NeighborGroup != GroupIndex)
                {
                    GroupNeighbors[GroupIndex].Add(NeighborGroup);
                }
            }
        }

        TBitArray<> ActiveGroups(true, Groups.Num());
        int32 ActiveGroupCount = Groups.Num();
        while (ActiveGroupCount > RedFactionMaximumSourceFracturePieces)
        {
            int32 BestGroupA = INDEX_NONE;
            int32 BestGroupB = INDEX_NONE;
            int32 BestCombinedTriangleCount = MAX_int32;
            for (int32 GroupA = 0; GroupA < Groups.Num(); ++GroupA)
            {
                if (!ActiveGroups[GroupA])
                {
                    continue;
                }
                for (const int32 NeighborGroup : GroupNeighbors[GroupA])
                {
                    const int32 GroupB = FMath::Max(GroupA, NeighborGroup);
                    const int32 CanonicalGroupA =
                        FMath::Min(GroupA, NeighborGroup);
                    if (CanonicalGroupA != GroupA ||
                        !ActiveGroups.IsValidIndex(GroupB) ||
                        !ActiveGroups[GroupB] ||
                        Groups[GroupA].ComponentIndex !=
                            Groups[GroupB].ComponentIndex)
                    {
                        continue;
                    }
                    TSet<int32> CombinedSections =
                        Groups[GroupA].SourceSectionIndices;
                    CombinedSections.Append(
                        Groups[GroupB].SourceSectionIndices);
                    if (CombinedSections.Num() >=
                        RedFactionMaximumSourceFractureSectionsPerPiece)
                    {
                        continue;
                    }
                    const int32 CombinedTriangleCount =
                        Groups[GroupA].TriangleIndices.Num() +
                        Groups[GroupB].TriangleIndices.Num();
                    if (CombinedTriangleCount < BestCombinedTriangleCount ||
                        (CombinedTriangleCount == BestCombinedTriangleCount &&
                            (BestGroupA == INDEX_NONE ||
                                GroupA < BestGroupA ||
                                (GroupA == BestGroupA &&
                                    GroupB < BestGroupB))))
                    {
                        BestCombinedTriangleCount = CombinedTriangleCount;
                        BestGroupA = GroupA;
                        BestGroupB = GroupB;
                    }
                }
            }
            if (BestGroupA == INDEX_NONE || BestGroupB == INDEX_NONE)
            {
                OutError = FString::Printf(
                    TEXT("UnrealGeo Assets cannot reduce %d connected source groups to the bounded %d-piece limit without crossing source components or material-section bounds."),
                    ActiveGroupCount,
                    RedFactionMaximumSourceFracturePieces);
                return false;
            }

            Groups[BestGroupA].TriangleIndices.Append(
                Groups[BestGroupB].TriangleIndices);
            Groups[BestGroupA].TriangleIndices.Sort();
            Groups[BestGroupA].SourceSectionIndices.Append(
                Groups[BestGroupB].SourceSectionIndices);

            TArray<int32> RemovedGroupNeighbors =
                GroupNeighbors[BestGroupB].Array();
            for (const int32 NeighborGroup : RemovedGroupNeighbors)
            {
                if (!ActiveGroups.IsValidIndex(NeighborGroup) ||
                    !ActiveGroups[NeighborGroup] ||
                    NeighborGroup == BestGroupA)
                {
                    continue;
                }
                GroupNeighbors[NeighborGroup].Remove(BestGroupB);
                GroupNeighbors[NeighborGroup].Add(BestGroupA);
                GroupNeighbors[BestGroupA].Add(NeighborGroup);
            }
            GroupNeighbors[BestGroupA].Remove(BestGroupA);
            GroupNeighbors[BestGroupA].Remove(BestGroupB);
            GroupNeighbors[BestGroupB].Reset();
            ActiveGroups[BestGroupB] = false;
            --ActiveGroupCount;
        }

        TArray<FSourceFracturePieceGroup> ReducedGroups;
        ReducedGroups.Reserve(ActiveGroupCount);
        for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
        {
            if (ActiveGroups[GroupIndex])
            {
                ReducedGroups.Add(MoveTemp(Groups[GroupIndex]));
            }
        }
        ReducedGroups.Sort(
            [](const FSourceFracturePieceGroup& A,
               const FSourceFracturePieceGroup& B)
            {
                return A.TriangleIndices[0] < B.TriangleIndices[0];
            });
        Groups = MoveTemp(ReducedGroups);
        OutError.Reset();
        return true;
    }

    int64 BuildSourceFractureAggregateHash(TArray<int64> ComponentHashes)
    {
        ComponentHashes.Sort();
        uint64 Hash = FnvOffsetBasis;
        for (const int64 ComponentHash : ComponentHashes)
        {
            const uint64 Value = static_cast<uint64>(ComponentHash);
            for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
            {
                Hash ^= (Value >> (ByteIndex * 8)) & 0xffull;
                Hash *= FnvPrime;
            }
        }
        const int64 PositiveHash = static_cast<int64>(Hash & MAX_int64);
        return PositiveHash > 0 ? PositiveHash : 1;
    }
}

FRedFactionAssetDestructionPipelineProfile
FRedFactionAssetDestructionPipelineProfile::ForPipeline(
    const ERedFactionAssetDestructionPipeline Pipeline)
{
    FRedFactionAssetDestructionPipelineProfile Profile;
    if (ResolveRedFactionAssetDestructionPipeline(Pipeline) ==
        ERedFactionAssetDestructionPipeline::UnrealGeo)
    {
        Profile.bUseDecodedReplacementModels = false;
        Profile.bFractureLiveSourceMesh = true;
        Profile.bRequireSourceGeometryHash = true;
        Profile.bFailIntactOnUnsupportedSource = true;
    }
    return Profile;
}

void ExtractRedFactionSourceFractureSections(
    const FRedFactionMeshAsset& MeshAsset,
    const int32 LodIndex,
    TArray<FRedFactionMeshSection>& OutSections)
{
    OutSections.Reset();
    for (const FRedFactionMeshSubmesh& Submesh : MeshAsset.Submeshes)
    {
        if (Submesh.Lods.IsEmpty())
        {
            continue;
        }
        const int32 ClampedLodIndex =
            FMath::Clamp(LodIndex, 0, Submesh.Lods.Num() - 1);
        for (const FRedFactionMeshSection& SourceSection :
             Submesh.Lods[ClampedLodIndex].Sections)
        {
            FRedFactionMeshSection& Section = OutSections.Add_GetRef(SourceSection);
            if (Section.TextureName.IsEmpty() &&
                Submesh.Materials.IsValidIndex(Section.MaterialIndex) &&
                !Submesh.Materials[Section.MaterialIndex].DiffuseMapName.IsEmpty())
            {
                Section.TextureName =
                    Submesh.Materials[Section.MaterialIndex].DiffuseMapName;
            }
        }
    }
}

bool ValidateRedFactionSourceFracturePieceState(
    const FRedFactionSourceFracturePieceState& Piece,
    FUnrealGeoValidatedDetachedSolid& OutGeometry,
    FString& OutError)
{
    if (Piece.PieceId < 0 ||
        Piece.MeshSections.IsEmpty() ||
        Piece.MeshSections.Num() >
            RedFactionMaximumSourceFractureSectionsPerPiece ||
        !IsRedFactionMaterialIdValid(Piece.PhysicsMaterialId) ||
        !IsFiniteSourceFractureVector(Piece.LocalCenter) ||
        Piece.RelativeRotation.ContainsNaN() ||
        !IsFiniteSourceFractureVector(Piece.LinearVelocity) ||
        !IsFiniteSourceFractureVector(Piece.AngularVelocityDegrees) ||
        !FMath::IsFinite(Piece.MassKg) || Piece.MassKg <= 0.0f)
    {
        OutError = TEXT("UnrealGeo Assets fracture piece has invalid bounded state.");
        return false;
    }
    if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
            Piece.MeshSections,
            OutGeometry,
            OutError,
            true,
            -1.0))
    {
        return false;
    }
    if (Piece.GeometryHash > 0 &&
        Piece.GeometryHash != OutGeometry.GeometryHash)
    {
        OutError = TEXT("UnrealGeo Assets fracture piece geometry hash does not match its source-derived mesh.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool ValidateRedFactionSourceFractureState(
    const FRedFactionSourceFractureState& State,
    FString& OutError)
{
    if (State.SchemaVersion != RedFactionSourceFractureSchemaVersion ||
        !State.bCommitted ||
        State.SourceGeometryHash <= 0 ||
        State.SourceTriangleCount <= 0 ||
        State.SourceTriangleCount > UnrealGeoMaximumDetachedSolidTriangles ||
        !FMath::IsFinite(State.SourceVolumeCubicCentimeters) ||
        State.SourceVolumeCubicCentimeters <= SourceFractureMinimumVolume ||
        State.FractureRevision <= 0 ||
        State.Pieces.IsEmpty() ||
        State.Pieces.Num() > RedFactionMaximumSourceFracturePieces)
    {
        OutError = TEXT("UnrealGeo Assets fracture state violates its schema or bounded source contract.");
        return false;
    }

    double PieceVolume = 0.0;
    TSet<int32> PieceIds;
    for (int32 PieceIndex = 0;
         PieceIndex < State.Pieces.Num();
         ++PieceIndex)
    {
        const FRedFactionSourceFracturePieceState& Piece = State.Pieces[PieceIndex];
        if (Piece.PieceId != PieceIndex ||
            Piece.GeometryHash <= 0 ||
            PieceIds.Contains(Piece.PieceId))
        {
            OutError = TEXT("UnrealGeo Assets fracture state has unstable piece identity.");
            return false;
        }
        PieceIds.Add(Piece.PieceId);
        FUnrealGeoValidatedDetachedSolid PieceGeometry;
        if (!ValidateRedFactionSourceFracturePieceState(
                Piece,
                PieceGeometry,
                OutError))
        {
            return false;
        }
        PieceVolume += PieceGeometry.SignedVolumeCubicCentimeters;
    }

    const double VolumeTolerance = FMath::Max(
        0.01,
        State.SourceVolumeCubicCentimeters * 1.0e-5);
    if (!FMath::IsNearlyEqual(
            PieceVolume,
            State.SourceVolumeCubicCentimeters,
            VolumeTolerance))
    {
        OutError = FString::Printf(
            TEXT("UnrealGeo Assets fracture pieces do not conserve source volume (pieces=%.9f source=%.9f tolerance=%.9f)."),
            PieceVolume,
            State.SourceVolumeCubicCentimeters,
            VolumeTolerance);
        return false;
    }
    OutError.Reset();
    return true;
}

bool BuildRedFactionSourceFractureState(
    const TArray<FRedFactionMeshSection>& SourceSections,
    const FTransform& SourceTransform,
    const FVector& WorldImpactPoint,
    const FVector& WorldImpulseDirection,
    const float LaunchSpeedCentimeters,
    const FString& InteriorTextureName,
    const ERedFactionMaterialId PhysicsMaterialId,
    const int32 FractureRevision,
    const int32 RandomSeed,
    FRedFactionSourceFractureState& OutState,
    FString& OutError)
{
    OutState = FRedFactionSourceFractureState();
    if (!IsRedFactionMaterialIdValid(PhysicsMaterialId) ||
        FractureRevision <= 0 ||
        SourceTransform.ContainsNaN() ||
        !IsFiniteSourceFractureVector(WorldImpactPoint) ||
        !IsFiniteSourceFractureVector(WorldImpulseDirection) ||
        !FMath::IsFinite(LaunchSpeedCentimeters) ||
        LaunchSpeedCentimeters < 0.0f)
    {
        OutError = TEXT("UnrealGeo Assets fracture preparation received invalid material, transform, impact, or revision state.");
        return false;
    }

    TArray<FSourceFractureTriangle> Triangles;
    if (!GatherSourceFractureTriangles(SourceSections, Triangles, OutError))
    {
        return false;
    }
    TArray<TArray<int32>> Components;
    TArray<TArray<int32>> TriangleNeighbors;
    if (!BuildSourceFractureComponents(
            Triangles,
            Components,
            TriangleNeighbors,
            OutError))
    {
        return false;
    }

    OutState.SchemaVersion = RedFactionSourceFractureSchemaVersion;
    OutState.SourceTriangleCount = Triangles.Num();
    OutState.FractureRevision = FractureRevision;
    OutState.RandomSeed = RandomSeed;
    TArray<int64> ComponentHashes;
    ComponentHashes.Reserve(Components.Num());
    const FRedFactionMaterialPhysics& Material =
        GetRedFactionMaterialPhysics(PhysicsMaterialId);
    const double SourceScaleVolume = FMath::Abs(
        SourceTransform.GetScale3D().X *
        SourceTransform.GetScale3D().Y *
        SourceTransform.GetScale3D().Z);
    if (!FMath::IsFinite(SourceScaleVolume) ||
        SourceScaleVolume <= UE_DOUBLE_SMALL_NUMBER)
    {
        OutError = TEXT("UnrealGeo Assets source transform has no physical volume.");
        OutState = FRedFactionSourceFractureState();
        return false;
    }

    TArray<FSourceFracturePieceGroup> PieceGroups;
    PieceGroups.Reserve(Triangles.Num());
    for (int32 ComponentIndex = 0;
         ComponentIndex < Components.Num();
         ++ComponentIndex)
    {
        const TArray<int32>& ComponentTriangleIndices =
            Components[ComponentIndex];
        const TArray<FUnrealGeoDebrisMeshSection> ComponentPayload =
            BuildSourceComponentPayload(Triangles, ComponentTriangleIndices);
        FUnrealGeoValidatedDetachedSolid ComponentGeometry;
        if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
                ComponentPayload,
                ComponentGeometry,
                OutError,
                true,
                -1.0,
                true))
        {
            OutError = FString::Printf(
                TEXT("UnrealGeo Assets source component is unsupported: %s"),
                *OutError);
            OutState = FRedFactionSourceFractureState();
            return false;
        }
        if (!ComponentGeometry.bHasInteriorKernelPoint ||
            !IsFiniteSourceFractureVector(
                ComponentGeometry.InteriorKernelPoint))
        {
            OutError = TEXT("UnrealGeo Assets requires each closed source component to expose an exact interior kernel; the intact asset is retained.");
            OutState = FRedFactionSourceFractureState();
            return false;
        }

        ComponentHashes.Add(ComponentGeometry.GeometryHash);
        OutState.SourceVolumeCubicCentimeters +=
            ComponentGeometry.SignedVolumeCubicCentimeters;
        const FVector InteriorAnchor =
            ComponentGeometry.InteriorKernelPoint;
        for (const int32 TriangleIndex : ComponentTriangleIndices)
        {
            FSourceFracturePieceGroup& Group =
                PieceGroups.AddDefaulted_GetRef();
            Group.ComponentIndex = ComponentIndex;
            Group.InteriorAnchor = InteriorAnchor;
            Group.TriangleIndices.Add(TriangleIndex);
            Group.SourceSectionIndices.Add(
                Triangles[TriangleIndex].SourceSectionIndex);
        }
    }

    if (!ReduceSourceFracturePieceGroups(
            TriangleNeighbors,
            PieceGroups,
            OutError))
    {
        OutState = FRedFactionSourceFractureState();
        return false;
    }

    for (int32 PieceId = 0; PieceId < PieceGroups.Num(); ++PieceId)
    {
        const FSourceFracturePieceGroup& Group = PieceGroups[PieceId];
        FRedFactionSourceFracturePieceState Piece;
        FUnrealGeoValidatedDetachedSolid PieceGeometry;
        if (!BuildSourceTriangleGroupPiece(
                Triangles,
                Group.TriangleIndices,
                Group.InteriorAnchor,
                InteriorTextureName,
                PieceId,
                PhysicsMaterialId,
                Piece,
                PieceGeometry,
                OutError))
        {
            OutState = FRedFactionSourceFractureState();
            return false;
        }

        const FVector WorldPieceCenter =
            SourceTransform.TransformPosition(Piece.LocalCenter);
        const FVector SafeImpulseDirection =
            WorldImpulseDirection.GetSafeNormal();
        const FVector RadialDirection =
            (WorldPieceCenter - WorldImpactPoint).GetSafeNormal();
        FRandomStream Stream(HashCombineFast(RandomSeed, PieceId));
        FVector LaunchDirection =
            SafeImpulseDirection * 0.72f +
            RadialDirection * 0.48f +
            Stream.VRand() * 0.16f;
        if (LaunchDirection.IsNearlyZero())
        {
            LaunchDirection = SourceTransform.GetRotation()
                .GetForwardVector();
        }
        const float PieceSpeed = LaunchSpeedCentimeters *
            Stream.FRandRange(0.75f, 1.25f);
        Piece.LinearVelocity = LaunchDirection.GetSafeNormal() * PieceSpeed;
        Piece.AngularVelocityDegrees = FVector(
            Stream.FRandRange(-420.0f, 420.0f),
            Stream.FRandRange(-420.0f, 420.0f),
            Stream.FRandRange(-420.0f, 420.0f));
        Piece.MassKg = FMath::Max(
            static_cast<float>(
                PieceGeometry.SignedVolumeCubicCentimeters *
                SourceScaleVolume *
                Material.DensityKilogramsPerCubicMeter /
                1000000.0),
            0.05f);
        OutState.Pieces.Add(MoveTemp(Piece));
    }

    OutState.SourceGeometryHash =
        BuildSourceFractureAggregateHash(MoveTemp(ComponentHashes));
    OutState.bCommitted = true;
    if (!ValidateRedFactionSourceFractureState(OutState, OutError))
    {
        OutState = FRedFactionSourceFractureState();
        return false;
    }
    OutError.Reset();
    return true;
}

URedFactionAssetDestructionPipelineSettings::
URedFactionAssetDestructionPipelineSettings()
{
    DefaultAssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::Original;
}

FName URedFactionAssetDestructionPipelineSettings::GetCategoryName() const
{
    return TEXT("Game");
}

void URedFactionAssetDestructionPipelineSubsystem::Initialize(
    FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (const URedFactionAssetDestructionPipelineSettings* Settings =
            GetDefault<URedFactionAssetDestructionPipelineSettings>())
    {
        AssetDestructionPipeline = ResolveRedFactionAssetDestructionPipeline(
            Settings->DefaultAssetDestructionPipeline);
    }

    FString CommandLinePipeline;
    if (FParse::Value(
            FCommandLine::Get(),
            TEXT("RFAssetPipeline="),
            CommandLinePipeline))
    {
        CommandLinePipeline.TrimStartAndEndInline();
        if (CommandLinePipeline.Equals(
                TEXT("Original"),
                ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(
                TEXT("OriginalAssets"),
                ESearchCase::IgnoreCase))
        {
            AssetDestructionPipeline =
                ERedFactionAssetDestructionPipeline::Original;
        }
        else if (CommandLinePipeline.Equals(
                     TEXT("UnrealGeo"),
                     ESearchCase::IgnoreCase) ||
                 CommandLinePipeline.Equals(
                     TEXT("UnrealGeoAssets"),
                     ESearchCase::IgnoreCase))
        {
            AssetDestructionPipeline =
                ERedFactionAssetDestructionPipeline::UnrealGeo;
        }
        else
        {
            UE_LOG(
                LogRedFactionAssetDestruction,
                Warning,
                TEXT("Ignoring unknown -RFAssetPipeline value '%s'; expected Original or UnrealGeo."),
                *CommandLinePipeline);
        }
    }
    UE_LOG(
        LogRedFactionAssetDestruction,
        Log,
        TEXT("Initialized Red Faction asset destruction pipeline: %s."),
        *DescribeAssetDestructionPipeline(AssetDestructionPipeline));
}

void URedFactionAssetDestructionPipelineSubsystem::SetAssetDestructionPipeline(
    const ERedFactionAssetDestructionPipeline NewPipeline)
{
    const ERedFactionAssetDestructionPipeline ResolvedPipeline =
        ResolveRedFactionAssetDestructionPipeline(NewPipeline);
    if (AssetDestructionPipeline == ResolvedPipeline)
    {
        return;
    }
    AssetDestructionPipeline = ResolvedPipeline;
    UE_LOG(
        LogRedFactionAssetDestruction,
        Log,
        TEXT("Selected Red Faction asset destruction pipeline: %s."),
        *DescribeAssetDestructionPipeline(AssetDestructionPipeline));
    AssetDestructionPipelineChanged.Broadcast(AssetDestructionPipeline);
}

ERedFactionAssetDestructionPipeline
URedFactionAssetDestructionPipelineSubsystem::ResolveAssetDestructionPipeline(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject
        ? WorldContextObject->GetWorld()
        : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (const URedFactionAssetDestructionPipelineSubsystem* Subsystem =
            GameInstance
            ? GameInstance->GetSubsystem<
                URedFactionAssetDestructionPipelineSubsystem>()
            : nullptr)
    {
        return Subsystem->GetAssetDestructionPipeline();
    }
    if (const URedFactionAssetDestructionPipelineSettings* Settings =
            GetDefault<URedFactionAssetDestructionPipelineSettings>())
    {
        return ResolveRedFactionAssetDestructionPipeline(
            Settings->DefaultAssetDestructionPipeline);
    }
    return ERedFactionAssetDestructionPipeline::Original;
}

FString URedFactionAssetDestructionPipelineSubsystem::
DescribeAssetDestructionPipeline(
    const ERedFactionAssetDestructionPipeline Pipeline)
{
    return ResolveRedFactionAssetDestructionPipeline(Pipeline) ==
            ERedFactionAssetDestructionPipeline::UnrealGeo
        ? TEXT("UnrealGeo Assets")
        : TEXT("Original Assets");
}

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
    void AppendSourceFractureTestQuad(
        FRedFactionMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal)
    {
        const int32 BaseVertex = Section.Positions.Num();
        Section.Positions.Append({A, B, C, D});
        Section.Indices.Append({
            BaseVertex,
            BaseVertex + 1,
            BaseVertex + 2,
            BaseVertex,
            BaseVertex + 2,
            BaseVertex + 3});
        Section.Normals.Append({Normal, Normal, Normal, Normal});
        Section.UV0.Append({
            FVector2D(0.0, 0.0),
            FVector2D(1.0, 0.0),
            FVector2D(1.0, 1.0),
            FVector2D(0.0, 1.0)});
        Section.VertexColors.Append({
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White});
    }

    FRedFactionMeshSection BuildSourceFractureTestCube()
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("mtl_crate.tga");
        const FVector Minimum(-50.0, -50.0, -50.0);
        const FVector Maximum(50.0, 50.0, 50.0);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector::ForwardVector);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            -FVector::ForwardVector);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector::RightVector);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            -FVector::RightVector);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector::UpVector);
        AppendSourceFractureTestQuad(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            -FVector::UpVector);
        return Section;
    }

    void AppendSubdividedSourceFractureTestFace(
        FRedFactionMeshSection& Section,
        const FVector& Origin,
        const FVector& U,
        const FVector& V,
        const FVector& Normal,
        const int32 GridSize)
    {
        for (int32 VIndex = 0; VIndex < GridSize; ++VIndex)
        {
            for (int32 UIndex = 0; UIndex < GridSize; ++UIndex)
            {
                const double U0 =
                    static_cast<double>(UIndex) / GridSize;
                const double U1 =
                    static_cast<double>(UIndex + 1) / GridSize;
                const double V0 =
                    static_cast<double>(VIndex) / GridSize;
                const double V1 =
                    static_cast<double>(VIndex + 1) / GridSize;
                AppendSourceFractureTestQuad(
                    Section,
                    Origin + U * U0 + V * V0,
                    Origin + U * U1 + V * V0,
                    Origin + U * U1 + V * V1,
                    Origin + U * U0 + V * V1,
                    Normal);
            }
        }
    }

    FRedFactionMeshSection BuildSubdividedSourceFractureTestCube(
        const int32 GridSize)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("mtl_crate.tga");
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(50.0, -50.0, -50.0),
            FVector(0.0, 100.0, 0.0),
            FVector(0.0, 0.0, 100.0),
            FVector::ForwardVector,
            GridSize);
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(-50.0, -50.0, -50.0),
            FVector(0.0, 0.0, 100.0),
            FVector(0.0, 100.0, 0.0),
            -FVector::ForwardVector,
            GridSize);
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(-50.0, 50.0, -50.0),
            FVector(0.0, 0.0, 100.0),
            FVector(100.0, 0.0, 0.0),
            FVector::RightVector,
            GridSize);
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(-50.0, -50.0, -50.0),
            FVector(100.0, 0.0, 0.0),
            FVector(0.0, 0.0, 100.0),
            -FVector::RightVector,
            GridSize);
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(-50.0, -50.0, 50.0),
            FVector(100.0, 0.0, 0.0),
            FVector(0.0, 100.0, 0.0),
            FVector::UpVector,
            GridSize);
        AppendSubdividedSourceFractureTestFace(
            Section,
            FVector(-50.0, -50.0, -50.0),
            FVector(0.0, 100.0, 0.0),
            FVector(100.0, 0.0, 0.0),
            -FVector::UpVector,
            GridSize);
        return Section;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAssetDestructionPipelineProfileTest,
    "UnrealRed.UnrealGeo.Assets.PipelineProfiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAssetDestructionPipelineProfileTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    const FRedFactionAssetDestructionPipelineProfile Original =
        FRedFactionAssetDestructionPipelineProfile::ForPipeline(
            ERedFactionAssetDestructionPipeline::Original);
    const FRedFactionAssetDestructionPipelineProfile UnrealGeo =
        FRedFactionAssetDestructionPipelineProfile::ForPipeline(
            ERedFactionAssetDestructionPipeline::UnrealGeo);
    TestTrue(
        TEXT("Original Assets retains decoded corpse/debris replacement"),
        Original.bUseDecodedReplacementModels);
    TestFalse(
        TEXT("Original Assets does not claim source fracture"),
        Original.bFractureLiveSourceMesh);
    TestFalse(
        TEXT("UnrealGeo Assets forbids decoded replacement models"),
        UnrealGeo.bUseDecodedReplacementModels);
    TestTrue(
        TEXT("UnrealGeo Assets fractures only the live source mesh"),
        UnrealGeo.bFractureLiveSourceMesh);
    TestTrue(
        TEXT("UnrealGeo Assets requires source hash authentication"),
        UnrealGeo.bRequireSourceGeometryHash);
    TestTrue(
        TEXT("UnrealGeo Assets fails intact for unsupported sources"),
        UnrealGeo.bFailIntactOnUnsupportedSource);
    TestEqual(
        TEXT("Invalid serialized asset modes fail closed to Original Assets"),
        ResolveRedFactionAssetDestructionPipeline(
            static_cast<ERedFactionAssetDestructionPipeline>(255)),
        ERedFactionAssetDestructionPipeline::Original);
    TestEqual(
        TEXT("Original Assets has the exact Dev Menu label"),
        URedFactionAssetDestructionPipelineSubsystem::
            DescribeAssetDestructionPipeline(
                ERedFactionAssetDestructionPipeline::Original),
        FString(TEXT("Original Assets")));
    return TestEqual(
        TEXT("UnrealGeo Assets has the exact Dev Menu label"),
        URedFactionAssetDestructionPipelineSubsystem::
            DescribeAssetDestructionPipeline(
                ERedFactionAssetDestructionPipeline::UnrealGeo),
        FString(TEXT("UnrealGeo Assets")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSourceFractureConservationTest,
    "UnrealRed.UnrealGeo.Assets.SourceConservation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSourceFractureConservationTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    const FRedFactionMeshSection Cube = BuildSourceFractureTestCube();
    FRedFactionSourceFractureState State;
    FString Error;
    if (!TestTrue(
            *FString::Printf(
                TEXT("A closed convex source cube prepares without replacement geometry: %s"),
                *Error),
            BuildRedFactionSourceFractureState(
                {Cube},
                FTransform::Identity,
                FVector(50.0, 0.0, 0.0),
                FVector::ForwardVector,
                800.0f,
                TEXT("rck_default.tga"),
                ERedFactionMaterialId::Metal,
                1,
                73,
                State,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestTrue(
        TEXT("The source-derived fracture state validates independently"),
        ValidateRedFactionSourceFractureState(State, Error));
    TestEqual(
        TEXT("Each source triangle owns one conservative tetrahedral piece"),
        State.Pieces.Num(),
        Cube.Indices.Num() / 3);
    TestEqual(
        TEXT("The source triangle count is immutable fracture identity"),
        State.SourceTriangleCount,
        Cube.Indices.Num() / 3);
    TestTrue(
        TEXT("The source geometry hash is stable and positive"),
        State.SourceGeometryHash > 0);
    TestEqual(
        TEXT("The cube source volume is conserved exactly"),
        State.SourceVolumeCubicCentimeters,
        1000000.0);
    for (const FRedFactionSourceFracturePieceState& Piece : State.Pieces)
    {
        TestEqual(
            TEXT("Each source-derived piece has one exterior and one crack section"),
            Piece.MeshSections.Num(),
            2);
        TestEqual(
            TEXT("Each source-derived piece has exactly four tetrahedron faces"),
            (Piece.MeshSections[0].Indices.Num() +
                Piece.MeshSections[1].Indices.Num()) /
                3,
            4);
        TestEqual(
            TEXT("Exterior faces retain their RF source texture"),
            Piece.MeshSections[0].TextureName,
            FString(TEXT("mtl_crate.tga")));
        TestEqual(
            TEXT("Only crack faces receive the explicit interior texture"),
            Piece.MeshSections[1].TextureName,
            FString(TEXT("rck_default.tga")));
    }

    FRedFactionSourceFractureState RepeatedState;
    TestTrue(
        TEXT("Repeated source preparation succeeds"),
        BuildRedFactionSourceFractureState(
            {Cube},
            FTransform::Identity,
            FVector(50.0, 0.0, 0.0),
            FVector::ForwardVector,
            800.0f,
            TEXT("rck_default.tga"),
            ERedFactionMaterialId::Metal,
            1,
            73,
            RepeatedState,
            Error));
    TestEqual(
        TEXT("Source preparation reproduces the source geometry hash"),
        RepeatedState.SourceGeometryHash,
        State.SourceGeometryHash);
    TestEqual(
        TEXT("Source preparation reproduces stable piece hashes"),
        RepeatedState.Pieces[0].GeometryHash,
        State.Pieces[0].GeometryHash);

    FRedFactionMeshSection SubCentimeterTranslatedCube = Cube;
    for (FVector& Position : SubCentimeterTranslatedCube.Positions)
    {
        Position += FVector(0.003, 0.004, -0.004);
    }
    FRedFactionSourceFractureState TranslatedState;
    TestTrue(
        TEXT("Sub-centimeter source coordinates retain one shared conservation lattice"),
        BuildRedFactionSourceFractureState(
            {SubCentimeterTranslatedCube},
            FTransform::Identity,
            FVector(50.0, 0.0, 0.0),
            FVector::ForwardVector,
            800.0f,
            TEXT("rck_default.tga"),
            ERedFactionMaterialId::Metal,
            2,
            74,
            TranslatedState,
            Error));
    TestTrue(
        TEXT("Sub-centimeter source fracture remains independently volume-valid"),
        ValidateRedFactionSourceFractureState(TranslatedState, Error));

    const FRedFactionMeshSection SubdividedCube =
        BuildSubdividedSourceFractureTestCube(4);
    FRedFactionSourceFractureState GroupedState;
    TestTrue(
        TEXT("A 192-triangle closed source reduces through connected exact grouping"),
        BuildRedFactionSourceFractureState(
            {SubdividedCube},
            FTransform::Identity,
            FVector(50.0, 0.0, 0.0),
            FVector::ForwardVector,
            800.0f,
            TEXT("rck_default.tga"),
            ERedFactionMaterialId::Metal,
            2,
            74,
            GroupedState,
            Error));
    TestEqual(
        TEXT("Connected grouping retains the immutable source triangle count"),
        GroupedState.SourceTriangleCount,
        192);
    TestEqual(
        TEXT("Connected grouping reaches the bounded piece count without dropping source triangles"),
        GroupedState.Pieces.Num(),
        RedFactionMaximumSourceFracturePieces);
    int32 GroupedExteriorTriangleCount = 0;
    for (const FRedFactionSourceFracturePieceState& Piece :
         GroupedState.Pieces)
    {
        for (const FUnrealGeoDebrisMeshSection& Section : Piece.MeshSections)
        {
            if (Section.TextureName.Equals(
                    TEXT("mtl_crate.tga"),
                    ESearchCase::CaseSensitive))
            {
                GroupedExteriorTriangleCount += Section.Indices.Num() / 3;
            }
        }
    }
    TestEqual(
        TEXT("Every subdivided source exterior triangle survives bounded grouping"),
        GroupedExteriorTriangleCount,
        192);
    TestTrue(
        TEXT("The grouped source remains independently volume-valid"),
        ValidateRedFactionSourceFractureState(GroupedState, Error));

    FRedFactionMeshSection OpenCube = Cube;
    OpenCube.Indices.SetNum(OpenCube.Indices.Num() - 3);
    FRedFactionSourceFractureState RejectedState;
    TestFalse(
        TEXT("An open source fails intact instead of generating a hull, sphere, or replacement"),
        BuildRedFactionSourceFractureState(
            {OpenCube},
            FTransform::Identity,
            FVector::ZeroVector,
            FVector::ForwardVector,
            800.0f,
            TEXT("rck_default.tga"),
            ERedFactionMaterialId::Metal,
            1,
            73,
            RejectedState,
            Error));
    return TestFalse(
        TEXT("Rejected source state never becomes committed"),
        RejectedState.bCommitted);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRetailSourceFractureFixtureTest,
    "UnrealRed.UnrealGeo.Assets.RetailFixtureConservation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRetailSourceFractureFixtureTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedRetailSourceFractureWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;

        ~FScopedRetailSourceFractureWorld()
        {
            if (GameInstance)
            {
                GameInstance->Shutdown();
            }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;

    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("UnrealGeoRetailAssets_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(
            TEXT("The retail source-fracture fixture has a game world"),
            Fixture.World))
    {
        return false;
    }
    URedFactionInstallSubsystem* InstallSubsystem =
        Fixture.GameInstance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(
            TEXT("The retail source-fracture fixture has an install subsystem"),
            InstallSubsystem))
    {
        return false;
    }

    FString Error;
    const FString InstallRoot =
        FPaths::Combine(FPaths::ProjectDir(), TEXT("Red Faction"));
    if (!TestTrue(
            *FString::Printf(
                TEXT("The checked retail install root is usable: %s"),
                *Error),
            InstallSubsystem->SetRuntimeInstallRootOverride(
                InstallRoot,
                Error)))
    {
        AddError(Error);
        return false;
    }

    struct FRetailSourceFixture
    {
        FString Name;
        bool bExpectedSupported = true;
    };
    const TArray<FRetailSourceFixture> RetailFixtures = {
        {TEXT("plastic_crate01.v3m"), true},
        {TEXT("cafechair1.v3m"), true},
        {TEXT("MineLight01.v3m"), true},
        {TEXT("balllight01.v3m"), false}};
    for (int32 FixtureIndex = 0;
         FixtureIndex < RetailFixtures.Num();
         ++FixtureIndex)
    {
        const FRetailSourceFixture& RetailFixture =
            RetailFixtures[FixtureIndex];
        const FString& FixtureName = RetailFixture.Name;
        FRedFactionMeshAsset MeshAsset;
        Error.Reset();
        if (!TestTrue(
                *FString::Printf(
                    TEXT("Retail fixture %s decodes: %s"),
                    *FixtureName,
                    *Error),
                URedFactionImportLibrary::LoadVirtualMesh(
                    Fixture.World,
                    FixtureName,
                    MeshAsset,
                    Error)))
        {
            AddError(Error);
            continue;
        }

        TArray<FRedFactionMeshSection> Sections;
        ExtractRedFactionSourceFractureSections(
            MeshAsset,
            0,
            Sections);
        FRedFactionSourceFractureState State;
        Error.Reset();
        const bool bBuiltState = BuildRedFactionSourceFractureState(
            Sections,
            FTransform::Identity,
            FVector::ZeroVector,
            FVector::ForwardVector,
            800.0f,
            TEXT("rck_default.tga"),
            FixtureName.Contains(TEXT("light"), ESearchCase::IgnoreCase)
                ? ERedFactionMaterialId::Glass
                : ERedFactionMaterialId::Metal,
            FixtureIndex + 1,
            1700 + FixtureIndex,
            State,
            Error);
        if (!RetailFixture.bExpectedSupported)
        {
            TestFalse(
                *FString::Printf(
                    TEXT("Non-manifold retail fixture %s fails intact"),
                    *FixtureName),
                bBuiltState);
            TestTrue(
                *FString::Printf(
                    TEXT("Non-manifold retail fixture %s reports its welded-edge reason"),
                    *FixtureName),
                Error.Contains(TEXT("open or non-manifold")));
            TestFalse(
                *FString::Printf(
                    TEXT("Rejected retail fixture %s never commits a partial state"),
                    *FixtureName),
                State.bCommitted);
            continue;
        }
        if (!TestTrue(
                *FString::Printf(
                    TEXT("Retail fixture %s prepares source-only pieces: %s"),
                    *FixtureName,
                    *Error),
                bBuiltState))
        {
            AddError(FString::Printf(
                TEXT("%s: %s"),
                *FixtureName,
                *Error));
            continue;
        }
        TestTrue(
            *FString::Printf(
                TEXT("Retail fixture %s retains a bounded piece count"),
                *FixtureName),
            State.Pieces.Num() <=
                RedFactionMaximumSourceFracturePieces);
        TestTrue(
            *FString::Printf(
                TEXT("Retail fixture %s retains exact source identity"),
                *FixtureName),
            State.SourceGeometryHash > 0 &&
                State.SourceTriangleCount > 0 &&
                State.bCommitted);
    }
    return !HasAnyErrors();
}
#endif
