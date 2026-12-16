#include "RedFactionUnrealGeoTopology.h"

namespace
{
    constexpr double TopologyPositionScale =
        RedFactionUnrealGeoTopologyPositionScale;
    constexpr uint64 FnvOffsetBasis = 14695981039346656037ull;
    constexpr uint64 FnvPrime = 1099511628211ull;

    struct FQuantizedTopologyPosition
    {
        int64 X = 0;
        int64 Y = 0;
        int64 Z = 0;

        bool operator==(const FQuantizedTopologyPosition& Other) const
        {
            return X == Other.X && Y == Other.Y && Z == Other.Z;
        }

        friend uint32 GetTypeHash(const FQuantizedTopologyPosition& Position)
        {
            return HashCombineFast(
                HashCombineFast(::GetTypeHash(Position.X), ::GetTypeHash(Position.Y)),
                ::GetTypeHash(Position.Z));
        }
    };

    struct FTopologyEdgeKey
    {
        int32 MinimumVertexIndex = INDEX_NONE;
        int32 MaximumVertexIndex = INDEX_NONE;

        bool operator==(const FTopologyEdgeKey& Other) const
        {
            return MinimumVertexIndex == Other.MinimumVertexIndex &&
                MaximumVertexIndex == Other.MaximumVertexIndex;
        }

        friend uint32 GetTypeHash(const FTopologyEdgeKey& Edge)
        {
            return HashCombineFast(
                ::GetTypeHash(Edge.MinimumVertexIndex),
                ::GetTypeHash(Edge.MaximumVertexIndex));
        }
    };

    struct FTopologySectionLineageKey
    {
        int32 SourceSectionIndex = INDEX_NONE;
        ERedFactionSurfaceProvenance Provenance = ERedFactionSurfaceProvenance::OriginalWorld;
        EUnrealGeoDestructionPipeline Pipeline = EUnrealGeoDestructionPipeline::Unspecified;
        int32 SourceOperationSequence = INDEX_NONE;

        bool operator==(const FTopologySectionLineageKey& Other) const
        {
            return SourceSectionIndex == Other.SourceSectionIndex &&
                Provenance == Other.Provenance &&
                Pipeline == Other.Pipeline &&
                SourceOperationSequence == Other.SourceOperationSequence;
        }

        friend uint32 GetTypeHash(const FTopologySectionLineageKey& Lineage)
        {
            return HashCombineFast(
                HashCombineFast(
                    ::GetTypeHash(Lineage.SourceSectionIndex),
                    ::GetTypeHash(static_cast<uint8>(Lineage.Provenance))),
                HashCombineFast(
                    ::GetTypeHash(static_cast<uint8>(Lineage.Pipeline)),
                    ::GetTypeHash(Lineage.SourceOperationSequence)));
        }
    };

    struct FPendingTopologyPolygon
    {
        int32 SourceSectionIndex = INDEX_NONE;
        int32 SourceTriangleIndex = INDEX_NONE;
        int32 SourceFaceIndex = INDEX_NONE;
        int32 SourceRoomIndex = INDEX_NONE;
        int32 SourceRoomId = INDEX_NONE;
        int32 PortalValue = 0;
        int32 RfFaceFlags = 0;
        ERedFactionSurfaceProvenance Provenance = ERedFactionSurfaceProvenance::OriginalWorld;
        EUnrealGeoDestructionPipeline Pipeline = EUnrealGeoDestructionPipeline::Unspecified;
        int32 SourceOperationSequence = INDEX_NONE;
        FVector Normal = FVector::ZeroVector;
        FString TextureName;
        TArray<int32> SectionVertexIndices;
        bool bRecoveredSourceLoop = false;
    };

    bool IsFiniteTopologyVector(const FVector& Value)
    {
        return FMath::IsFinite(Value.X) &&
            FMath::IsFinite(Value.Y) &&
            FMath::IsFinite(Value.Z);
    }

    FQuantizedTopologyPosition QuantizeTopologyPosition(const FVector& Position)
    {
        return {
            FMath::RoundToInt64(Position.X * TopologyPositionScale),
            FMath::RoundToInt64(Position.Y * TopologyPositionScale),
            FMath::RoundToInt64(Position.Z * TopologyPositionScale)
        };
    }

    FVector DequantizeTopologyPosition(const FQuantizedTopologyPosition& Position)
    {
        return FVector(
            static_cast<double>(Position.X) / TopologyPositionScale,
            static_cast<double>(Position.Y) / TopologyPositionScale,
            static_cast<double>(Position.Z) / TopologyPositionScale);
    }

    FVector ComputeSnappedTopologyPolygonNormal(
        const TArray<FQuantizedTopologyPosition>& QuantizedPositions)
    {
        FVector AreaVector = FVector::ZeroVector;
        if (QuantizedPositions.Num() < 3)
        {
            return AreaVector;
        }

        const FVector Origin = DequantizeTopologyPosition(QuantizedPositions[0]);
        for (int32 VertexIndex = 1; VertexIndex + 1 < QuantizedPositions.Num(); ++VertexIndex)
        {
            AreaVector += FVector::CrossProduct(
                DequantizeTopologyPosition(QuantizedPositions[VertexIndex]) - Origin,
                DequantizeTopologyPosition(QuantizedPositions[VertexIndex + 1]) - Origin);
        }
        return AreaVector.GetSafeNormal();
    }

    struct FProjectedTopologyPosition
    {
        int64 U = 0;
        int64 V = 0;
    };

    struct FTopologyUInt128Magnitude
    {
        uint64 High = 0;
        uint64 Low = 0;
    };

    uint64 TopologyUnsignedMagnitude(const int64 Value)
    {
        return Value >= 0
            ? static_cast<uint64>(Value)
            : static_cast<uint64>(-(Value + 1)) + 1;
    }

    FTopologyUInt128Magnitude MultiplyTopologyUInt64(const uint64 A, const uint64 B)
    {
        const uint64 ALow = static_cast<uint32>(A);
        const uint64 AHigh = A >> 32u;
        const uint64 BLow = static_cast<uint32>(B);
        const uint64 BHigh = B >> 32u;
        const uint64 LowProduct = ALow * BLow;
        const uint64 CrossProduct0 = AHigh * BLow;
        const uint64 CrossProduct1 = ALow * BHigh;
        const uint64 Middle =
            (LowProduct >> 32u) +
            static_cast<uint32>(CrossProduct0) +
            static_cast<uint32>(CrossProduct1);

        FTopologyUInt128Magnitude Result;
        Result.Low =
            (LowProduct & 0xffffffffull) |
            (static_cast<uint64>(static_cast<uint32>(Middle)) << 32u);
        Result.High =
            (AHigh * BHigh) +
            (CrossProduct0 >> 32u) +
            (CrossProduct1 >> 32u) +
            (Middle >> 32u);
        return Result;
    }

    int32 CompareTopologyUInt128Magnitude(
        const FTopologyUInt128Magnitude& A,
        const FTopologyUInt128Magnitude& B)
    {
        if (A.High != B.High)
        {
            return A.High < B.High ? -1 : 1;
        }
        if (A.Low != B.Low)
        {
            return A.Low < B.Low ? -1 : 1;
        }
        return 0;
    }

    int32 GetProjectedTopologyOrientationSign(
        const FProjectedTopologyPosition& A,
        const FProjectedTopologyPosition& B,
        const FProjectedTopologyPosition& C)
    {
        const int64 DeltaABU = B.U - A.U;
        const int64 DeltaABV = B.V - A.V;
        const int64 DeltaACU = C.U - A.U;
        const int64 DeltaACV = C.V - A.V;
        const FTopologyUInt128Magnitude Product0 = MultiplyTopologyUInt64(
            TopologyUnsignedMagnitude(DeltaABU),
            TopologyUnsignedMagnitude(DeltaACV));
        const FTopologyUInt128Magnitude Product1 = MultiplyTopologyUInt64(
            TopologyUnsignedMagnitude(DeltaABV),
            TopologyUnsignedMagnitude(DeltaACU));
        const bool bProduct0Negative =
            Product0.High != 0 || Product0.Low != 0
                ? (DeltaABU < 0) != (DeltaACV < 0)
                : false;
        const bool bProduct1Negative =
            Product1.High != 0 || Product1.Low != 0
                ? (DeltaABV < 0) != (DeltaACU < 0)
                : false;

        if (bProduct0Negative != bProduct1Negative)
        {
            return bProduct0Negative ? -1 : 1;
        }

        const int32 MagnitudeComparison = CompareTopologyUInt128Magnitude(Product0, Product1);
        return bProduct0Negative ? -MagnitudeComparison : MagnitudeComparison;
    }

    bool IsProjectedTopologyPositionOnSegment(
        const FProjectedTopologyPosition& SegmentStart,
        const FProjectedTopologyPosition& SegmentEnd,
        const FProjectedTopologyPosition& Position)
    {
        return Position.U >= FMath::Min(SegmentStart.U, SegmentEnd.U) &&
            Position.U <= FMath::Max(SegmentStart.U, SegmentEnd.U) &&
            Position.V >= FMath::Min(SegmentStart.V, SegmentEnd.V) &&
            Position.V <= FMath::Max(SegmentStart.V, SegmentEnd.V);
    }

    bool DoProjectedTopologySegmentsIntersect(
        const FProjectedTopologyPosition& A,
        const FProjectedTopologyPosition& B,
        const FProjectedTopologyPosition& C,
        const FProjectedTopologyPosition& D)
    {
        const int32 OrientationABC = GetProjectedTopologyOrientationSign(A, B, C);
        const int32 OrientationABD = GetProjectedTopologyOrientationSign(A, B, D);
        const int32 OrientationCDA = GetProjectedTopologyOrientationSign(C, D, A);
        const int32 OrientationCDB = GetProjectedTopologyOrientationSign(C, D, B);
        if (OrientationABC == 0 && IsProjectedTopologyPositionOnSegment(A, B, C))
        {
            return true;
        }
        if (OrientationABD == 0 && IsProjectedTopologyPositionOnSegment(A, B, D))
        {
            return true;
        }
        if (OrientationCDA == 0 && IsProjectedTopologyPositionOnSegment(C, D, A))
        {
            return true;
        }
        if (OrientationCDB == 0 && IsProjectedTopologyPositionOnSegment(C, D, B))
        {
            return true;
        }
        const bool bABStraddlesCD =
            (OrientationABC < 0 && OrientationABD > 0) ||
            (OrientationABC > 0 && OrientationABD < 0);
        const bool bCDStraddlesAB =
            (OrientationCDA < 0 && OrientationCDB > 0) ||
            (OrientationCDA > 0 && OrientationCDB < 0);
        return bABStraddlesCD && bCDStraddlesAB;
    }

    bool DoesSnappedTopologyPolygonSelfIntersect(
        const TArray<FQuantizedTopologyPosition>& QuantizedPositions,
        const FVector& GeometryNormal)
    {
        if (QuantizedPositions.Num() < 4)
        {
            return false;
        }

        const double AbsNormalX = FMath::Abs(GeometryNormal.X);
        const double AbsNormalY = FMath::Abs(GeometryNormal.Y);
        const double AbsNormalZ = FMath::Abs(GeometryNormal.Z);
        const int32 DroppedAxis = AbsNormalX >= AbsNormalY && AbsNormalX >= AbsNormalZ
            ? 0
            : (AbsNormalY >= AbsNormalZ ? 1 : 2);
        TArray<FProjectedTopologyPosition> ProjectedPositions;
        ProjectedPositions.Reserve(QuantizedPositions.Num());
        for (const FQuantizedTopologyPosition& Position : QuantizedPositions)
        {
            FProjectedTopologyPosition& ProjectedPosition = ProjectedPositions.AddDefaulted_GetRef();
            if (DroppedAxis == 0)
            {
                ProjectedPosition = {Position.Y, Position.Z};
            }
            else if (DroppedAxis == 1)
            {
                ProjectedPosition = {Position.X, Position.Z};
            }
            else
            {
                ProjectedPosition = {Position.X, Position.Y};
            }
        }

        for (int32 EdgeIndexA = 0; EdgeIndexA < ProjectedPositions.Num(); ++EdgeIndexA)
        {
            const int32 EdgeEndIndexA = (EdgeIndexA + 1) % ProjectedPositions.Num();
            for (int32 EdgeIndexB = EdgeIndexA + 1; EdgeIndexB < ProjectedPositions.Num(); ++EdgeIndexB)
            {
                const int32 EdgeEndIndexB = (EdgeIndexB + 1) % ProjectedPositions.Num();
                if (EdgeEndIndexA == EdgeIndexB || EdgeEndIndexB == EdgeIndexA)
                {
                    continue;
                }
                if (DoProjectedTopologySegmentsIntersect(
                        ProjectedPositions[EdgeIndexA],
                        ProjectedPositions[EdgeEndIndexA],
                        ProjectedPositions[EdgeIndexB],
                        ProjectedPositions[EdgeEndIndexB]))
                {
                    return true;
                }
            }
        }
        return false;
    }

    enum class ETopologyPolygonSnapStatus : uint8
    {
        Valid,
        Unrepresentable,
        InvalidInput
    };

    ETopologyPolygonSnapStatus CanonicalizeTopologyPolygonAfterSnap(
        const FRedFactionMeshSection& Section,
        const TArray<int32>& SectionVertexIndices,
        TArray<FQuantizedTopologyPosition>& OutQuantizedPositions,
        FVector& OutGeometryNormal,
        FString& OutError)
    {
        OutQuantizedPositions.Reset();
        OutQuantizedPositions.Reserve(SectionVertexIndices.Num());
        OutGeometryNormal = FVector::ZeroVector;

        for (const int32 SectionVertexIndex : SectionVertexIndices)
        {
            if (!Section.Positions.IsValidIndex(SectionVertexIndex) ||
                !IsFiniteTopologyVector(Section.Positions[SectionVertexIndex]))
            {
                OutError = TEXT("UnrealGeo topology encountered an invalid or non-finite polygon vertex.");
                return ETopologyPolygonSnapStatus::InvalidInput;
            }
            const FVector& Position = Section.Positions[SectionVertexIndex];
            if (Position.GetAbsMax() > 9.0e15)
            {
                OutError = TEXT("UnrealGeo topology vertex exceeds the deterministic quantization range.");
                return ETopologyPolygonSnapStatus::InvalidInput;
            }

            const FQuantizedTopologyPosition QuantizedPosition = QuantizeTopologyPosition(Position);
            // RF source-face recovery can retain a very short boundary edge whose endpoints
            // deterministically weld to the same topology position. Remove that zero-length
            // edge before deciding whether the snapped loop is representable.
            if (OutQuantizedPositions.Num() == 0 ||
                !(OutQuantizedPositions.Last() == QuantizedPosition))
            {
                OutQuantizedPositions.Add(QuantizedPosition);
            }
        }
        if (OutQuantizedPositions.Num() > 1 &&
            OutQuantizedPositions[0] == OutQuantizedPositions.Last())
        {
            OutQuantizedPositions.Pop(EAllowShrinking::No);
        }
        if (OutQuantizedPositions.Num() < 3)
        {
            OutError = TEXT("UnrealGeo topology polygon has fewer than three snapped vertices.");
            return ETopologyPolygonSnapStatus::Unrepresentable;
        }

        TSet<FQuantizedTopologyPosition> UniquePolygonPositions;
        for (const FQuantizedTopologyPosition& QuantizedPosition : OutQuantizedPositions)
        {
            if (UniquePolygonPositions.Contains(QuantizedPosition))
            {
                OutError = TEXT("UnrealGeo topology polygon repeats a snapped vertex non-consecutively.");
                return ETopologyPolygonSnapStatus::Unrepresentable;
            }
            UniquePolygonPositions.Add(QuantizedPosition);
        }

        OutGeometryNormal = ComputeSnappedTopologyPolygonNormal(OutQuantizedPositions);
        if (OutGeometryNormal.IsNearlyZero())
        {
            OutError = TEXT("UnrealGeo topology polygon has zero snapped area.");
            return ETopologyPolygonSnapStatus::Unrepresentable;
        }
        if (DoesSnappedTopologyPolygonSelfIntersect(
                OutQuantizedPositions,
                OutGeometryNormal))
        {
            OutError = TEXT("UnrealGeo topology polygon self-intersects after snap projection.");
            return ETopologyPolygonSnapStatus::Unrepresentable;
        }

        OutError.Reset();
        return ETopologyPolygonSnapStatus::Valid;
    }

    void HashTopologyUInt64(uint64& Hash, const uint64 Value)
    {
        for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
        {
            Hash ^= (Value >> (ByteIndex * 8)) & 0xffull;
            Hash *= FnvPrime;
        }
    }

    void HashTopologyInt32(uint64& Hash, const int32 Value)
    {
        HashTopologyUInt64(Hash, static_cast<uint32>(Value));
    }

    void HashTopologyString(uint64& Hash, const FString& Value)
    {
        HashTopologyInt32(Hash, Value.Len());
        for (const TCHAR Character : Value)
        {
            HashTopologyUInt64(Hash, static_cast<uint32>(Character));
        }
    }

    int64 FinalizeTopologyHash(const uint64 Hash)
    {
        const int64 PositiveHash = static_cast<int64>(Hash & static_cast<uint64>(MAX_int64));
        return PositiveHash == 0 ? 1 : PositiveHash;
    }

    FTopologyEdgeKey MakeTopologyEdgeKey(const int32 VertexIndexA, const int32 VertexIndexB)
    {
        return {
            FMath::Min(VertexIndexA, VertexIndexB),
            FMath::Max(VertexIndexA, VertexIndexB)
        };
    }

    FTopologySectionLineageKey MakeTopologySectionLineageKey(
        const FUnrealGeoTopologyPolygon& Polygon)
    {
        return {
            Polygon.SourceSectionIndex,
            Polygon.Provenance,
            Polygon.Pipeline,
            Polygon.SourceOperationSequence
        };
    }

    FVector ComputeTopologyPolygonNormal(
        const FRedFactionMeshSection& Section,
        const TArray<int32>& VertexIndices)
    {
        FVector AreaVector = FVector::ZeroVector;
        if (VertexIndices.Num() < 3)
        {
            return AreaVector;
        }
        for (int32 VertexIndex = 1; VertexIndex + 1 < VertexIndices.Num(); ++VertexIndex)
        {
            AreaVector += FVector::CrossProduct(
                Section.Positions[VertexIndices[VertexIndex]] - Section.Positions[VertexIndices[0]],
                Section.Positions[VertexIndices[VertexIndex + 1]] - Section.Positions[VertexIndices[0]]);
        }
        return AreaVector.GetSafeNormal();
    }

    bool BuildSourceFaceBoundaryLoop(
        const FRedFactionMeshSection& Section,
        const TArray<int32>& SourceTriangleIndices,
        const FVector& SourceNormal,
        TArray<int32>& OutVertexIndices)
    {
        OutVertexIndices.Reset();
        TArray<FIntPoint> DirectedEdges;
        TMap<FTopologyEdgeKey, int32> EdgeUseCounts;
        for (const int32 TriangleIndex : SourceTriangleIndices)
        {
            const int32 BaseIndex = TriangleIndex * 3;
            if (!Section.Indices.IsValidIndex(BaseIndex + 2))
            {
                return false;
            }
            const int32 TriangleVertices[3] = {
                Section.Indices[BaseIndex + 0],
                Section.Indices[BaseIndex + 1],
                Section.Indices[BaseIndex + 2]
            };
            if (!Section.Positions.IsValidIndex(TriangleVertices[0]) ||
                !Section.Positions.IsValidIndex(TriangleVertices[1]) ||
                !Section.Positions.IsValidIndex(TriangleVertices[2]))
            {
                return false;
            }
            for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
            {
                const FIntPoint Edge(
                    TriangleVertices[EdgeIndex],
                    TriangleVertices[(EdgeIndex + 1) % 3]);
                DirectedEdges.Add(Edge);
                EdgeUseCounts.FindOrAdd(MakeTopologyEdgeKey(Edge.X, Edge.Y)) += 1;
            }
        }

        TMap<int32, TArray<int32>> BoundaryNeighbors;
        int32 BoundaryEdgeCount = 0;
        for (const FIntPoint& Edge : DirectedEdges)
        {
            const int32* EdgeUseCount = EdgeUseCounts.Find(MakeTopologyEdgeKey(Edge.X, Edge.Y));
            if (!EdgeUseCount || *EdgeUseCount > 2)
            {
                return false;
            }
            if (*EdgeUseCount == 1)
            {
                BoundaryNeighbors.FindOrAdd(Edge.X).AddUnique(Edge.Y);
                BoundaryNeighbors.FindOrAdd(Edge.Y).AddUnique(Edge.X);
                ++BoundaryEdgeCount;
            }
        }
        if (BoundaryEdgeCount < 3)
        {
            return false;
        }
        for (const TPair<int32, TArray<int32>>& Entry : BoundaryNeighbors)
        {
            if (Entry.Value.Num() != 2)
            {
                return false;
            }
        }

        TArray<int32> BoundaryVertices;
        BoundaryNeighbors.GenerateKeyArray(BoundaryVertices);
        BoundaryVertices.Sort();
        const int32 StartVertex = BoundaryVertices[0];
        int32 PreviousVertex = INDEX_NONE;
        int32 CurrentVertex = StartVertex;
        TSet<int32> VisitedVertices;
        for (int32 EdgeIndex = 0; EdgeIndex < BoundaryEdgeCount; ++EdgeIndex)
        {
            if (VisitedVertices.Contains(CurrentVertex))
            {
                return false;
            }
            VisitedVertices.Add(CurrentVertex);
            OutVertexIndices.Add(CurrentVertex);

            const TArray<int32>& Neighbors = BoundaryNeighbors.FindChecked(CurrentVertex);
            int32 NextVertex = Neighbors[0];
            if (PreviousVertex == INDEX_NONE)
            {
                NextVertex = FMath::Min(Neighbors[0], Neighbors[1]);
            }
            else if (NextVertex == PreviousVertex)
            {
                NextVertex = Neighbors[1];
            }
            PreviousVertex = CurrentVertex;
            CurrentVertex = NextVertex;
        }
        if (CurrentVertex != StartVertex || VisitedVertices.Num() != BoundaryEdgeCount)
        {
            OutVertexIndices.Reset();
            return false;
        }

        const FVector BoundaryNormal = ComputeTopologyPolygonNormal(Section, OutVertexIndices);
        if (!SourceNormal.IsNearlyZero() && FVector::DotProduct(BoundaryNormal, SourceNormal) < 0.0f)
        {
            TArray<int32> ReversedVertexIndices;
            ReversedVertexIndices.Reserve(OutVertexIndices.Num());
            ReversedVertexIndices.Add(OutVertexIndices[0]);
            for (int32 VertexIndex = OutVertexIndices.Num() - 1; VertexIndex > 0; --VertexIndex)
            {
                ReversedVertexIndices.Add(OutVertexIndices[VertexIndex]);
            }
            OutVertexIndices = MoveTemp(ReversedVertexIndices);
        }
        return !ComputeTopologyPolygonNormal(Section, OutVertexIndices).IsNearlyZero();
    }

    FPendingTopologyPolygon BuildTrianglePolygon(
        const FRedFactionMeshSection& Section,
        const int32 SectionIndex,
        const int32 TriangleIndex)
    {
        FPendingTopologyPolygon Polygon;
        Polygon.SourceSectionIndex = SectionIndex;
        Polygon.SourceTriangleIndex = TriangleIndex;
        Polygon.SourceRoomIndex = Section.SourceRoomIndex;
        Polygon.SourceRoomId = Section.SourceRoomId;
        Polygon.TextureName = Section.TextureName;
        const int32 TriangleCount = Section.Indices.Num() / 3;
        Polygon.SourceFaceIndex = Section.TriangleSourceFaceIndices.Num() == TriangleCount
            ? Section.TriangleSourceFaceIndices[TriangleIndex]
            : INDEX_NONE;
        Polygon.PortalValue = Section.TrianglePortalValues.Num() == TriangleCount
            ? Section.TrianglePortalValues[TriangleIndex]
            : 0;
        Polygon.RfFaceFlags = Section.TriangleSourceFaceFlags.Num() == TriangleCount
            ? Section.TriangleSourceFaceFlags[TriangleIndex]
            : 0;
        Polygon.Provenance = Section.TriangleProvenance.Num() == TriangleCount
            ? Section.TriangleProvenance[TriangleIndex]
            : (Section.bUnrealGeoInteriorSurface
                ? ERedFactionSurfaceProvenance::GeneratedCutter
                : ERedFactionSurfaceProvenance::OriginalWorld);
        Polygon.Pipeline = Section.TriangleUnrealGeoPipelines.Num() == TriangleCount
            ? Section.TriangleUnrealGeoPipelines[TriangleIndex]
            : EUnrealGeoDestructionPipeline::Unspecified;
        Polygon.SourceOperationSequence =
            Section.TriangleUnrealGeoOperationSequences.Num() == TriangleCount
                ? Section.TriangleUnrealGeoOperationSequences[TriangleIndex]
                : INDEX_NONE;
        const int32 BaseIndex = TriangleIndex * 3;
        Polygon.SectionVertexIndices = {
            Section.Indices[BaseIndex + 0],
            Section.Indices[BaseIndex + 1],
            Section.Indices[BaseIndex + 2]
        };
        Polygon.Normal = Section.TriangleSourceNormals.Num() == TriangleCount
            ? Section.TriangleSourceNormals[TriangleIndex]
            : ComputeTopologyPolygonNormal(Section, Polygon.SectionVertexIndices);
        // Original RF room triangles may use Unreal's opposite render winding
        // while retaining the authoritative RF solid-side normal.  A damaged
        // source face can fragment into triangle fallbacks, so canonicalize
        // only the topology loop here.  The render section indices remain
        // untouched and front-facing, while cutter seams continue to twin in
        // RF solid orientation. Generated cutter winding remains fail-closed.
        if (Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld &&
            !Polygon.Normal.IsNearlyZero())
        {
            const FVector RenderWindingNormal =
                ComputeTopologyPolygonNormal(
                    Section,
                    Polygon.SectionVertexIndices);
            if (!RenderWindingNormal.IsNearlyZero() &&
                FVector::DotProduct(
                    RenderWindingNormal,
                    Polygon.Normal.GetSafeNormal()) < 0.0f)
            {
                Swap(
                    Polygon.SectionVertexIndices[1],
                    Polygon.SectionVertexIndices[2]);
            }
        }
        return Polygon;
    }

    void GatherPendingTopologyPolygons(
        const TArray<FRedFactionMeshSection>& Sections,
        TArray<FPendingTopologyPolygon>& OutPolygons)
    {
        OutPolygons.Reset();
        for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
        {
            const FRedFactionMeshSection& Section = Sections[SectionIndex];
            const int32 TriangleCount = Section.Indices.Num() / 3;
            const bool bHasFaceMetadata =
                Section.TriangleSourceFaceIndices.Num() == TriangleCount &&
                Section.TriangleProvenance.Num() == TriangleCount;
            TMap<int32, TArray<int32>> SourceFaceTriangles;
            if (bHasFaceMetadata)
            {
                for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
                {
                    const int32 SourceFaceIndex = Section.TriangleSourceFaceIndices[TriangleIndex];
                    if (SourceFaceIndex != INDEX_NONE &&
                        Section.TriangleProvenance[TriangleIndex] == ERedFactionSurfaceProvenance::OriginalWorld)
                    {
                        SourceFaceTriangles.FindOrAdd(SourceFaceIndex).Add(TriangleIndex);
                    }
                }
            }

            TBitArray<> ProcessedTriangles(false, TriangleCount);
            for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
            {
                if (ProcessedTriangles[TriangleIndex])
                {
                    continue;
                }
                FPendingTopologyPolygon TrianglePolygon = BuildTrianglePolygon(
                    Section,
                    SectionIndex,
                    TriangleIndex);
                const TArray<int32>* FaceTriangles = SourceFaceTriangles.Find(TrianglePolygon.SourceFaceIndex);
                if (FaceTriangles && FaceTriangles->Num() > 1 && (*FaceTriangles)[0] == TriangleIndex)
                {
                    TArray<int32> BoundaryLoop;
                    if (BuildSourceFaceBoundaryLoop(
                            Section,
                            *FaceTriangles,
                            TrianglePolygon.Normal,
                            BoundaryLoop))
                    {
                        TArray<FQuantizedTopologyPosition> CanonicalBoundaryPositions;
                        FVector CanonicalBoundaryNormal = FVector::ZeroVector;
                        FString CanonicalBoundaryError;
                        const ETopologyPolygonSnapStatus BoundarySnapStatus =
                            CanonicalizeTopologyPolygonAfterSnap(
                                Section,
                                BoundaryLoop,
                                CanonicalBoundaryPositions,
                                CanonicalBoundaryNormal,
                                CanonicalBoundaryError);
                        // A source loop that becomes non-simple or zero-area after welding is
                        // not a usable polygon. Retain the original source triangles instead;
                        // the builder will canonicalize each one and omit only triangles with
                        // no representable snapped area.
                        if (BoundarySnapStatus == ETopologyPolygonSnapStatus::Valid)
                        {
                            TrianglePolygon.SectionVertexIndices = MoveTemp(BoundaryLoop);
                            TrianglePolygon.SourceTriangleIndex = (*FaceTriangles)[0];
                            TrianglePolygon.bRecoveredSourceLoop = true;
                            for (const int32 SourceTriangleIndex : *FaceTriangles)
                            {
                                ProcessedTriangles[SourceTriangleIndex] = true;
                            }
                            OutPolygons.Add(MoveTemp(TrianglePolygon));
                            continue;
                        }
                    }
                }
                OutPolygons.Add(MoveTemp(TrianglePolygon));
            }
        }
    }

    uint64 BuildStablePolygonId(
        const FPendingTopologyPolygon& PendingPolygon,
        const TArray<FQuantizedTopologyPosition>& QuantizedPositions)
    {
        uint64 Hash = FnvOffsetBasis;
        HashTopologyInt32(Hash, PendingPolygon.SourceFaceIndex);
        HashTopologyInt32(Hash, PendingPolygon.SourceRoomIndex);
        HashTopologyInt32(Hash, PendingPolygon.SourceRoomId);
        HashTopologyInt32(Hash, PendingPolygon.PortalValue);
        HashTopologyInt32(Hash, PendingPolygon.RfFaceFlags);
        HashTopologyInt32(Hash, static_cast<int32>(PendingPolygon.Provenance));
        HashTopologyInt32(Hash, static_cast<int32>(PendingPolygon.Pipeline));
        HashTopologyInt32(Hash, PendingPolygon.SourceOperationSequence);
        HashTopologyInt32(Hash, PendingPolygon.bRecoveredSourceLoop ? 1 : 0);
        HashTopologyString(Hash, PendingPolygon.TextureName);
        for (const FQuantizedTopologyPosition& Position : QuantizedPositions)
        {
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.X));
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.Y));
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.Z));
        }
        return Hash == 0 ? 1 : Hash;
    }

    int64 ComputeTopologyContentHash(const FUnrealGeoTopologySnapshot& Snapshot)
    {
        uint64 Hash = FnvOffsetBasis;
        HashTopologyInt32(Hash, Snapshot.SchemaVersion);
        HashTopologyInt32(Hash, Snapshot.Vertices.Num());
        HashTopologyInt32(Hash, Snapshot.HalfEdges.Num());
        HashTopologyInt32(Hash, Snapshot.Polygons.Num());
        HashTopologyInt32(Hash, Snapshot.Chunks.Num());
        for (const FUnrealGeoTopologyVertex& Vertex : Snapshot.Vertices)
        {
            const FQuantizedTopologyPosition Position = QuantizeTopologyPosition(Vertex.Position);
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.X));
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.Y));
            HashTopologyUInt64(Hash, static_cast<uint64>(Position.Z));
            HashTopologyInt32(Hash, Vertex.FirstOutgoingHalfEdgeIndex);
        }
        for (const FUnrealGeoTopologyHalfEdge& HalfEdge : Snapshot.HalfEdges)
        {
            HashTopologyInt32(Hash, HalfEdge.OriginVertexIndex);
            HashTopologyInt32(Hash, HalfEdge.NextHalfEdgeIndex);
            HashTopologyInt32(Hash, HalfEdge.TwinHalfEdgeIndex);
            HashTopologyInt32(Hash, HalfEdge.PolygonIndex);
        }
        for (const FUnrealGeoTopologyPolygon& Polygon : Snapshot.Polygons)
        {
            HashTopologyUInt64(Hash, Polygon.StableId);
            HashTopologyInt32(Hash, Polygon.FirstHalfEdgeIndex);
            HashTopologyInt32(Hash, Polygon.HalfEdgeCount);
            HashTopologyInt32(Hash, Polygon.SourceFaceIndex);
            HashTopologyInt32(Hash, Polygon.SourceRoomIndex);
            HashTopologyInt32(Hash, Polygon.SourceRoomId);
            HashTopologyInt32(Hash, Polygon.PortalValue);
            HashTopologyInt32(Hash, Polygon.RfFaceFlags);
            uint32 RfPlaneNormalYBits = 0;
            FMemory::Memcpy(&RfPlaneNormalYBits, &Polygon.RfPlaneNormalY, sizeof(RfPlaneNormalYBits));
            HashTopologyInt32(Hash, static_cast<int32>(RfPlaneNormalYBits));
            HashTopologyInt32(Hash, static_cast<int32>(Polygon.Provenance));
            HashTopologyInt32(Hash, static_cast<int32>(Polygon.Pipeline));
            HashTopologyInt32(Hash, Polygon.SourceOperationSequence);
            HashTopologyUInt64(Hash, static_cast<uint64>(FMath::RoundToInt64(Polygon.Normal.X * 1000000.0)));
            HashTopologyUInt64(Hash, static_cast<uint64>(FMath::RoundToInt64(Polygon.Normal.Y * 1000000.0)));
            HashTopologyUInt64(Hash, static_cast<uint64>(FMath::RoundToInt64(Polygon.Normal.Z * 1000000.0)));
            HashTopologyInt32(Hash, Polygon.OwnerCell.X);
            HashTopologyInt32(Hash, Polygon.OwnerCell.Y);
            HashTopologyInt32(Hash, Polygon.OwnerCell.Z);
            HashTopologyInt32(Hash, Polygon.bRecoveredSourceLoop ? 1 : 0);
            HashTopologyString(Hash, Polygon.TextureName);
        }
        for (const FUnrealGeoTopologyChunk& Chunk : Snapshot.Chunks)
        {
            HashTopologyInt32(Hash, Chunk.Cell.X);
            HashTopologyInt32(Hash, Chunk.Cell.Y);
            HashTopologyInt32(Hash, Chunk.Cell.Z);
            HashTopologyInt32(Hash, Chunk.OwnedPolygonIndices.Num());
            for (const int32 PolygonIndex : Chunk.OwnedPolygonIndices)
            {
                HashTopologyInt32(Hash, PolygonIndex);
            }
            HashTopologyInt32(Hash, Chunk.GhostPolygonIndices.Num());
            for (const int32 PolygonIndex : Chunk.GhostPolygonIndices)
            {
                HashTopologyInt32(Hash, PolygonIndex);
            }
            HashTopologyInt32(Hash, Chunk.NeighborChunkIndices.Num());
            for (const int32 ChunkIndex : Chunk.NeighborChunkIndices)
            {
                HashTopologyInt32(Hash, ChunkIndex);
            }
        }
        HashTopologyInt32(Hash, Snapshot.RecoveredSourcePolygonCount);
        HashTopologyInt32(Hash, Snapshot.SourceTriangleFallbackPolygonCount);
        HashTopologyInt32(Hash, Snapshot.GeneratedPolygonCount);
        HashTopologyInt32(Hash, Snapshot.BoundaryEdgeCount);
        HashTopologyInt32(Hash, Snapshot.NonManifoldEdgeCount);
        HashTopologyInt32(Hash, Snapshot.OrientationConflictEdgeCount);
        return FinalizeTopologyHash(Hash);
    }

    bool AreTopologyPolygonsEquivalent(
        const FUnrealGeoTopologyPolygon& A,
        const FUnrealGeoTopologyPolygon& B)
    {
        // StableId is built from the pre-conformance snapped physical loop.
        // Half-edge subdivision may add collinear seam vertices without
        // changing that loop's geometry or authored metadata.
        return A.StableId == B.StableId &&
            A.SourceFaceIndex == B.SourceFaceIndex &&
            A.SourceRoomIndex == B.SourceRoomIndex &&
            A.SourceRoomId == B.SourceRoomId &&
            A.PortalValue == B.PortalValue &&
            A.RfFaceFlags == B.RfFaceFlags &&
            A.Provenance == B.Provenance &&
            A.Pipeline == B.Pipeline &&
            A.SourceOperationSequence == B.SourceOperationSequence &&
            A.Normal.Equals(B.Normal, 1.0e-6) &&
            FMemory::Memcmp(&A.RfPlaneNormalY, &B.RfPlaneNormalY, sizeof(A.RfPlaneNormalY)) == 0 &&
            A.OwnerCell == B.OwnerCell &&
            A.TextureName == B.TextureName &&
            A.bRecoveredSourceLoop == B.bRecoveredSourceLoop;
    }

    void AddTopologyDirtyCells(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const int32 PolygonIndex,
        TSet<FIntVector>& OutDirtyCells)
    {
        if (!Snapshot.Polygons.IsValidIndex(PolygonIndex))
        {
            return;
        }
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        if (!Snapshot.Chunks.IsValidIndex(Polygon.OwnerChunkIndex))
        {
            return;
        }
        const FUnrealGeoTopologyChunk& OwnerChunk = Snapshot.Chunks[Polygon.OwnerChunkIndex];
        OutDirtyCells.Add(OwnerChunk.Cell);
        for (const int32 NeighborChunkIndex : OwnerChunk.NeighborChunkIndices)
        {
            if (Snapshot.Chunks.IsValidIndex(NeighborChunkIndex))
            {
                OutDirtyCells.Add(Snapshot.Chunks[NeighborChunkIndex].Cell);
            }
        }
    }

    struct FTopologyBoundaryHalfEdge
    {
        int32 HalfEdgeIndex = INDEX_NONE;
        int32 OriginVertexIndex = INDEX_NONE;
        int32 DestinationVertexIndex = INDEX_NONE;
        FVector Origin = FVector::ZeroVector;
        FVector Destination = FVector::ZeroVector;
        FVector Direction = FVector::ZeroVector;
        double Length = 0.0;
    };

    // Independent endpoint rounding can displace a snapped point from the line
    // through two other snapped points by at most approximately sqrt(3) grid
    // units. Keep this below two grid units so distinct 0.02 cm seams are not
    // normalized together.
    constexpr double TopologyEdgeConformanceTolerance = 1.75 / TopologyPositionScale;
    constexpr double GeneratedTopologyEdgeConformanceTolerance =
        5.0 / TopologyPositionScale;
    constexpr double TopologyMinimumSplitDistance =
        TopologyEdgeConformanceTolerance;

    double ResolveTopologyEdgeConformanceTolerance(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const FTopologyBoundaryHalfEdge& A,
        const FTopologyBoundaryHalfEdge& B)
    {
        const auto IsGeneratedEdge = [&Snapshot](
            const FTopologyBoundaryHalfEdge& Edge)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(Edge.HalfEdgeIndex))
            {
                return false;
            }
            const int32 PolygonIndex =
                Snapshot.HalfEdges[Edge.HalfEdgeIndex].PolygonIndex;
            return Snapshot.Polygons.IsValidIndex(PolygonIndex) &&
                Snapshot.Polygons[PolygonIndex].Provenance ==
                    ERedFactionSurfaceProvenance::GeneratedCutter;
        };
        return IsGeneratedEdge(A) || IsGeneratedEdge(B)
            ? GeneratedTopologyEdgeConformanceTolerance
            : TopologyEdgeConformanceTolerance;
    }

    bool IsStrictlyInsideTopologySegment(
        const FVector& Point,
        const FTopologyBoundaryHalfEdge& Edge,
        double& OutDistanceAlongEdge,
        const double ConformanceTolerance =
            TopologyEdgeConformanceTolerance)
    {
        OutDistanceAlongEdge = FVector::DotProduct(
            Point - Edge.Origin,
            Edge.Direction);
        if (OutDistanceAlongEdge <= TopologyMinimumSplitDistance ||
            OutDistanceAlongEdge >=
                Edge.Length - TopologyMinimumSplitDistance)
        {
            return false;
        }
        const FVector ClosestPoint = Edge.Origin +
            Edge.Direction * OutDistanceAlongEdge;
        return FVector::DistSquared(Point, ClosestPoint) <=
            FMath::Square(ConformanceTolerance);
    }

    bool DoOppositeTopologyBoundaryEdgesOverlapCollinearly(
        const FTopologyBoundaryHalfEdge& A,
        const FTopologyBoundaryHalfEdge& B,
        const double ConformanceTolerance =
            TopologyEdgeConformanceTolerance)
    {
        // Generated Boolean faces need a wider lateral tolerance for independent
        // snap drift, but that tolerance must not also erase short valid seam
        // intervals. Keep length admission tied to the topology grid instead.
        if (A.Length <= TopologyMinimumSplitDistance * 2.0 ||
            B.Length <= TopologyMinimumSplitDistance * 2.0 ||
            FVector::DotProduct(A.Direction, B.Direction) > -0.99)
        {
            return false;
        }

        const double BOriginProjection = FVector::DotProduct(
            B.Origin - A.Origin,
            A.Direction);
        const double BDestinationProjection = FVector::DotProduct(
            B.Destination - A.Origin,
            A.Direction);
        const double OverlapMinimum = FMath::Max(
            0.0,
            FMath::Min(BOriginProjection, BDestinationProjection));
        const double OverlapMaximum = FMath::Min(
            A.Length,
            FMath::Max(BOriginProjection, BDestinationProjection));
        if (OverlapMaximum - OverlapMinimum <= TopologyMinimumSplitDistance)
        {
            return false;
        }

        // Compare only the shared interval. Requiring a long segment's remote
        // endpoint to lie on a short segment's snapped line rejects the inverse
        // T-junction when a one-grid-unit breakpoint slightly changes the short
        // segment's slope.
        const double ProjectionDenominator =
            BDestinationProjection - BOriginProjection;
        if (FMath::Abs(ProjectionDenominator) <= UE_DOUBLE_SMALL_NUMBER)
        {
            return false;
        }
        const auto DistanceBetweenLinesAtAProjection = [
            &A,
            &B,
            BOriginProjection,
            ProjectionDenominator](const double Projection)
        {
            const double BAlpha = FMath::Clamp(
                (Projection - BOriginProjection) / ProjectionDenominator,
                0.0,
                1.0);
            const FVector PointOnA = A.Origin + A.Direction * Projection;
            const FVector PointOnB = FMath::Lerp(B.Origin, B.Destination, BAlpha);
            return FVector::Distance(PointOnA, PointOnB);
        };
        return DistanceBetweenLinesAtAProjection(OverlapMinimum) <=
                ConformanceTolerance &&
            DistanceBetweenLinesAtAProjection(OverlapMaximum) <=
                ConformanceTolerance;
    }

    bool ConformTopologyBoundarySegmentation(
        FUnrealGeoTopologySnapshot& Snapshot,
        TMap<FTopologyEdgeKey, TArray<int32>>& HalfEdgesByUndirectedEdge,
        FString& OutError)
    {
        TArray<FTopologyBoundaryHalfEdge> BoundaryEdges;
        BoundaryEdges.Reserve(Snapshot.HalfEdges.Num());
        for (int32 HalfEdgeIndex = 0;
             HalfEdgeIndex < Snapshot.HalfEdges.Num();
             ++HalfEdgeIndex)
        {
            const FUnrealGeoTopologyHalfEdge& HalfEdge =
                Snapshot.HalfEdges[HalfEdgeIndex];
            if (!Snapshot.HalfEdges.IsValidIndex(HalfEdge.NextHalfEdgeIndex) ||
                !Snapshot.Vertices.IsValidIndex(HalfEdge.OriginVertexIndex) ||
                !Snapshot.Polygons.IsValidIndex(HalfEdge.PolygonIndex))
            {
                OutError = TEXT("UnrealGeo topology cannot conform an invalid preliminary half-edge.");
                return false;
            }
            const int32 DestinationVertexIndex =
                Snapshot.HalfEdges[HalfEdge.NextHalfEdgeIndex].OriginVertexIndex;
            if (!Snapshot.Vertices.IsValidIndex(DestinationVertexIndex))
            {
                OutError = TEXT("UnrealGeo topology cannot conform a preliminary half-edge with an invalid destination.");
                return false;
            }
            const TArray<int32>* IncidentHalfEdges = HalfEdgesByUndirectedEdge.Find(
                MakeTopologyEdgeKey(
                    HalfEdge.OriginVertexIndex,
                    DestinationVertexIndex));
            if (!IncidentHalfEdges || IncidentHalfEdges->Num() != 1)
            {
                continue;
            }

            FTopologyBoundaryHalfEdge& BoundaryEdge =
                BoundaryEdges.AddDefaulted_GetRef();
            BoundaryEdge.HalfEdgeIndex = HalfEdgeIndex;
            BoundaryEdge.OriginVertexIndex = HalfEdge.OriginVertexIndex;
            BoundaryEdge.DestinationVertexIndex = DestinationVertexIndex;
            BoundaryEdge.Origin =
                Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position;
            BoundaryEdge.Destination =
                Snapshot.Vertices[DestinationVertexIndex].Position;
            BoundaryEdge.Direction = BoundaryEdge.Destination - BoundaryEdge.Origin;
            BoundaryEdge.Length = BoundaryEdge.Direction.Length();
            if (BoundaryEdge.Length > UE_DOUBLE_SMALL_NUMBER)
            {
                BoundaryEdge.Direction /= BoundaryEdge.Length;
            }
        }

        if (BoundaryEdges.IsEmpty())
        {
            return true;
        }

        // Repeated RF Boolean cuts can compute the same source-face/cutter
        // intersection from opposite polygon fans. Quantization may place one
        // endpoint in neighboring 0.01 cm cells even though the complete
        // reversed edges agree within the existing conformance tolerance.
        // Reconcile only complete opposite-edge matches; nearby unrelated
        // boundaries and genuine 0.02 cm seams remain distinct.
        TArray<int32> CanonicalVertexIndices;
        CanonicalVertexIndices.SetNumUninitialized(Snapshot.Vertices.Num());
        for (int32 VertexIndex = 0;
             VertexIndex < CanonicalVertexIndices.Num();
             ++VertexIndex)
        {
            CanonicalVertexIndices[VertexIndex] = VertexIndex;
        }
        const auto ResolveCanonicalVertex = [&CanonicalVertexIndices](int32 VertexIndex)
        {
            while (CanonicalVertexIndices.IsValidIndex(VertexIndex) &&
                   CanonicalVertexIndices[VertexIndex] != VertexIndex)
            {
                VertexIndex = CanonicalVertexIndices[VertexIndex];
            }
            return VertexIndex;
        };
        const auto IsPreferredCanonicalVertex = [&Snapshot](
            const int32 CandidateVertexIndex,
            const int32 ExistingVertexIndex)
        {
            const FVector& Candidate =
                Snapshot.Vertices[CandidateVertexIndex].Position;
            const FVector& Existing =
                Snapshot.Vertices[ExistingVertexIndex].Position;
            if (Candidate.X != Existing.X)
            {
                return Candidate.X < Existing.X;
            }
            if (Candidate.Y != Existing.Y)
            {
                return Candidate.Y < Existing.Y;
            }
            if (Candidate.Z != Existing.Z)
            {
                return Candidate.Z < Existing.Z;
            }
            return CandidateVertexIndex < ExistingVertexIndex;
        };
        const auto MergeCanonicalVertices = [
            &CanonicalVertexIndices,
            &ResolveCanonicalVertex,
            &IsPreferredCanonicalVertex](const int32 VertexA, const int32 VertexB)
        {
            const int32 RootA = ResolveCanonicalVertex(VertexA);
            const int32 RootB = ResolveCanonicalVertex(VertexB);
            if (RootA == RootB)
            {
                return false;
            }
            if (IsPreferredCanonicalVertex(RootA, RootB))
            {
                CanonicalVertexIndices[RootB] = RootA;
            }
            else
            {
                CanonicalVertexIndices[RootA] = RootB;
            }
            return true;
        };
        const auto WouldCollapsePolygonEdge = [
            &Snapshot,
            &ResolveCanonicalVertex](const int32 VertexA, const int32 VertexB)
        {
            const int32 RootA = ResolveCanonicalVertex(VertexA);
            const int32 RootB = ResolveCanonicalVertex(VertexB);
            if (RootA == RootB)
            {
                return false;
            }
            return Snapshot.HalfEdges.ContainsByPredicate(
                [&Snapshot,
                 &ResolveCanonicalVertex,
                 RootA,
                 RootB](const FUnrealGeoTopologyHalfEdge& HalfEdge)
                {
                    if (!Snapshot.HalfEdges.IsValidIndex(
                            HalfEdge.NextHalfEdgeIndex))
                    {
                        return false;
                    }
                    const int32 OriginRoot = ResolveCanonicalVertex(
                        HalfEdge.OriginVertexIndex);
                    const int32 DestinationRoot = ResolveCanonicalVertex(
                        Snapshot.HalfEdges[
                            HalfEdge.NextHalfEdgeIndex].OriginVertexIndex);
                    return (OriginRoot == RootA && DestinationRoot == RootB) ||
                        (OriginRoot == RootB && DestinationRoot == RootA);
                });
        };

        bool bReconciledEndpoint = false;
        for (int32 BoundaryEdgeIndex = 0;
             BoundaryEdgeIndex < BoundaryEdges.Num();
             ++BoundaryEdgeIndex)
        {
            const FTopologyBoundaryHalfEdge& BoundaryEdge =
                BoundaryEdges[BoundaryEdgeIndex];
            for (int32 CandidateEdgeIndex = BoundaryEdgeIndex + 1;
                 CandidateEdgeIndex < BoundaryEdges.Num();
                 ++CandidateEdgeIndex)
            {
                const FTopologyBoundaryHalfEdge& CandidateEdge =
                    BoundaryEdges[CandidateEdgeIndex];
                const double ConformanceTolerance =
                    ResolveTopologyEdgeConformanceTolerance(
                        Snapshot,
                        BoundaryEdge,
                        CandidateEdge);
                const double EndpointToleranceSquared =
                    FMath::Square(ConformanceTolerance);
                if (FVector::DotProduct(
                        BoundaryEdge.Direction,
                        CandidateEdge.Direction) > -0.99)
                {
                    continue;
                }

                if (FVector::DistSquared(
                        BoundaryEdge.Origin,
                        CandidateEdge.Destination) <=
                        EndpointToleranceSquared &&
                    !WouldCollapsePolygonEdge(
                        BoundaryEdge.OriginVertexIndex,
                        CandidateEdge.DestinationVertexIndex))
                {
                    bReconciledEndpoint |= MergeCanonicalVertices(
                        BoundaryEdge.OriginVertexIndex,
                        CandidateEdge.DestinationVertexIndex);
                }
                if (FVector::DistSquared(
                        BoundaryEdge.Destination,
                        CandidateEdge.Origin) <=
                        EndpointToleranceSquared &&
                    !WouldCollapsePolygonEdge(
                        BoundaryEdge.DestinationVertexIndex,
                        CandidateEdge.OriginVertexIndex))
                {
                    bReconciledEndpoint |= MergeCanonicalVertices(
                        BoundaryEdge.DestinationVertexIndex,
                        CandidateEdge.OriginVertexIndex);
                }
            }
        }

        if (bReconciledEndpoint)
        {
            for (int32 PolygonIndex = 0;
                 PolygonIndex < Snapshot.Polygons.Num();
                 ++PolygonIndex)
            {
                const FUnrealGeoTopologyPolygon& Polygon =
                    Snapshot.Polygons[PolygonIndex];
                TArray<FQuantizedTopologyPosition> CandidatePositions;
                TSet<FQuantizedTopologyPosition> UniqueCandidatePositions;
                CandidatePositions.Reserve(Polygon.HalfEdgeCount);
                UniqueCandidatePositions.Reserve(Polygon.HalfEdgeCount);
                int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
                bool bCandidateLoopValid = true;
                for (int32 EdgeOffset = 0;
                     EdgeOffset < Polygon.HalfEdgeCount;
                     ++EdgeOffset)
                {
                    if (!Snapshot.HalfEdges.IsValidIndex(HalfEdgeIndex))
                    {
                        bCandidateLoopValid = false;
                        break;
                    }
                    const int32 CandidateVertexIndex = ResolveCanonicalVertex(
                        Snapshot.HalfEdges[HalfEdgeIndex].OriginVertexIndex);
                    if (!Snapshot.Vertices.IsValidIndex(CandidateVertexIndex))
                    {
                        bCandidateLoopValid = false;
                        break;
                    }
                    const FQuantizedTopologyPosition CandidatePosition =
                        QuantizeTopologyPosition(
                            Snapshot.Vertices[CandidateVertexIndex].Position);
                    if (UniqueCandidatePositions.Contains(CandidatePosition))
                    {
                        bCandidateLoopValid = false;
                        break;
                    }
                    UniqueCandidatePositions.Add(CandidatePosition);
                    CandidatePositions.Add(CandidatePosition);
                    HalfEdgeIndex =
                        Snapshot.HalfEdges[HalfEdgeIndex].NextHalfEdgeIndex;
                }
                const FVector CandidateNormal = bCandidateLoopValid
                    ? ComputeSnappedTopologyPolygonNormal(CandidatePositions)
                    : FVector::ZeroVector;
                bCandidateLoopValid =
                    bCandidateLoopValid &&
                    CandidatePositions.Num() >= 3 &&
                    !CandidateNormal.IsNearlyZero() &&
                    (Polygon.Provenance !=
                            ERedFactionSurfaceProvenance::GeneratedCutter ||
                        FVector::DotProduct(
                            CandidateNormal,
                            Polygon.Normal.GetSafeNormal()) >
                            UE_DOUBLE_SMALL_NUMBER) &&
                    !DoesSnappedTopologyPolygonSelfIntersect(
                        CandidatePositions,
                        CandidateNormal);
                if (!bCandidateLoopValid)
                {
                    bReconciledEndpoint = false;
                    break;
                }
            }
        }

        if (bReconciledEndpoint)
        {
            for (FUnrealGeoTopologyVertex& Vertex : Snapshot.Vertices)
            {
                Vertex.FirstOutgoingHalfEdgeIndex = INDEX_NONE;
            }
            for (int32 HalfEdgeIndex = 0;
                 HalfEdgeIndex < Snapshot.HalfEdges.Num();
                 ++HalfEdgeIndex)
            {
                FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                HalfEdge.OriginVertexIndex = ResolveCanonicalVertex(
                    HalfEdge.OriginVertexIndex);
                if (!Snapshot.Vertices.IsValidIndex(
                        HalfEdge.OriginVertexIndex))
                {
                    OutError = TEXT("UnrealGeo topology endpoint reconciliation produced an invalid vertex.");
                    return false;
                }
                FUnrealGeoTopologyVertex& OriginVertex =
                    Snapshot.Vertices[HalfEdge.OriginVertexIndex];
                if (OriginVertex.FirstOutgoingHalfEdgeIndex == INDEX_NONE)
                {
                    OriginVertex.FirstOutgoingHalfEdgeIndex = HalfEdgeIndex;
                }
            }

            HalfEdgesByUndirectedEdge.Reset();
            for (int32 HalfEdgeIndex = 0;
                 HalfEdgeIndex < Snapshot.HalfEdges.Num();
                 ++HalfEdgeIndex)
            {
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                if (!Snapshot.HalfEdges.IsValidIndex(
                        HalfEdge.NextHalfEdgeIndex))
                {
                    OutError = TEXT("UnrealGeo topology endpoint reconciliation encountered a broken edge loop.");
                    return false;
                }
                const int32 DestinationVertexIndex = Snapshot.HalfEdges[
                    HalfEdge.NextHalfEdgeIndex].OriginVertexIndex;
                if (HalfEdge.OriginVertexIndex == DestinationVertexIndex)
                {
                    OutError = TEXT("UnrealGeo topology endpoint reconciliation collapsed a polygon edge.");
                    return false;
                }
                HalfEdgesByUndirectedEdge.FindOrAdd(
                    MakeTopologyEdgeKey(
                        HalfEdge.OriginVertexIndex,
                        DestinationVertexIndex)).Add(HalfEdgeIndex);
            }

            // Rebuild the boundary set after endpoint identities change, then
            // apply the existing long-edge/T-junction conformance pass.
            return ConformTopologyBoundarySegmentation(
                Snapshot,
                HalfEdgesByUndirectedEdge,
                OutError);
        }

        TMap<int32, TArray<int32>> SplitVertexIndicesByHalfEdge;
        const auto AddInteriorSplitVertex = [
            &SplitVertexIndicesByHalfEdge](
                const FTopologyBoundaryHalfEdge& Edge,
                const int32 VertexIndex,
                const FVector& Position,
                const double ConformanceTolerance)
        {
            double DistanceAlongEdge = 0.0;
            if (IsStrictlyInsideTopologySegment(
                    Position,
                    Edge,
                    DistanceAlongEdge,
                    ConformanceTolerance))
            {
                SplitVertexIndicesByHalfEdge.FindOrAdd(Edge.HalfEdgeIndex).AddUnique(
                    VertexIndex);
            }
        };

        for (int32 BoundaryEdgeIndex = 0;
             BoundaryEdgeIndex < BoundaryEdges.Num();
             ++BoundaryEdgeIndex)
        {
            const FTopologyBoundaryHalfEdge& BoundaryEdge =
                BoundaryEdges[BoundaryEdgeIndex];
            for (int32 CandidateEdgeIndex = BoundaryEdgeIndex + 1;
                 CandidateEdgeIndex < BoundaryEdges.Num();
                 ++CandidateEdgeIndex)
            {
                const FTopologyBoundaryHalfEdge& CandidateEdge =
                    BoundaryEdges[CandidateEdgeIndex];
                const double ConformanceTolerance =
                    ResolveTopologyEdgeConformanceTolerance(
                        Snapshot,
                        BoundaryEdge,
                        CandidateEdge);
                if (!DoOppositeTopologyBoundaryEdgesOverlapCollinearly(
                        BoundaryEdge,
                        CandidateEdge,
                        ConformanceTolerance))
                {
                    continue;
                }

                // Partition both sides canonically. RF triangle fans and cutter
                // clipping may independently produce either the long edge or a
                // segmented chain for the same physical boundary.
                AddInteriorSplitVertex(
                    BoundaryEdge,
                    CandidateEdge.OriginVertexIndex,
                    CandidateEdge.Origin,
                    ConformanceTolerance);
                AddInteriorSplitVertex(
                    BoundaryEdge,
                    CandidateEdge.DestinationVertexIndex,
                    CandidateEdge.Destination,
                    ConformanceTolerance);
                AddInteriorSplitVertex(
                    CandidateEdge,
                    BoundaryEdge.OriginVertexIndex,
                    BoundaryEdge.Origin,
                    ConformanceTolerance);
                AddInteriorSplitVertex(
                    CandidateEdge,
                    BoundaryEdge.DestinationVertexIndex,
                    BoundaryEdge.Destination,
                    ConformanceTolerance);
            }
        }

        if (SplitVertexIndicesByHalfEdge.IsEmpty())
        {
            return true;
        }

        TArray<FUnrealGeoTopologyHalfEdge> ConformedHalfEdges;
        ConformedHalfEdges.Reserve(
            Snapshot.HalfEdges.Num() + SplitVertexIndicesByHalfEdge.Num());
        for (FUnrealGeoTopologyVertex& Vertex : Snapshot.Vertices)
        {
            Vertex.FirstOutgoingHalfEdgeIndex = INDEX_NONE;
        }

        bool bAppliedAnySplit = false;
        for (int32 PolygonIndex = 0;
             PolygonIndex < Snapshot.Polygons.Num();
             ++PolygonIndex)
        {
            FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
            TArray<int32> OriginalHalfEdgeIndices;
            TArray<int32> OriginalVertexIndices;
            OriginalHalfEdgeIndices.Reserve(Polygon.HalfEdgeCount);
            OriginalVertexIndices.Reserve(Polygon.HalfEdgeCount);
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                if (!Snapshot.HalfEdges.IsValidIndex(HalfEdgeIndex))
                {
                    OutError = TEXT("UnrealGeo topology cannot conform a broken preliminary polygon loop.");
                    return false;
                }
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                if (HalfEdge.PolygonIndex != PolygonIndex ||
                    !Snapshot.Vertices.IsValidIndex(HalfEdge.OriginVertexIndex))
                {
                    OutError = TEXT("UnrealGeo topology cannot conform a preliminary polygon with invalid ownership.");
                    return false;
                }
                OriginalHalfEdgeIndices.Add(HalfEdgeIndex);
                OriginalVertexIndices.Add(HalfEdge.OriginVertexIndex);
                HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
            }

            TSet<int32> OriginalVertexSet;
            OriginalVertexSet.Reserve(OriginalVertexIndices.Num());
            for (const int32 OriginalVertexIndex : OriginalVertexIndices)
            {
                OriginalVertexSet.Add(OriginalVertexIndex);
            }
            TSet<int32> InsertedVertexIndices;
            TArray<int32> ConformedVertexIndices;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < OriginalHalfEdgeIndices.Num();
                 ++EdgeOffset)
            {
                const int32 OriginVertexIndex = OriginalVertexIndices[EdgeOffset];
                const int32 DestinationVertexIndex = OriginalVertexIndices[
                    (EdgeOffset + 1) % OriginalVertexIndices.Num()];
                ConformedVertexIndices.Add(OriginVertexIndex);
                TArray<int32>* SplitVertexIndices =
                    SplitVertexIndicesByHalfEdge.Find(
                        OriginalHalfEdgeIndices[EdgeOffset]);
                if (!SplitVertexIndices)
                {
                    continue;
                }
                const FVector Origin = Snapshot.Vertices[OriginVertexIndex].Position;
                const FVector EdgeVector =
                    Snapshot.Vertices[DestinationVertexIndex].Position - Origin;
                SplitVertexIndices->Sort([
                    &Snapshot,
                    &Origin,
                    &EdgeVector](const int32 A, const int32 B)
                {
                    const double ProjectionA = FVector::DotProduct(
                        Snapshot.Vertices[A].Position - Origin,
                        EdgeVector);
                    const double ProjectionB = FVector::DotProduct(
                        Snapshot.Vertices[B].Position - Origin,
                        EdgeVector);
                    if (!FMath::IsNearlyEqual(ProjectionA, ProjectionB, UE_DOUBLE_SMALL_NUMBER))
                    {
                        return ProjectionA < ProjectionB;
                    }
                    return A < B;
                });
                for (const int32 SplitVertexIndex : *SplitVertexIndices)
                {
                    if (!Snapshot.Vertices.IsValidIndex(SplitVertexIndex) ||
                        OriginalVertexSet.Contains(SplitVertexIndex) ||
                        InsertedVertexIndices.Contains(SplitVertexIndex))
                    {
                        continue;
                    }
                    ConformedVertexIndices.Add(SplitVertexIndex);
                    InsertedVertexIndices.Add(SplitVertexIndex);
                }
            }

            bool bUseConformedVertexIndices =
                ConformedVertexIndices.Num() >= 3;
            TArray<FQuantizedTopologyPosition> ConformedQuantizedPositions;
            TSet<FQuantizedTopologyPosition> UniqueConformedPositions;
            ConformedQuantizedPositions.Reserve(ConformedVertexIndices.Num());
            UniqueConformedPositions.Reserve(ConformedVertexIndices.Num());
            for (const int32 ConformedVertexIndex : ConformedVertexIndices)
            {
                const FQuantizedTopologyPosition QuantizedPosition =
                    QuantizeTopologyPosition(
                        Snapshot.Vertices[ConformedVertexIndex].Position);
                if (UniqueConformedPositions.Contains(QuantizedPosition))
                {
                    bUseConformedVertexIndices = false;
                    break;
                }
                UniqueConformedPositions.Add(QuantizedPosition);
                ConformedQuantizedPositions.Add(QuantizedPosition);
            }
            if (bUseConformedVertexIndices)
            {
                const FVector ConformedNormal =
                    ComputeSnappedTopologyPolygonNormal(
                        ConformedQuantizedPositions);
                bUseConformedVertexIndices =
                    !ConformedNormal.IsNearlyZero() &&
                    FVector::DotProduct(
                        ConformedNormal,
                        Polygon.Normal.GetSafeNormal()) >
                        UE_DOUBLE_SMALL_NUMBER &&
                    !DoesSnappedTopologyPolygonSelfIntersect(
                        ConformedQuantizedPositions,
                        ConformedNormal);
            }
            // A global candidate may be a nearby authored edge rather than the
            // same physical seam. Decline that polygon's complete split set
            // atomically; generated seam and retained-boundary gates will still
            // reject any required subdivision that remains unresolved.
            const TArray<int32>& FinalVertexIndices =
                bUseConformedVertexIndices
                    ? ConformedVertexIndices
                    : OriginalVertexIndices;
            bAppliedAnySplit |=
                FinalVertexIndices.Num() > OriginalVertexIndices.Num();
            Polygon.Bounds = FBox(EForceInit::ForceInit);
            for (const int32 FinalVertexIndex : FinalVertexIndices)
            {
                Polygon.Bounds += Snapshot.Vertices[FinalVertexIndex].Position;
            }
            Polygon.FirstHalfEdgeIndex = ConformedHalfEdges.Num();
            Polygon.HalfEdgeCount = FinalVertexIndices.Num();
            for (int32 EdgeOffset = 0;
                 EdgeOffset < FinalVertexIndices.Num();
                 ++EdgeOffset)
            {
                FUnrealGeoTopologyHalfEdge& HalfEdge =
                    ConformedHalfEdges.AddDefaulted_GetRef();
                HalfEdge.OriginVertexIndex = FinalVertexIndices[EdgeOffset];
                HalfEdge.NextHalfEdgeIndex = Polygon.FirstHalfEdgeIndex +
                    ((EdgeOffset + 1) % FinalVertexIndices.Num());
                HalfEdge.PolygonIndex = PolygonIndex;
                FUnrealGeoTopologyVertex& OriginVertex =
                    Snapshot.Vertices[HalfEdge.OriginVertexIndex];
                if (OriginVertex.FirstOutgoingHalfEdgeIndex == INDEX_NONE)
                {
                    OriginVertex.FirstOutgoingHalfEdgeIndex =
                        ConformedHalfEdges.Num() - 1;
                }
            }
        }

        Snapshot.HalfEdges = MoveTemp(ConformedHalfEdges);
        HalfEdgesByUndirectedEdge.Reset();
        for (int32 HalfEdgeIndex = 0;
             HalfEdgeIndex < Snapshot.HalfEdges.Num();
             ++HalfEdgeIndex)
        {
            const FUnrealGeoTopologyHalfEdge& HalfEdge =
                Snapshot.HalfEdges[HalfEdgeIndex];
            const int32 DestinationVertexIndex =
                Snapshot.HalfEdges[HalfEdge.NextHalfEdgeIndex].OriginVertexIndex;
            HalfEdgesByUndirectedEdge.FindOrAdd(
                MakeTopologyEdgeKey(
                    HalfEdge.OriginVertexIndex,
                    DestinationVertexIndex)).Add(HalfEdgeIndex);
        }
        if (!bAppliedAnySplit)
        {
            return true;
        }
        return ConformTopologyBoundarySegmentation(
            Snapshot,
            HalfEdgesByUndirectedEdge,
            OutError);
    }
}

bool IsRedFactionUnrealGeoSourcePolygonRepresentable(
    const TConstArrayView<FVector> Positions)
{
    if (Positions.Num() < 3 ||
        !IsFiniteTopologyVector(Positions[0]) ||
        Positions[0].GetAbsMax() > 9.0e15)
    {
        return false;
    }

    const FQuantizedTopologyPosition FanOrigin =
        QuantizeTopologyPosition(Positions[0]);
    for (int32 VertexIndex = 2; VertexIndex < Positions.Num(); ++VertexIndex)
    {
        if (!IsFiniteTopologyVector(Positions[VertexIndex - 1]) ||
            !IsFiniteTopologyVector(Positions[VertexIndex]) ||
            Positions[VertexIndex - 1].GetAbsMax() > 9.0e15 ||
            Positions[VertexIndex].GetAbsMax() > 9.0e15)
        {
            return false;
        }

        const FQuantizedTopologyPosition FanPrevious =
            QuantizeTopologyPosition(Positions[VertexIndex - 1]);
        const FQuantizedTopologyPosition FanCurrent =
            QuantizeTopologyPosition(Positions[VertexIndex]);
        if (FanOrigin == FanPrevious ||
            FanOrigin == FanCurrent ||
            FanPrevious == FanCurrent)
        {
            continue;
        }

        const TArray<FQuantizedTopologyPosition> Triangle = {
            FanOrigin,
            FanCurrent,
            FanPrevious
        };
        if (!ComputeSnappedTopologyPolygonNormal(Triangle).IsNearlyZero())
        {
            return true;
        }
    }
    return false;
}

bool BuildRedFactionUnrealGeoTopologySnapshot(
    const TArray<FRedFactionMeshSection>& Sections,
    const float ChunkSize,
    const int64 Generation,
    FUnrealGeoTopologySnapshot& OutSnapshot,
    FString& OutError)
{
    OutSnapshot.Reset();
    if (Generation <= 0 || !FMath::IsFinite(ChunkSize) || ChunkSize < 100.0f)
    {
        OutError = TEXT("UnrealGeo topology requires a positive generation and a finite chunk size of at least 100 cm.");
        return false;
    }

    OutSnapshot.Generation = Generation;
    const double SafeChunkSize = static_cast<double>(ChunkSize);
    TArray<FPendingTopologyPolygon> PendingPolygons;
    GatherPendingTopologyPolygons(Sections, PendingPolygons);
    TMap<FQuantizedTopologyPosition, int32> VertexIndexByPosition;
    TMap<FTopologyEdgeKey, TArray<int32>> HalfEdgesByUndirectedEdge;
    TMap<FIntVector, TArray<int32>> PolygonIndicesByCell;
    TSet<uint64> StablePolygonIds;

    for (FPendingTopologyPolygon& PendingPolygon : PendingPolygons)
    {
        if (!Sections.IsValidIndex(PendingPolygon.SourceSectionIndex) ||
            PendingPolygon.SectionVertexIndices.Num() < 3)
        {
            OutError = TEXT("UnrealGeo topology encountered an invalid pending polygon.");
            OutSnapshot.Reset();
            return false;
        }
        const FRedFactionMeshSection& Section = Sections[PendingPolygon.SourceSectionIndex];
        TArray<int32> PolygonVertexIndices;
        TArray<FQuantizedTopologyPosition> QuantizedPositions;
        PolygonVertexIndices.Reserve(PendingPolygon.SectionVertexIndices.Num());
        FVector GeometryNormal = FVector::ZeroVector;
        FString SnapError;
        const ETopologyPolygonSnapStatus SnapStatus =
            CanonicalizeTopologyPolygonAfterSnap(
                Section,
                PendingPolygon.SectionVertexIndices,
                QuantizedPositions,
                GeometryNormal,
                SnapError);
        const bool bSnapDegenerateTriangleCanBeOmitted =
            !PendingPolygon.bRecoveredSourceLoop &&
            PendingPolygon.SectionVertexIndices.Num() == 3;
        if (SnapStatus != ETopologyPolygonSnapStatus::Valid)
        {
            if (SnapStatus == ETopologyPolygonSnapStatus::Unrepresentable &&
                bSnapDegenerateTriangleCanBeOmitted)
            {
                continue;
            }
            OutError = MoveTemp(SnapError);
            OutSnapshot.Reset();
            return false;
        }
        if (!IsFiniteTopologyVector(PendingPolygon.Normal))
        {
            OutError = TEXT("UnrealGeo topology polygon has a non-finite source normal.");
            OutSnapshot.Reset();
            return false;
        }

        FVector PolygonCenter = FVector::ZeroVector;
        FBox PolygonBounds(EForceInit::ForceInit);
        for (const FQuantizedTopologyPosition& QuantizedPosition : QuantizedPositions)
        {
            int32* ExistingVertexIndex = VertexIndexByPosition.Find(QuantizedPosition);
            if (!ExistingVertexIndex)
            {
                FUnrealGeoTopologyVertex& Vertex = OutSnapshot.Vertices.AddDefaulted_GetRef();
                Vertex.Position = DequantizeTopologyPosition(QuantizedPosition);
                const int32 NewVertexIndex = OutSnapshot.Vertices.Num() - 1;
                VertexIndexByPosition.Add(QuantizedPosition, NewVertexIndex);
                ExistingVertexIndex = VertexIndexByPosition.Find(QuantizedPosition);
            }
            PolygonVertexIndices.Add(*ExistingVertexIndex);
            PolygonCenter += OutSnapshot.Vertices[*ExistingVertexIndex].Position;
            PolygonBounds += OutSnapshot.Vertices[*ExistingVertexIndex].Position;
        }
        PolygonCenter /= static_cast<double>(PolygonVertexIndices.Num());

        FUnrealGeoTopologyPolygon& Polygon = OutSnapshot.Polygons.AddDefaulted_GetRef();
        const int32 PolygonIndex = OutSnapshot.Polygons.Num() - 1;
        Polygon.StableId = BuildStablePolygonId(PendingPolygon, QuantizedPositions);
        if (StablePolygonIds.Contains(Polygon.StableId))
        {
            OutError = TEXT("UnrealGeo topology generated a duplicate stable polygon id.");
            OutSnapshot.Reset();
            return false;
        }
        StablePolygonIds.Add(Polygon.StableId);
        Polygon.FirstHalfEdgeIndex = OutSnapshot.HalfEdges.Num();
        Polygon.HalfEdgeCount = PolygonVertexIndices.Num();
        Polygon.SourceSectionIndex = PendingPolygon.SourceSectionIndex;
        Polygon.SourceTriangleIndex = PendingPolygon.SourceTriangleIndex;
        Polygon.SourceFaceIndex = PendingPolygon.SourceFaceIndex;
        Polygon.SourceRoomIndex = PendingPolygon.SourceRoomIndex;
        Polygon.SourceRoomId = PendingPolygon.SourceRoomId;
        Polygon.PortalValue = PendingPolygon.PortalValue;
        Polygon.RfFaceFlags = PendingPolygon.RfFaceFlags;
        Polygon.Provenance = PendingPolygon.Provenance;
        Polygon.Pipeline = PendingPolygon.Pipeline;
        Polygon.SourceOperationSequence = PendingPolygon.SourceOperationSequence;
        // Cutter clipping can leave sub-centimeter slivers whose normal moves
        // materially when positions enter the canonical 0.01 cm topology grid.
        // Generated faces own that snapped loop, while original RF polygons
        // retain their authored solid-side normal for room/BRep semantics.
        Polygon.Normal = PendingPolygon.Provenance ==
                ERedFactionSurfaceProvenance::GeneratedCutter ||
                PendingPolygon.Normal.IsNearlyZero()
            ? GeometryNormal
            : PendingPolygon.Normal.GetSafeNormal();
        Polygon.RfPlaneNormalY = static_cast<float>(
            PendingPolygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld
                ? PendingPolygon.Normal.Z
                : Polygon.Normal.Z);
        Polygon.OwnerCell = FIntVector(
            FMath::FloorToInt(PolygonCenter.X / SafeChunkSize),
            FMath::FloorToInt(PolygonCenter.Y / SafeChunkSize),
            FMath::FloorToInt(PolygonCenter.Z / SafeChunkSize));
        Polygon.Bounds = PolygonBounds;
        Polygon.TextureName = PendingPolygon.TextureName;
        Polygon.bRecoveredSourceLoop = PendingPolygon.bRecoveredSourceLoop;
        PolygonIndicesByCell.FindOrAdd(Polygon.OwnerCell).Add(PolygonIndex);
        OutSnapshot.RecoveredSourcePolygonCount += Polygon.bRecoveredSourceLoop ? 1 : 0;
        OutSnapshot.SourceTriangleFallbackPolygonCount +=
            !Polygon.bRecoveredSourceLoop &&
            Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld
                ? 1
                : 0;
        OutSnapshot.GeneratedPolygonCount +=
            Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld ? 0 : 1;

        for (int32 PolygonVertexIndex = 0; PolygonVertexIndex < PolygonVertexIndices.Num(); ++PolygonVertexIndex)
        {
            FUnrealGeoTopologyHalfEdge& HalfEdge = OutSnapshot.HalfEdges.AddDefaulted_GetRef();
            const int32 HalfEdgeIndex = OutSnapshot.HalfEdges.Num() - 1;
            const int32 OriginVertexIndex = PolygonVertexIndices[PolygonVertexIndex];
            const int32 DestinationVertexIndex =
                PolygonVertexIndices[(PolygonVertexIndex + 1) % PolygonVertexIndices.Num()];
            if (OriginVertexIndex == DestinationVertexIndex)
            {
                OutError = TEXT("UnrealGeo topology polygon contains a collapsed edge.");
                OutSnapshot.Reset();
                return false;
            }
            HalfEdge.OriginVertexIndex = OriginVertexIndex;
            HalfEdge.NextHalfEdgeIndex = Polygon.FirstHalfEdgeIndex +
                ((PolygonVertexIndex + 1) % PolygonVertexIndices.Num());
            HalfEdge.PolygonIndex = PolygonIndex;
            if (OutSnapshot.Vertices[OriginVertexIndex].FirstOutgoingHalfEdgeIndex == INDEX_NONE)
            {
                OutSnapshot.Vertices[OriginVertexIndex].FirstOutgoingHalfEdgeIndex = HalfEdgeIndex;
            }
            HalfEdgesByUndirectedEdge.FindOrAdd(
                MakeTopologyEdgeKey(OriginVertexIndex, DestinationVertexIndex)).Add(HalfEdgeIndex);
        }
    }

    if (!ConformTopologyBoundarySegmentation(
            OutSnapshot,
            HalfEdgesByUndirectedEdge,
            OutError))
    {
        OutSnapshot.Reset();
        return false;
    }

    for (const TPair<FTopologyEdgeKey, TArray<int32>>& EdgeEntry : HalfEdgesByUndirectedEdge)
    {
        const TArray<int32>& IncidentHalfEdges = EdgeEntry.Value;
        if (IncidentHalfEdges.Num() == 1)
        {
            ++OutSnapshot.BoundaryEdgeCount;
            continue;
        }
        if (IncidentHalfEdges.Num() > 2)
        {
            ++OutSnapshot.NonManifoldEdgeCount;
            continue;
        }

        FUnrealGeoTopologyHalfEdge& HalfEdgeA = OutSnapshot.HalfEdges[IncidentHalfEdges[0]];
        FUnrealGeoTopologyHalfEdge& HalfEdgeB = OutSnapshot.HalfEdges[IncidentHalfEdges[1]];
        const int32 DestinationA =
            OutSnapshot.HalfEdges[HalfEdgeA.NextHalfEdgeIndex].OriginVertexIndex;
        const int32 DestinationB =
            OutSnapshot.HalfEdges[HalfEdgeB.NextHalfEdgeIndex].OriginVertexIndex;
        if (HalfEdgeA.OriginVertexIndex != DestinationB || HalfEdgeB.OriginVertexIndex != DestinationA)
        {
            ++OutSnapshot.OrientationConflictEdgeCount;
            continue;
        }
        HalfEdgeA.TwinHalfEdgeIndex = IncidentHalfEdges[1];
        HalfEdgeB.TwinHalfEdgeIndex = IncidentHalfEdges[0];
    }

    TArray<FIntVector> OrderedCells;
    PolygonIndicesByCell.GenerateKeyArray(OrderedCells);
    OrderedCells.Sort([](const FIntVector& A, const FIntVector& B)
    {
        if (A.X != B.X)
        {
            return A.X < B.X;
        }
        if (A.Y != B.Y)
        {
            return A.Y < B.Y;
        }
        return A.Z < B.Z;
    });
    for (const FIntVector& Cell : OrderedCells)
    {
        FUnrealGeoTopologyChunk& Chunk = OutSnapshot.Chunks.AddDefaulted_GetRef();
        Chunk.Generation = Generation;
        Chunk.Cell = Cell;
        Chunk.OwnedPolygonIndices = PolygonIndicesByCell.FindChecked(Cell);
        const int32 ChunkIndex = OutSnapshot.Chunks.Num() - 1;
        for (const int32 PolygonIndex : Chunk.OwnedPolygonIndices)
        {
            OutSnapshot.Polygons[PolygonIndex].OwnerChunkIndex = ChunkIndex;
            Chunk.Bounds += OutSnapshot.Polygons[PolygonIndex].Bounds;
        }
    }

    for (int32 HalfEdgeIndex = 0; HalfEdgeIndex < OutSnapshot.HalfEdges.Num(); ++HalfEdgeIndex)
    {
        const FUnrealGeoTopologyHalfEdge& HalfEdge = OutSnapshot.HalfEdges[HalfEdgeIndex];
        if (HalfEdge.TwinHalfEdgeIndex == INDEX_NONE || HalfEdge.TwinHalfEdgeIndex < HalfEdgeIndex)
        {
            continue;
        }
        const FUnrealGeoTopologyHalfEdge& TwinHalfEdge =
            OutSnapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex];
        const int32 OwnerChunkA = OutSnapshot.Polygons[HalfEdge.PolygonIndex].OwnerChunkIndex;
        const int32 OwnerChunkB = OutSnapshot.Polygons[TwinHalfEdge.PolygonIndex].OwnerChunkIndex;
        if (OwnerChunkA == OwnerChunkB)
        {
            continue;
        }

        FUnrealGeoTopologyChunk& ChunkA = OutSnapshot.Chunks[OwnerChunkA];
        FUnrealGeoTopologyChunk& ChunkB = OutSnapshot.Chunks[OwnerChunkB];
        ChunkA.GhostPolygonIndices.AddUnique(TwinHalfEdge.PolygonIndex);
        ChunkB.GhostPolygonIndices.AddUnique(HalfEdge.PolygonIndex);
        ChunkA.NeighborChunkIndices.AddUnique(OwnerChunkB);
        ChunkB.NeighborChunkIndices.AddUnique(OwnerChunkA);
    }
    for (FUnrealGeoTopologyChunk& Chunk : OutSnapshot.Chunks)
    {
        Chunk.GhostPolygonIndices.Sort();
        Chunk.NeighborChunkIndices.Sort();
    }

    OutSnapshot.TopologyHash = ComputeTopologyContentHash(OutSnapshot);
    if (!ValidateRedFactionUnrealGeoTopologySnapshot(OutSnapshot, OutError))
    {
        OutSnapshot.Reset();
        return false;
    }
    OutError.Reset();
    return true;
}

bool ValidateRedFactionUnrealGeoTopologySnapshot(
    const FUnrealGeoTopologySnapshot& Snapshot,
    FString& OutError)
{
    if (Snapshot.SchemaVersion != RedFactionUnrealGeoTopologySchemaVersion ||
        Snapshot.Generation <= 0 ||
        Snapshot.TopologyHash <= 0)
    {
        OutError = TEXT("UnrealGeo topology snapshot has an unsupported schema or no committed generation/hash.");
        return false;
    }

    TSet<uint64> StablePolygonIds;
    TArray<int32> PolygonChunkOwnership;
    PolygonChunkOwnership.Init(0, Snapshot.Polygons.Num());
    for (int32 VertexIndex = 0; VertexIndex < Snapshot.Vertices.Num(); ++VertexIndex)
    {
        const FUnrealGeoTopologyVertex& Vertex = Snapshot.Vertices[VertexIndex];
        if (!IsFiniteTopologyVector(Vertex.Position) ||
            (Vertex.FirstOutgoingHalfEdgeIndex != INDEX_NONE &&
                !Snapshot.HalfEdges.IsValidIndex(Vertex.FirstOutgoingHalfEdgeIndex)))
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology vertex %d is invalid."), VertexIndex);
            return false;
        }
    }

    for (int32 PolygonIndex = 0; PolygonIndex < Snapshot.Polygons.Num(); ++PolygonIndex)
    {
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        const bool bPipelineValueIsValid =
            Polygon.Pipeline == EUnrealGeoDestructionPipeline::Unspecified ||
            Polygon.Pipeline == EUnrealGeoDestructionPipeline::Original ||
            Polygon.Pipeline == EUnrealGeoDestructionPipeline::Unreal;
        const bool bOperationIdentityIsValid =
            (Polygon.Pipeline == EUnrealGeoDestructionPipeline::Unspecified &&
                Polygon.SourceOperationSequence == INDEX_NONE) ||
            (Polygon.Pipeline != EUnrealGeoDestructionPipeline::Unspecified &&
                Polygon.SourceOperationSequence >= 0);
        if (Polygon.StableId == 0 ||
            StablePolygonIds.Contains(Polygon.StableId) ||
            Polygon.HalfEdgeCount < 3 ||
            !Snapshot.HalfEdges.IsValidIndex(Polygon.FirstHalfEdgeIndex) ||
            !Snapshot.Chunks.IsValidIndex(Polygon.OwnerChunkIndex) ||
            !bPipelineValueIsValid ||
            !bOperationIdentityIsValid ||
            !IsFiniteTopologyVector(Polygon.Normal) ||
            !FMath::IsFinite(Polygon.RfPlaneNormalY) ||
            !Polygon.Bounds.IsValid)
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology polygon %d is invalid."), PolygonIndex);
            return false;
        }
        StablePolygonIds.Add(Polygon.StableId);

        int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
        TSet<int32> VisitedHalfEdges;
        for (int32 EdgeIndex = 0; EdgeIndex < Polygon.HalfEdgeCount; ++EdgeIndex)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(HalfEdgeIndex) ||
                VisitedHalfEdges.Contains(HalfEdgeIndex))
            {
                OutError = FString::Printf(TEXT("UnrealGeo topology polygon %d has a broken edge loop."), PolygonIndex);
                return false;
            }
            VisitedHalfEdges.Add(HalfEdgeIndex);
            const FUnrealGeoTopologyHalfEdge& HalfEdge = Snapshot.HalfEdges[HalfEdgeIndex];
            if (HalfEdge.PolygonIndex != PolygonIndex ||
                !Snapshot.Vertices.IsValidIndex(HalfEdge.OriginVertexIndex))
            {
                OutError = FString::Printf(TEXT("UnrealGeo topology half-edge %d has invalid ownership."), HalfEdgeIndex);
                return false;
            }
            HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
        }
        if (HalfEdgeIndex != Polygon.FirstHalfEdgeIndex ||
            VisitedHalfEdges.Num() != Polygon.HalfEdgeCount)
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology polygon %d does not form one closed loop."), PolygonIndex);
            return false;
        }
    }

    int32 BoundaryEdgeCount = 0;
    int32 NonManifoldEdgeCount = 0;
    int32 OrientationConflictEdgeCount = 0;
    TMap<FTopologyEdgeKey, TArray<int32>> HalfEdgesByUndirectedEdge;
    for (int32 HalfEdgeIndex = 0; HalfEdgeIndex < Snapshot.HalfEdges.Num(); ++HalfEdgeIndex)
    {
        const FUnrealGeoTopologyHalfEdge& HalfEdge = Snapshot.HalfEdges[HalfEdgeIndex];
        if (!Snapshot.HalfEdges.IsValidIndex(HalfEdge.NextHalfEdgeIndex) ||
            !Snapshot.Polygons.IsValidIndex(HalfEdge.PolygonIndex))
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology half-edge %d is invalid."), HalfEdgeIndex);
            return false;
        }
        const int32 DestinationVertexIndex =
            Snapshot.HalfEdges[HalfEdge.NextHalfEdgeIndex].OriginVertexIndex;
        if (!Snapshot.Vertices.IsValidIndex(DestinationVertexIndex) ||
            DestinationVertexIndex == HalfEdge.OriginVertexIndex)
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology half-edge %d has an invalid destination."), HalfEdgeIndex);
            return false;
        }
        HalfEdgesByUndirectedEdge.FindOrAdd(
            MakeTopologyEdgeKey(HalfEdge.OriginVertexIndex, DestinationVertexIndex)).Add(HalfEdgeIndex);
        if (HalfEdge.TwinHalfEdgeIndex != INDEX_NONE)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(HalfEdge.TwinHalfEdgeIndex) ||
                Snapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex].TwinHalfEdgeIndex != HalfEdgeIndex)
            {
                OutError = FString::Printf(TEXT("UnrealGeo topology half-edge %d has a non-reciprocal twin."), HalfEdgeIndex);
                return false;
            }
            const FUnrealGeoTopologyHalfEdge& Twin = Snapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex];
            const int32 TwinDestination = Snapshot.HalfEdges[Twin.NextHalfEdgeIndex].OriginVertexIndex;
            if (Twin.OriginVertexIndex != DestinationVertexIndex ||
                TwinDestination != HalfEdge.OriginVertexIndex)
            {
                OutError = FString::Printf(TEXT("UnrealGeo topology half-edge %d has a misoriented twin."), HalfEdgeIndex);
                return false;
            }
        }
    }
    for (const TPair<FTopologyEdgeKey, TArray<int32>>& EdgeEntry : HalfEdgesByUndirectedEdge)
    {
        if (EdgeEntry.Value.Num() == 1)
        {
            ++BoundaryEdgeCount;
        }
        else if (EdgeEntry.Value.Num() > 2)
        {
            ++NonManifoldEdgeCount;
        }
        else
        {
            const FUnrealGeoTopologyHalfEdge& A = Snapshot.HalfEdges[EdgeEntry.Value[0]];
            const FUnrealGeoTopologyHalfEdge& B = Snapshot.HalfEdges[EdgeEntry.Value[1]];
            const int32 DestinationA = Snapshot.HalfEdges[A.NextHalfEdgeIndex].OriginVertexIndex;
            const int32 DestinationB = Snapshot.HalfEdges[B.NextHalfEdgeIndex].OriginVertexIndex;
            if (A.OriginVertexIndex != DestinationB || B.OriginVertexIndex != DestinationA)
            {
                ++OrientationConflictEdgeCount;
            }
        }
    }
    if (BoundaryEdgeCount != Snapshot.BoundaryEdgeCount ||
        NonManifoldEdgeCount != Snapshot.NonManifoldEdgeCount ||
        OrientationConflictEdgeCount != Snapshot.OrientationConflictEdgeCount)
    {
        OutError = TEXT("UnrealGeo topology edge diagnostics do not match the half-edge graph.");
        return false;
    }

    TArray<TSet<int32>> ExpectedGhostPolygonsByChunk;
    TArray<TSet<int32>> ExpectedNeighborsByChunk;
    ExpectedGhostPolygonsByChunk.SetNum(Snapshot.Chunks.Num());
    ExpectedNeighborsByChunk.SetNum(Snapshot.Chunks.Num());
    for (int32 HalfEdgeIndex = 0; HalfEdgeIndex < Snapshot.HalfEdges.Num(); ++HalfEdgeIndex)
    {
        const FUnrealGeoTopologyHalfEdge& HalfEdge = Snapshot.HalfEdges[HalfEdgeIndex];
        if (HalfEdge.TwinHalfEdgeIndex == INDEX_NONE || HalfEdge.TwinHalfEdgeIndex < HalfEdgeIndex)
        {
            continue;
        }
        const FUnrealGeoTopologyHalfEdge& TwinHalfEdge = Snapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex];
        const int32 OwnerChunkA = Snapshot.Polygons[HalfEdge.PolygonIndex].OwnerChunkIndex;
        const int32 OwnerChunkB = Snapshot.Polygons[TwinHalfEdge.PolygonIndex].OwnerChunkIndex;
        if (!Snapshot.Chunks.IsValidIndex(OwnerChunkA) ||
            !Snapshot.Chunks.IsValidIndex(OwnerChunkB))
        {
            OutError = TEXT("UnrealGeo topology seam references an invalid owner chunk.");
            return false;
        }
        if (OwnerChunkA != OwnerChunkB)
        {
            ExpectedGhostPolygonsByChunk[OwnerChunkA].Add(TwinHalfEdge.PolygonIndex);
            ExpectedGhostPolygonsByChunk[OwnerChunkB].Add(HalfEdge.PolygonIndex);
            ExpectedNeighborsByChunk[OwnerChunkA].Add(OwnerChunkB);
            ExpectedNeighborsByChunk[OwnerChunkB].Add(OwnerChunkA);
        }
    }

    for (int32 ChunkIndex = 0; ChunkIndex < Snapshot.Chunks.Num(); ++ChunkIndex)
    {
        const FUnrealGeoTopologyChunk& Chunk = Snapshot.Chunks[ChunkIndex];
        if (Chunk.Generation != Snapshot.Generation ||
            (!Chunk.Bounds.IsValid && Chunk.OwnedPolygonIndices.Num() > 0))
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology chunk %d has invalid generation or bounds."), ChunkIndex);
            return false;
        }
        for (const int32 PolygonIndex : Chunk.OwnedPolygonIndices)
        {
            if (!Snapshot.Polygons.IsValidIndex(PolygonIndex) ||
                Snapshot.Polygons[PolygonIndex].OwnerChunkIndex != ChunkIndex ||
                Snapshot.Polygons[PolygonIndex].OwnerCell != Chunk.Cell)
            {
                OutError = FString::Printf(TEXT("UnrealGeo topology chunk %d has invalid polygon ownership."), ChunkIndex);
                return false;
            }
            ++PolygonChunkOwnership[PolygonIndex];
        }
        if (Chunk.GhostPolygonIndices.Num() != ExpectedGhostPolygonsByChunk[ChunkIndex].Num() ||
            Chunk.GhostPolygonIndices.ContainsByPredicate([&Snapshot, ChunkIndex](const int32 PolygonIndex)
            {
                return !Snapshot.Polygons.IsValidIndex(PolygonIndex) ||
                    Snapshot.Polygons[PolygonIndex].OwnerChunkIndex == ChunkIndex;
            }) ||
            Chunk.GhostPolygonIndices.ContainsByPredicate([&ExpectedGhostPolygonsByChunk, ChunkIndex](const int32 PolygonIndex)
            {
                return !ExpectedGhostPolygonsByChunk[ChunkIndex].Contains(PolygonIndex);
            }) ||
            Chunk.NeighborChunkIndices.Num() != ExpectedNeighborsByChunk[ChunkIndex].Num() ||
            Chunk.NeighborChunkIndices.ContainsByPredicate([&Snapshot, &ExpectedNeighborsByChunk, ChunkIndex](const int32 NeighborChunkIndex)
            {
                return !Snapshot.Chunks.IsValidIndex(NeighborChunkIndex) ||
                    NeighborChunkIndex == ChunkIndex ||
                    !ExpectedNeighborsByChunk[ChunkIndex].Contains(NeighborChunkIndex);
            }))
        {
            OutError = FString::Printf(TEXT("UnrealGeo topology chunk %d has an invalid seam ghost ring."), ChunkIndex);
            return false;
        }
    }
    if (PolygonChunkOwnership.ContainsByPredicate([](const int32 OwnershipCount)
        {
            return OwnershipCount != 1;
        }))
    {
        OutError = TEXT("UnrealGeo topology polygons must have exactly one owner chunk.");
        return false;
    }

    if (ComputeTopologyContentHash(Snapshot) != Snapshot.TopologyHash)
    {
        OutError = TEXT("UnrealGeo topology content hash does not match the graph.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool BuildRedFactionUnrealGeoTopologyComponents(
    const FUnrealGeoTopologySnapshot& Snapshot,
    TArray<FUnrealGeoTopologyComponent>& OutComponents,
    FString& OutError)
{
    OutComponents.Reset();
    if (!ValidateRedFactionUnrealGeoTopologySnapshot(Snapshot, OutError))
    {
        return false;
    }

    TBitArray<> VisitedPolygons(false, Snapshot.Polygons.Num());
    for (int32 SeedPolygonIndex = 0;
         SeedPolygonIndex < Snapshot.Polygons.Num();
         ++SeedPolygonIndex)
    {
        if (VisitedPolygons[SeedPolygonIndex])
        {
            continue;
        }

        FUnrealGeoTopologyComponent& Component =
            OutComponents.AddDefaulted_GetRef();
        Component.SeedPolygonIndex = SeedPolygonIndex;
        Component.MinimumStablePolygonId = MAX_uint64;
        TArray<int32, TInlineAllocator<64>> PendingPolygonIndices;
        PendingPolygonIndices.Add(SeedPolygonIndex);
        VisitedPolygons[SeedPolygonIndex] = true;

        for (int32 PendingIndex = 0;
             PendingIndex < PendingPolygonIndices.Num();
             ++PendingIndex)
        {
            const int32 PolygonIndex = PendingPolygonIndices[PendingIndex];
            const FUnrealGeoTopologyPolygon& Polygon =
                Snapshot.Polygons[PolygonIndex];
            Component.PolygonIndices.Add(PolygonIndex);
            Component.MinimumStablePolygonId = FMath::Min(
                Component.MinimumStablePolygonId,
                Polygon.StableId);
            Component.Bounds += Polygon.Bounds;

            TArray<FVector, TInlineAllocator<16>> LoopPositions;
            LoopPositions.Reserve(Polygon.HalfEdgeCount);
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                LoopPositions.Add(
                    Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position);
                if (HalfEdge.TwinHalfEdgeIndex == INDEX_NONE)
                {
                    ++Component.UnpairedHalfEdgeCount;
                }
                else
                {
                    const int32 AdjacentPolygonIndex =
                        Snapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex]
                            .PolygonIndex;
                    if (!VisitedPolygons[AdjacentPolygonIndex])
                    {
                        VisitedPolygons[AdjacentPolygonIndex] = true;
                        PendingPolygonIndices.Add(AdjacentPolygonIndex);
                    }
                }
                HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
            }

            FVector PolygonAreaVector = FVector::ZeroVector;
            const FVector PolygonReference = LoopPositions[0];
            for (int32 EdgeIndex = 0;
                 EdgeIndex < LoopPositions.Num();
                 ++EdgeIndex)
            {
                PolygonAreaVector += FVector::CrossProduct(
                    LoopPositions[EdgeIndex] - PolygonReference,
                    LoopPositions[(EdgeIndex + 1) % LoopPositions.Num()] -
                        PolygonReference);
            }
            Component.SurfaceAreaSquareCentimeters +=
                PolygonAreaVector.Length() * 0.5;
        }

        Component.PolygonIndices.Sort();
        Component.bClosed = Component.UnpairedHalfEdgeCount == 0;
        const FVector ReferencePoint = Component.Bounds.GetCenter();
        double SignedVolumeTimesSix = 0.0;
        for (const int32 PolygonIndex : Component.PolygonIndices)
        {
            const FUnrealGeoTopologyPolygon& Polygon =
                Snapshot.Polygons[PolygonIndex];
            TArray<FVector, TInlineAllocator<16>> LoopPositions;
            LoopPositions.Reserve(Polygon.HalfEdgeCount);
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                LoopPositions.Add(
                    Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position -
                    ReferencePoint);
                HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
            }
            for (int32 FanIndex = 1;
                 FanIndex + 1 < LoopPositions.Num();
                 ++FanIndex)
            {
                SignedVolumeTimesSix += FVector::DotProduct(
                    LoopPositions[0],
                    FVector::CrossProduct(
                        LoopPositions[FanIndex],
                        LoopPositions[FanIndex + 1]));
            }
        }
        Component.SignedVolumeCubicCentimeters = SignedVolumeTimesSix / 6.0;
        if (!FMath::IsFinite(Component.SurfaceAreaSquareCentimeters) ||
            !FMath::IsFinite(Component.SignedVolumeCubicCentimeters))
        {
            OutError = TEXT("UnrealGeo topology component metrics are non-finite.");
            OutComponents.Reset();
            return false;
        }
    }

    OutComponents.Sort([](
        const FUnrealGeoTopologyComponent& A,
        const FUnrealGeoTopologyComponent& B)
    {
        return A.MinimumStablePolygonId < B.MinimumStablePolygonId;
    });
    for (int32 ComponentIndex = 0;
         ComponentIndex < OutComponents.Num();
         ++ComponentIndex)
    {
        OutComponents[ComponentIndex].ComponentIndex = ComponentIndex;
    }
    OutError.Reset();
    return true;
}

bool BuildRedFactionUnrealGeoTopologyDelta(
    const FUnrealGeoTopologySnapshot& PreviousSnapshot,
    const FUnrealGeoTopologySnapshot& StagedSnapshot,
    const FBox& MutationBounds,
    const float BoundsTolerance,
    FUnrealGeoTopologyDelta& OutDelta,
    FString& OutError)
{
    OutDelta.Reset();
    FString SnapshotError;
    if (!ValidateRedFactionUnrealGeoTopologySnapshot(PreviousSnapshot, SnapshotError) ||
        !ValidateRedFactionUnrealGeoTopologySnapshot(StagedSnapshot, SnapshotError))
    {
        OutError = FString::Printf(TEXT("UnrealGeo topology delta received an invalid snapshot: %s"), *SnapshotError);
        return false;
    }
    if (PreviousSnapshot.Generation == MAX_int64 ||
        StagedSnapshot.Generation != PreviousSnapshot.Generation + 1)
    {
        OutError = TEXT("UnrealGeo topology delta requires exactly one staged generation advance.");
        return false;
    }
    if (!MutationBounds.IsValid ||
        !IsFiniteTopologyVector(MutationBounds.Min) ||
        !IsFiniteTopologyVector(MutationBounds.Max) ||
        !FMath::IsFinite(BoundsTolerance) ||
        BoundsTolerance < 0.0f)
    {
        OutError = TEXT("UnrealGeo topology delta requires finite mutation bounds and tolerance.");
        return false;
    }

    TMap<uint64, int32> PreviousPolygonIndexById;
    TMap<uint64, int32> StagedPolygonIndexById;
    for (int32 PolygonIndex = 0; PolygonIndex < PreviousSnapshot.Polygons.Num(); ++PolygonIndex)
    {
        PreviousPolygonIndexById.Add(PreviousSnapshot.Polygons[PolygonIndex].StableId, PolygonIndex);
    }
    for (int32 PolygonIndex = 0; PolygonIndex < StagedSnapshot.Polygons.Num(); ++PolygonIndex)
    {
        StagedPolygonIndexById.Add(StagedSnapshot.Polygons[PolygonIndex].StableId, PolygonIndex);
    }

    TArray<int32> RemovedPreviousPolygonIndices;
    TArray<int32> AddedStagedPolygonIndices;
    TArray<int32> MetadataChangedPreviousPolygonIndices;
    TArray<int32> MetadataChangedStagedPolygonIndices;
    for (int32 PolygonIndex = 0; PolygonIndex < PreviousSnapshot.Polygons.Num(); ++PolygonIndex)
    {
        const FUnrealGeoTopologyPolygon& PreviousPolygon = PreviousSnapshot.Polygons[PolygonIndex];
        const int32* StagedPolygonIndex = StagedPolygonIndexById.Find(PreviousPolygon.StableId);
        if (!StagedPolygonIndex)
        {
            RemovedPreviousPolygonIndices.Add(PolygonIndex);
            continue;
        }
        if (AreTopologyPolygonsEquivalent(
                PreviousPolygon,
                StagedSnapshot.Polygons[*StagedPolygonIndex]))
        {
            ++OutDelta.RetainedPolygonCount;
        }
        else
        {
            MetadataChangedPreviousPolygonIndices.Add(PolygonIndex);
            MetadataChangedStagedPolygonIndices.Add(*StagedPolygonIndex);
            ++OutDelta.MetadataChangedPolygonCount;
        }
    }
    for (int32 PolygonIndex = 0; PolygonIndex < StagedSnapshot.Polygons.Num(); ++PolygonIndex)
    {
        if (!PreviousPolygonIndexById.Contains(StagedSnapshot.Polygons[PolygonIndex].StableId))
        {
            AddedStagedPolygonIndices.Add(PolygonIndex);
        }
    }

    OutDelta.AddedPolygonCount = AddedStagedPolygonIndices.Num();
    OutDelta.RemovedPolygonCount = RemovedPreviousPolygonIndices.Num();
    if (OutDelta.AddedPolygonCount == 0 &&
        OutDelta.RemovedPolygonCount == 0 &&
        OutDelta.MetadataChangedPolygonCount == 0)
    {
        OutError = TEXT("UnrealGeo topology delta contains no polygon mutation.");
        return false;
    }

    const FBox ExpandedMutationBounds = MutationBounds.ExpandBy(BoundsTolerance);
    TSet<int32> AffectedSourceFaceIndices;
    TSet<FTopologySectionLineageKey> AffectedSectionLineages;
    const auto GatherAffectedPreviousLineage = [
        &ExpandedMutationBounds,
        &AffectedSourceFaceIndices,
        &AffectedSectionLineages](
            const FUnrealGeoTopologySnapshot& Snapshot,
            const int32 PolygonIndex)
    {
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        if (!Polygon.Bounds.Intersect(ExpandedMutationBounds))
        {
            return;
        }
        if (Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld &&
            Polygon.SourceFaceIndex != INDEX_NONE)
        {
            AffectedSourceFaceIndices.Add(Polygon.SourceFaceIndex);
        }
        else
        {
            AffectedSectionLineages.Add(MakeTopologySectionLineageKey(Polygon));
        }
    };
    for (const int32 PolygonIndex : RemovedPreviousPolygonIndices)
    {
        GatherAffectedPreviousLineage(PreviousSnapshot, PolygonIndex);
    }
    for (const int32 PolygonIndex : MetadataChangedPreviousPolygonIndices)
    {
        GatherAffectedPreviousLineage(PreviousSnapshot, PolygonIndex);
    }

    TSet<FIntVector> DirtyCells;
    const auto ValidateChangedPolygon = [
        &ExpandedMutationBounds,
        &AffectedSourceFaceIndices,
        &AffectedSectionLineages,
        &DirtyCells,
        &OutDelta,
        &OutError](
            const FUnrealGeoTopologySnapshot& Snapshot,
            const int32 PolygonIndex)
    {
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        const bool bIntersectsMutationBounds = Polygon.Bounds.Intersect(ExpandedMutationBounds);
        const bool bHasAffectedSourceLineage =
            Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld &&
            Polygon.SourceFaceIndex != INDEX_NONE &&
            AffectedSourceFaceIndices.Contains(Polygon.SourceFaceIndex);
        const bool bHasAffectedSectionLineage =
            (Polygon.Provenance != ERedFactionSurfaceProvenance::OriginalWorld ||
                Polygon.SourceFaceIndex == INDEX_NONE) &&
            AffectedSectionLineages.Contains(MakeTopologySectionLineageKey(Polygon));
        if (!bIntersectsMutationBounds &&
            !bHasAffectedSourceLineage &&
            !bHasAffectedSectionLineage)
        {
            OutError = FString::Printf(
                TEXT("UnrealGeo topology polygon %d changed outside the staged cutter and source-face lineage."),
                PolygonIndex);
            return false;
        }
        OutDelta.ChangedBounds += Polygon.Bounds;
        AddTopologyDirtyCells(Snapshot, PolygonIndex, DirtyCells);
        return true;
    };
    for (const int32 PolygonIndex : RemovedPreviousPolygonIndices)
    {
        if (!ValidateChangedPolygon(PreviousSnapshot, PolygonIndex))
        {
            OutDelta.Reset();
            return false;
        }
    }
    for (const int32 PolygonIndex : AddedStagedPolygonIndices)
    {
        if (!ValidateChangedPolygon(StagedSnapshot, PolygonIndex))
        {
            OutDelta.Reset();
            return false;
        }
    }
    for (const int32 PolygonIndex : MetadataChangedPreviousPolygonIndices)
    {
        if (!ValidateChangedPolygon(PreviousSnapshot, PolygonIndex))
        {
            OutDelta.Reset();
            return false;
        }
    }
    for (const int32 PolygonIndex : MetadataChangedStagedPolygonIndices)
    {
        if (!ValidateChangedPolygon(StagedSnapshot, PolygonIndex))
        {
            OutDelta.Reset();
            return false;
        }
    }

    OutDelta.DirtyCells.Reserve(DirtyCells.Num());
    for (const FIntVector& DirtyCell : DirtyCells)
    {
        OutDelta.DirtyCells.Add(DirtyCell);
    }
    OutDelta.DirtyCells.Sort([](const FIntVector& A, const FIntVector& B)
    {
        if (A.X != B.X)
        {
            return A.X < B.X;
        }
        if (A.Y != B.Y)
        {
            return A.Y < B.Y;
        }
        return A.Z < B.Z;
    });
    OutDelta.PreviousGeneration = PreviousSnapshot.Generation;
    OutDelta.StagedGeneration = StagedSnapshot.Generation;
    OutDelta.PreviousTopologyHash = PreviousSnapshot.TopologyHash;
    OutDelta.StagedTopologyHash = StagedSnapshot.TopologyHash;
    OutError.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoHalfEdgeTopologySnapshotTest,
    "UnrealRed.UnrealGeo.Topology.HalfEdgeSnapshot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoHalfEdgeTopologySnapshotTest::RunTest(const FString& Parameters)
{
    const auto BuildQuadSection = [](
        const TArray<FVector>& Positions,
        const int32 SourceFaceIndex,
        const FString& TextureName)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TextureName;
        Section.SourceRoomIndex = 3;
        Section.SourceRoomId = 30;
        Section.Positions = Positions;
        Section.Indices = {0, 1, 2, 0, 2, 3};
        Section.Normals.Init(FVector::UpVector, 4);
        Section.TriangleSourceFaceIndices.Init(SourceFaceIndex, 2);
        Section.TriangleSourceNormals.Init(FVector::UpVector, 2);
        Section.TrianglePortalValues.Init(0, 2);
        Section.TriangleProvenance.Init(ERedFactionSurfaceProvenance::OriginalWorld, 2);
        return Section;
    };

    FRedFactionMeshSection LeftSection = BuildQuadSection(
        {
            FVector(0.0, 0.0, 0.0),
            FVector(100.0, 0.0, 0.0),
            FVector(100.0, 100.0, 0.0),
            FVector(0.0, 100.0, 0.0)
        },
        10,
        TEXT("rock01.tga"));
    FRedFactionMeshSection RightSection = BuildQuadSection(
        {
            FVector(100.0, 0.0, 0.0),
            FVector(200.0, 0.0, 0.0),
            FVector(200.0, 100.0, 0.0),
            FVector(100.0, 100.0, 0.0)
        },
        11,
        TEXT("rock02.tga"));

    FString ValidationError;
    FUnrealGeoTopologySnapshot Snapshot;
    TestTrue(
        TEXT("RF source polygons build one validated topology snapshot"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {LeftSection, RightSection},
            100.0f,
            1,
            Snapshot,
            ValidationError));
    TestEqual(TEXT("Triangle fans recover as two RF polygons"), Snapshot.Polygons.Num(), 2);
    TestEqual(TEXT("Both RF polygon loops are recovered"), Snapshot.RecoveredSourcePolygonCount, 2);
    TestEqual(TEXT("No source-triangle fallback is needed for intact quads"), Snapshot.SourceTriangleFallbackPolygonCount, 0);
    TestEqual(TEXT("The source-only fixture has no generated polygons"), Snapshot.GeneratedPolygonCount, 0);
    TestEqual(TEXT("Cross-section welding produces six stable vertices"), Snapshot.Vertices.Num(), 6);
    TestEqual(TEXT("The two quads retain eight half-edges"), Snapshot.HalfEdges.Num(), 8);
    TestEqual(TEXT("Only the six exterior edges remain unmatched"), Snapshot.BoundaryEdgeCount, 6);
    TestEqual(TEXT("The material seam is manifold"), Snapshot.NonManifoldEdgeCount, 0);
    TestEqual(TEXT("The material seam has compatible winding"), Snapshot.OrientationConflictEdgeCount, 0);
    TestEqual(TEXT("Centroid ownership places the quads in two chunks"), Snapshot.Chunks.Num(), 2);
    for (const FUnrealGeoTopologyChunk& Chunk : Snapshot.Chunks)
    {
        TestEqual(TEXT("Each topology chunk carries its committed generation"), Chunk.Generation, int64{1});
        TestEqual(TEXT("Each seam chunk owns one RF polygon"), Chunk.OwnedPolygonIndices.Num(), 1);
        TestEqual(TEXT("Each seam chunk ghosts the neighboring polygon"), Chunk.GhostPolygonIndices.Num(), 1);
        TestEqual(TEXT("Each seam chunk has one reciprocal neighbor"), Chunk.NeighborChunkIndices.Num(), 1);
    }

    int32 ReciprocalTwinCount = 0;
    for (int32 HalfEdgeIndex = 0; HalfEdgeIndex < Snapshot.HalfEdges.Num(); ++HalfEdgeIndex)
    {
        const int32 TwinHalfEdgeIndex = Snapshot.HalfEdges[HalfEdgeIndex].TwinHalfEdgeIndex;
        if (TwinHalfEdgeIndex != INDEX_NONE)
        {
            ++ReciprocalTwinCount;
            TestEqual(
                TEXT("Every material-seam twin is reciprocal"),
            Snapshot.HalfEdges[TwinHalfEdgeIndex].TwinHalfEdgeIndex,
            HalfEdgeIndex);
        }
    }
    TestEqual(TEXT("One shared seam produces two twinned half-edges"), ReciprocalTwinCount, 2);

    const auto BuildTriangleSection = [](
        const TArray<FVector>& Positions,
        const int32 SourceFaceIndex)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("rck_endpoint_seam.tga");
        Section.SourceRoomIndex = 3;
        Section.SourceRoomId = 30;
        Section.Positions = Positions;
        Section.Indices = {0, 1, 2};
        Section.Normals.Init(FVector::UpVector, 3);
        Section.TriangleSourceFaceIndices = {SourceFaceIndex};
        Section.TriangleSourceNormals = {FVector::UpVector};
        Section.TrianglePortalValues = {0};
        Section.TriangleProvenance = {
            ERedFactionSurfaceProvenance::OriginalWorld
        };
        return Section;
    };
    const FRedFactionMeshSection EndpointLeftSection = BuildTriangleSection(
        {
            FVector(0.0, 0.0, 0.0),
            FVector(100.0, 0.0, 0.0),
            FVector(0.0, 100.0, 0.0),
        },
        20);
    const FRedFactionMeshSection EndpointNearSection = BuildTriangleSection(
        {
            FVector(0.01, 100.0, 0.0),
            FVector(100.0, 0.0, 0.0),
            FVector(100.0, 100.0, 0.0),
        },
        21);
    FUnrealGeoTopologySnapshot EndpointNearSnapshot;
    TestTrue(
        TEXT("Opposite seam edges one topology grid unit apart build deterministically"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {EndpointLeftSection, EndpointNearSection},
            100.0f,
            3,
            EndpointNearSnapshot,
            ValidationError));
    TestEqual(
        TEXT("One-grid endpoint reconciliation twins the shared seam"),
        EndpointNearSnapshot.BoundaryEdgeCount,
        4);
    TestEqual(
        TEXT("One-grid endpoint reconciliation remains manifold"),
        EndpointNearSnapshot.NonManifoldEdgeCount,
        0);
    TestEqual(
        TEXT("One-grid endpoint reconciliation preserves opposite winding"),
        EndpointNearSnapshot.OrientationConflictEdgeCount,
        0);
    TestTrue(
        TEXT("The reconciled endpoint snapshot passes full validation"),
        ValidateRedFactionUnrealGeoTopologySnapshot(
            EndpointNearSnapshot,
            ValidationError));

    FRedFactionMeshSection EndpointDistinctSection = EndpointNearSection;
    EndpointDistinctSection.Positions[0].X = 0.02;
    FUnrealGeoTopologySnapshot EndpointDistinctSnapshot;
    TestTrue(
        TEXT("A seam outside endpoint tolerance remains representable"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {EndpointLeftSection, EndpointDistinctSection},
            100.0f,
            3,
            EndpointDistinctSnapshot,
            ValidationError));
    TestEqual(
        TEXT("A genuine 0.02 cm seam is not reconciled"),
        EndpointDistinctSnapshot.BoundaryEdgeCount,
        6);

    FRedFactionMeshSection SubGridBoundarySection;
    SubGridBoundarySection.TextureName = TEXT("trim01.tga");
    SubGridBoundarySection.SourceRoomIndex = 4;
    SubGridBoundarySection.SourceRoomId = 40;
    SubGridBoundarySection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(0.004, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 100.0, 0.0),
        FVector(0.0, 100.0, 0.0)
    };
    SubGridBoundarySection.Indices = {0, 1, 2, 0, 2, 3, 0, 3, 4};
    SubGridBoundarySection.Normals.Init(FVector::UpVector, SubGridBoundarySection.Positions.Num());
    SubGridBoundarySection.TriangleSourceFaceIndices.Init(12, 3);
    SubGridBoundarySection.TriangleSourceNormals.Init(FVector::UpVector, 3);
    SubGridBoundarySection.TrianglePortalValues.Init(0, 3);
    SubGridBoundarySection.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        3);

    FUnrealGeoTopologySnapshot SubGridBoundarySnapshot;
    TestTrue(
        TEXT("A recovered RF face removes a boundary edge that collapses at snap precision"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {SubGridBoundarySection},
            100.0f,
            2,
            SubGridBoundarySnapshot,
            ValidationError));
    TestEqual(
        TEXT("The snapped RF face remains one recovered polygon"),
        SubGridBoundarySnapshot.Polygons.Num(),
        1);
    TestEqual(
        TEXT("The redundant sub-grid endpoint does not survive as a topology vertex"),
        SubGridBoundarySnapshot.Vertices.Num(),
        4);
    TestEqual(
        TEXT("The normalized snapped face has four non-zero half-edges"),
        SubGridBoundarySnapshot.HalfEdges.Num(),
        4);
    TestTrue(
        TEXT("The normalized snapped face passes the full topology validator"),
        ValidateRedFactionUnrealGeoTopologySnapshot(SubGridBoundarySnapshot, ValidationError));

    FRedFactionMeshSection PinchedBoundarySection = SubGridBoundarySection;
    PinchedBoundarySection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 100.0, 0.0),
        FVector(0.004, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0)
    };
    PinchedBoundarySection.Indices = {0, 1, 2, 0, 2, 3, 0, 3, 4};
    PinchedBoundarySection.Normals.Init(
        FVector::UpVector,
        PinchedBoundarySection.Positions.Num());
    PinchedBoundarySection.TriangleSourceFaceIndices.Init(14, 3);
    PinchedBoundarySection.TriangleSourceNormals.Init(FVector::UpVector, 3);
    PinchedBoundarySection.TrianglePortalValues.Init(0, 3);
    PinchedBoundarySection.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        3);

    FUnrealGeoTopologySnapshot PinchedBoundarySnapshot;
    TestTrue(
        TEXT("A recovered face that revisits one snapped point falls back to its source triangles"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {PinchedBoundarySection},
            100.0f,
            2,
            PinchedBoundarySnapshot,
            ValidationError));
    TestEqual(
        TEXT("The non-simple recovered loop is not committed as one polygon"),
        PinchedBoundarySnapshot.RecoveredSourcePolygonCount,
        0);
    TestEqual(
        TEXT("Only the representable source triangle remains after fallback"),
        PinchedBoundarySnapshot.SourceTriangleFallbackPolygonCount,
        1);
    TestEqual(
        TEXT("The fallback path produces one valid topology polygon"),
        PinchedBoundarySnapshot.Polygons.Num(),
        1);
    TestTrue(
        TEXT("The triangle fallback for a non-simple recovered loop validates"),
        ValidateRedFactionUnrealGeoTopologySnapshot(PinchedBoundarySnapshot, ValidationError));
    FUnrealGeoTopologySnapshot RepeatedPinchedBoundarySnapshot;
    TestTrue(
        TEXT("The non-simple recovered-loop fallback rebuilds at a later generation"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {PinchedBoundarySection},
            100.0f,
            9,
            RepeatedPinchedBoundarySnapshot,
            ValidationError));
    TestEqual(
        TEXT("The recovered-loop fallback topology hash is generation-independent"),
        RepeatedPinchedBoundarySnapshot.TopologyHash,
        PinchedBoundarySnapshot.TopologyHash);

    FRedFactionMeshSection BowTieBoundarySection = SubGridBoundarySection;
    BowTieBoundarySection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(300.0, 300.0, 0.0),
        FVector(0.0, 300.0, 0.0),
        FVector(200.0, 0.0, 0.0)
    };
    BowTieBoundarySection.Indices = {0, 1, 2, 0, 2, 3};
    BowTieBoundarySection.Normals.Init(
        FVector::UpVector,
        BowTieBoundarySection.Positions.Num());
    BowTieBoundarySection.TriangleSourceFaceIndices.Init(15, 2);
    BowTieBoundarySection.TriangleSourceNormals.Init(FVector::UpVector, 2);
    BowTieBoundarySection.TrianglePortalValues.Init(0, 2);
    BowTieBoundarySection.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        2);

    FUnrealGeoTopologySnapshot BowTieBoundarySnapshot;
    TestTrue(
        TEXT("An unequal-lobe bow-tie source face falls back to its authored triangles"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BowTieBoundarySection},
            100.0f,
            3,
            BowTieBoundarySnapshot,
            ValidationError));
    TestEqual(
        TEXT("The self-intersecting recovered loop is not committed as one polygon"),
        BowTieBoundarySnapshot.RecoveredSourcePolygonCount,
        0);
    TestEqual(
        TEXT("Both unequal-lobe bow-tie triangles remain representable fallbacks"),
        BowTieBoundarySnapshot.SourceTriangleFallbackPolygonCount,
        2);
    TestEqual(
        TEXT("The unequal-lobe bow-tie fallback retains both authored triangles"),
        BowTieBoundarySnapshot.Polygons.Num(),
        2);
    TestTrue(
        TEXT("The unequal-lobe bow-tie fallback passes the full topology validator"),
        ValidateRedFactionUnrealGeoTopologySnapshot(BowTieBoundarySnapshot, ValidationError));

    FUnrealGeoTopologySnapshot RepeatedBowTieBoundarySnapshot;
    TestTrue(
        TEXT("The unequal-lobe bow-tie fallback rebuilds at a later generation"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BowTieBoundarySection},
            100.0f,
            12,
            RepeatedBowTieBoundarySnapshot,
            ValidationError));
    TestEqual(
        TEXT("The unequal-lobe bow-tie fallback hash is generation-independent"),
        RepeatedBowTieBoundarySnapshot.TopologyHash,
        BowTieBoundarySnapshot.TopologyHash);

    FRedFactionMeshSection CollapsedTriangleSection = SubGridBoundarySection;
    CollapsedTriangleSection.Positions.SetNum(3);
    CollapsedTriangleSection.Indices = {0, 1, 2};
    CollapsedTriangleSection.TriangleSourceFaceIndices = {13};
    CollapsedTriangleSection.TriangleSourceNormals = {FVector::UpVector};
    CollapsedTriangleSection.TrianglePortalValues = {0};
    CollapsedTriangleSection.TriangleProvenance = {
        ERedFactionSurfaceProvenance::OriginalWorld
    };
    TestFalse(
        TEXT("The shared source-polygon coverage predicate rejects a snap-degenerate triangle"),
        IsRedFactionUnrealGeoSourcePolygonRepresentable(
            CollapsedTriangleSection.Positions));
    TestTrue(
        TEXT("The shared source-polygon coverage predicate accepts an ordinary authored face"),
        IsRedFactionUnrealGeoSourcePolygonRepresentable(
            LeftSection.Positions));
    FUnrealGeoTopologySnapshot CollapsedTriangleSnapshot;
    TestTrue(
        TEXT("A source triangle with no representable snapped area is safely omitted"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {CollapsedTriangleSection},
            100.0f,
            2,
            CollapsedTriangleSnapshot,
            ValidationError));
    TestEqual(
        TEXT("The omitted snap-degenerate triangle contributes no topology polygon"),
        CollapsedTriangleSnapshot.Polygons.Num(),
        0);
    TestEqual(
        TEXT("The omitted snap-degenerate triangle leaves no orphan topology vertex"),
        CollapsedTriangleSnapshot.Vertices.Num(),
        0);
    TestTrue(
        TEXT("A snapshot containing only omitted triangles is still internally valid"),
        ValidateRedFactionUnrealGeoTopologySnapshot(CollapsedTriangleSnapshot, ValidationError));

    FUnrealGeoTopologySnapshot RepeatedCollapsedTriangleSnapshot;
    TestTrue(
        TEXT("Omitting the same snap-degenerate triangle remains deterministic"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {CollapsedTriangleSection},
            100.0f,
            9,
            RepeatedCollapsedTriangleSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Omitted triangles do not perturb the deterministic topology hash"),
        RepeatedCollapsedTriangleSnapshot.TopologyHash,
        CollapsedTriangleSnapshot.TopologyHash);

    FUnrealGeoTopologySnapshot RepeatedSnapshot;
    TestTrue(
        TEXT("The same topology can be rebuilt at a later generation"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {LeftSection, RightSection},
            100.0f,
            9,
            RepeatedSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Topology content hash is independent of transaction generation"),
        RepeatedSnapshot.TopologyHash,
        Snapshot.TopologyHash);

    RightSection.Positions[1].X += 10.0;
    FUnrealGeoTopologySnapshot MutatedSnapshot;
    TestTrue(
        TEXT("A finite topology mutation still builds"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {LeftSection, RightSection},
            100.0f,
            2,
            MutatedSnapshot,
            ValidationError));
    TestNotEqual(
        TEXT("A topology mutation changes the deterministic content hash"),
        MutatedSnapshot.TopologyHash,
        Snapshot.TopologyHash);

    FUnrealGeoTopologyDelta TopologyDelta;
    TestTrue(
        TEXT("A bounded one-generation topology mutation is accepted"),
        BuildRedFactionUnrealGeoTopologyDelta(
            Snapshot,
            MutatedSnapshot,
            FBox(FVector(190.0, -10.0, -10.0), FVector(215.0, 110.0, 10.0)),
            0.1f,
            TopologyDelta,
            ValidationError));
    TestEqual(TEXT("The changed polygon has one prior identity"), TopologyDelta.RemovedPolygonCount, 1);
    TestEqual(TEXT("The changed polygon has one staged identity"), TopologyDelta.AddedPolygonCount, 1);
    TestEqual(TEXT("The untouched RF polygon retains its identity"), TopologyDelta.RetainedPolygonCount, 1);
    TestEqual(TEXT("The owner and seam ghost cells are both dirty"), TopologyDelta.DirtyCells.Num(), 2);
    TestFalse(
        TEXT("A topology mutation outside the declared cutter bounds is rejected"),
        BuildRedFactionUnrealGeoTopologyDelta(
            Snapshot,
            MutatedSnapshot,
            FBox(FVector(900.0), FVector(1100.0)),
            0.1f,
            TopologyDelta,
            ValidationError));

    FRedFactionMeshSection LargeSourceFace = BuildQuadSection(
        {
            FVector(0.0, 0.0, 0.0),
            FVector(1000.0, 0.0, 0.0),
            FVector(1000.0, 100.0, 0.0),
            FVector(0.0, 100.0, 0.0)
        },
        55,
        TEXT("earth01.tga"));
    FRedFactionMeshSection FragmentedSourceFace;
    FragmentedSourceFace.TextureName = LargeSourceFace.TextureName;
    FragmentedSourceFace.SourceRoomIndex = LargeSourceFace.SourceRoomIndex;
    FragmentedSourceFace.SourceRoomId = LargeSourceFace.SourceRoomId;
    FragmentedSourceFace.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(400.0, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0),
        FVector(650.0, 0.0, 0.0),
        FVector(1000.0, 0.0, 0.0),
        FVector(1000.0, 100.0, 0.0)
    };
    FragmentedSourceFace.Indices = {0, 1, 2, 3, 4, 5};
    FragmentedSourceFace.Normals.Init(FVector::UpVector, FragmentedSourceFace.Positions.Num());
    FragmentedSourceFace.TriangleSourceFaceIndices.Init(55, 2);
    FragmentedSourceFace.TriangleSourceNormals.Init(FVector::UpVector, 2);
    FragmentedSourceFace.TrianglePortalValues.Init(0, 2);
    FragmentedSourceFace.TriangleProvenance.Init(ERedFactionSurfaceProvenance::OriginalWorld, 2);

    FUnrealGeoTopologySnapshot LargeSourceSnapshot;
    FUnrealGeoTopologySnapshot FragmentedSourceSnapshot;
    TestTrue(
        TEXT("The large source face builds before fragmentation"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {LargeSourceFace},
            100.0f,
            20,
            LargeSourceSnapshot,
            ValidationError));
    TestTrue(
        TEXT("Disconnected retained source fragments build as triangle fallbacks"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {FragmentedSourceFace},
            100.0f,
            21,
            FragmentedSourceSnapshot,
            ValidationError));
    FRedFactionMeshSection RenderRewoundFragmentedSourceFace =
        FragmentedSourceFace;
    for (int32 TriangleBaseIndex = 0;
         TriangleBaseIndex + 2 <
             RenderRewoundFragmentedSourceFace.Indices.Num();
         TriangleBaseIndex += 3)
    {
        Swap(
            RenderRewoundFragmentedSourceFace.Indices[TriangleBaseIndex + 1],
            RenderRewoundFragmentedSourceFace.Indices[TriangleBaseIndex + 2]);
    }
    FUnrealGeoTopologySnapshot RenderRewoundFragmentedSourceSnapshot;
    TestTrue(
        TEXT("Render-rewound RF fragments canonicalize to valid solid-oriented topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {RenderRewoundFragmentedSourceFace},
            100.0f,
            21,
            RenderRewoundFragmentedSourceSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Render winding does not change the authoritative RF topology hash"),
        RenderRewoundFragmentedSourceSnapshot.TopologyHash,
        FragmentedSourceSnapshot.TopologyHash);
    const FBox SourceFaceCutBounds(
        FVector(450.0, -10.0, -10.0),
        FVector(550.0, 110.0, 10.0));
    TestTrue(
        TEXT("Far retained fragments are admitted through the affected RF source-face lineage"),
        BuildRedFactionUnrealGeoTopologyDelta(
            LargeSourceSnapshot,
            FragmentedSourceSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    FragmentedSourceFace.TriangleSourceFaceIndices[1] = 56;
    TestTrue(
        TEXT("The unrelated far fragment still builds as valid standalone topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {FragmentedSourceFace},
            100.0f,
            21,
            FragmentedSourceSnapshot,
            ValidationError));
    TestFalse(
        TEXT("An unrelated RF face cannot escape the declared cutter bounds"),
        BuildRedFactionUnrealGeoTopologyDelta(
            LargeSourceSnapshot,
            FragmentedSourceSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    FRedFactionMeshSection GeneratedFacet = LargeSourceFace;
    GeneratedFacet.Indices = {0, 1, 3};
    GeneratedFacet.TriangleSourceFaceIndices = {INDEX_NONE};
    GeneratedFacet.TriangleSourceNormals = {FVector::UpVector};
    GeneratedFacet.TrianglePortalValues = {0};
    GeneratedFacet.TriangleProvenance = {ERedFactionSurfaceProvenance::GeneratedCutter};
    GeneratedFacet.TriangleUnrealGeoPipelines = {EUnrealGeoDestructionPipeline::Original};
    GeneratedFacet.TriangleUnrealGeoOperationSequences = {7};
    GeneratedFacet.bUnrealGeoInteriorSurface = true;
    FRedFactionMeshSection FragmentedGeneratedFacet = FragmentedSourceFace;
    FragmentedGeneratedFacet.TriangleSourceFaceIndices.Init(INDEX_NONE, 2);
    FragmentedGeneratedFacet.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::GeneratedCutter,
        2);
    FragmentedGeneratedFacet.TriangleUnrealGeoPipelines.Init(
        EUnrealGeoDestructionPipeline::Original,
        2);
    FragmentedGeneratedFacet.TriangleUnrealGeoOperationSequences.Init(7, 2);
    FragmentedGeneratedFacet.bUnrealGeoInteriorSurface = true;
    FUnrealGeoTopologySnapshot GeneratedFacetSnapshot;
    FUnrealGeoTopologySnapshot FragmentedGeneratedFacetSnapshot;
    TestTrue(
        TEXT("The prior generated cutter facet builds"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {GeneratedFacet},
            100.0f,
            30,
            GeneratedFacetSnapshot,
            ValidationError));
    TestTrue(
        TEXT("Generated topology retains its immutable Original operation identity"),
        GeneratedFacetSnapshot.Polygons.Num() == 1 &&
            GeneratedFacetSnapshot.Polygons[0].Pipeline == EUnrealGeoDestructionPipeline::Original &&
            GeneratedFacetSnapshot.Polygons[0].SourceOperationSequence == 7);
    FRedFactionMeshSection UnrealGeneratedFacet = GeneratedFacet;
    UnrealGeneratedFacet.TriangleUnrealGeoPipelines[0] = EUnrealGeoDestructionPipeline::Unreal;
    FUnrealGeoTopologySnapshot UnrealGeneratedFacetSnapshot;
    TestTrue(
        TEXT("The same facet authored by Unreal builds independently"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {UnrealGeneratedFacet},
            100.0f,
            30,
            UnrealGeneratedFacetSnapshot,
            ValidationError));
    TestNotEqual(
        TEXT("Pipeline provenance participates in the deterministic topology hash"),
        GeneratedFacetSnapshot.TopologyHash,
        UnrealGeneratedFacetSnapshot.TopologyHash);

    FRedFactionMeshSection StagedGeneratedSiblings;
    StagedGeneratedSiblings.TextureName = GeneratedFacet.TextureName;
    StagedGeneratedSiblings.SourceRoomIndex = GeneratedFacet.SourceRoomIndex;
    StagedGeneratedSiblings.SourceRoomId = GeneratedFacet.SourceRoomId;
    StagedGeneratedSiblings.Positions = {
        FVector(475.0, 10.0, 0.0),
        FVector(525.0, 10.0, 0.0),
        FVector(500.0, 90.0, 0.0),
        FVector(1500.0, 10.0, 0.0),
        FVector(1550.0, 10.0, 0.0),
        FVector(1525.0, 90.0, 0.0)
    };
    StagedGeneratedSiblings.Indices = {0, 1, 2, 3, 4, 5};
    StagedGeneratedSiblings.Normals.Init(
        FVector::UpVector,
        StagedGeneratedSiblings.Positions.Num());
    StagedGeneratedSiblings.TriangleSourceFaceIndices.Init(INDEX_NONE, 2);
    StagedGeneratedSiblings.TriangleSourceNormals.Init(FVector::UpVector, 2);
    StagedGeneratedSiblings.TrianglePortalValues.Init(0, 2);
    StagedGeneratedSiblings.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::GeneratedCutter,
        2);
    StagedGeneratedSiblings.TriangleUnrealGeoPipelines.Init(
        EUnrealGeoDestructionPipeline::Original,
        2);
    StagedGeneratedSiblings.TriangleUnrealGeoOperationSequences.Init(8, 2);
    StagedGeneratedSiblings.bUnrealGeoInteriorSurface = true;
    FUnrealGeoTopologySnapshot StagedGeneratedSiblingSnapshot;
    TestTrue(
        TEXT("An in-bounds and an out-of-bounds staged generated sibling build independently"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {GeneratedFacet, StagedGeneratedSiblings},
            100.0f,
            31,
            StagedGeneratedSiblingSnapshot,
            ValidationError));
    TestFalse(
        TEXT("An in-bounds staged polygon cannot grant lineage to a new out-of-bounds sibling"),
        BuildRedFactionUnrealGeoTopologyDelta(
            GeneratedFacetSnapshot,
            StagedGeneratedSiblingSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    TestTrue(
        TEXT("Retained generated cutter fragments build"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {FragmentedGeneratedFacet},
            100.0f,
            31,
            FragmentedGeneratedFacetSnapshot,
            ValidationError));
    TestTrue(
        TEXT("Generated fragments retain bounded section lineage after overlapping cuts"),
        BuildRedFactionUnrealGeoTopologyDelta(
            GeneratedFacetSnapshot,
            FragmentedGeneratedFacetSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    FRedFactionMeshSection PipelineReownedGeneratedFacet = FragmentedGeneratedFacet;
    PipelineReownedGeneratedFacet.TriangleUnrealGeoPipelines[1] =
        EUnrealGeoDestructionPipeline::Unreal;
    FUnrealGeoTopologySnapshot PipelineReownedGeneratedFacetSnapshot;
    TestTrue(
        TEXT("A far retained fragment with rewritten pipeline ownership builds independently"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {PipelineReownedGeneratedFacet},
            100.0f,
            31,
            PipelineReownedGeneratedFacetSnapshot,
            ValidationError));
    TestFalse(
        TEXT("A far retained generated fragment cannot borrow lineage across pipelines"),
        BuildRedFactionUnrealGeoTopologyDelta(
            GeneratedFacetSnapshot,
            PipelineReownedGeneratedFacetSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    FRedFactionMeshSection SequenceReownedGeneratedFacet = FragmentedGeneratedFacet;
    SequenceReownedGeneratedFacet.TriangleUnrealGeoOperationSequences[1] = 8;
    FUnrealGeoTopologySnapshot SequenceReownedGeneratedFacetSnapshot;
    TestTrue(
        TEXT("A far retained fragment with rewritten operation ownership builds independently"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {SequenceReownedGeneratedFacet},
            100.0f,
            31,
            SequenceReownedGeneratedFacetSnapshot,
            ValidationError));
    TestFalse(
        TEXT("A far retained generated fragment cannot borrow another operation's lineage"),
        BuildRedFactionUnrealGeoTopologyDelta(
            GeneratedFacetSnapshot,
            SequenceReownedGeneratedFacetSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    FragmentedGeneratedFacet.TriangleProvenance[1] = ERedFactionSurfaceProvenance::GeneratedRepair;
    TestTrue(
        TEXT("The unrelated repair fragment builds independently"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {FragmentedGeneratedFacet},
            100.0f,
            31,
            FragmentedGeneratedFacetSnapshot,
            ValidationError));
    TestFalse(
        TEXT("A generated repair cannot borrow cutter-facet lineage outside the cut"),
        BuildRedFactionUnrealGeoTopologyDelta(
            GeneratedFacetSnapshot,
            FragmentedGeneratedFacetSnapshot,
            SourceFaceCutBounds,
            0.1f,
            TopologyDelta,
            ValidationError));

    const auto BuildSegmentedWorldSeam = [](const bool bReverseTriangleOrder)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("rock03.tga");
        Section.SourceRoomIndex = 8;
        Section.SourceRoomId = 80;
        Section.Positions = {
            FVector(100.0, 0.0, 0.0),
            FVector(60.0, -0.01, 0.0),
            FVector(80.0, -40.0, 0.0),
            FVector(60.0, -0.01, 0.0),
            FVector(25.0, 0.0, 0.0),
            FVector(42.0, -40.0, 0.0),
            FVector(25.0, 0.0, 0.0),
            FVector(0.0, 0.0, 0.0),
            FVector(12.0, -40.0, 0.0)
        };
        Section.Indices = bReverseTriangleOrder
            ? TArray<int32>({6, 7, 8, 3, 4, 5, 0, 1, 2})
            : TArray<int32>({0, 1, 2, 3, 4, 5, 6, 7, 8});
        Section.Normals.Init(FVector::UpVector, Section.Positions.Num());
        Section.TriangleSourceFaceIndices = bReverseTriangleOrder
            ? TArray<int32>({303, 302, 301})
            : TArray<int32>({301, 302, 303});
        Section.TriangleSourceNormals.Init(FVector::UpVector, 3);
        Section.TrianglePortalValues.Init(0, 3);
        Section.TriangleProvenance.Init(
            ERedFactionSurfaceProvenance::OriginalWorld,
            3);
        return Section;
    };
    FRedFactionMeshSection LongCutterSeam;
    LongCutterSeam.TextureName = TEXT("geo01.tga");
    LongCutterSeam.SourceRoomIndex = 8;
    LongCutterSeam.SourceRoomId = 80;
    LongCutterSeam.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(50.0, 50.0, 0.0)
    };
    LongCutterSeam.Indices = {0, 1, 2};
    LongCutterSeam.Normals.Init(FVector::UpVector, 3);
    LongCutterSeam.TriangleSourceFaceIndices = {INDEX_NONE};
    LongCutterSeam.TriangleSourceNormals = {FVector::UpVector};
    LongCutterSeam.TrianglePortalValues = {0};
    LongCutterSeam.TriangleProvenance = {
        ERedFactionSurfaceProvenance::GeneratedCutter};
    LongCutterSeam.TriangleUnrealGeoPipelines = {
        EUnrealGeoDestructionPipeline::Original};
    LongCutterSeam.TriangleUnrealGeoOperationSequences = {9};
    LongCutterSeam.bUnrealGeoInteriorSurface = true;

    FTopologyBoundaryHalfEdge ThresholdEdgeA;
    ThresholdEdgeA.Origin = FVector(0.0, 0.0, 0.0);
    ThresholdEdgeA.Destination = FVector(100.0, 0.0, 0.0);
    ThresholdEdgeA.Direction = FVector::ForwardVector;
    ThresholdEdgeA.Length = 100.0;
    FTopologyBoundaryHalfEdge ThresholdEdgeB;
    ThresholdEdgeB.Origin = FVector(100.0, 0.02, 0.0);
    ThresholdEdgeB.Destination = FVector(0.0, 0.02, 0.0);
    ThresholdEdgeB.Direction = -FVector::ForwardVector;
    ThresholdEdgeB.Length = 100.0;
    TestFalse(
        TEXT("Parallel seams separated by two snap-grid units are not conformed"),
        DoOppositeTopologyBoundaryEdgesOverlapCollinearly(
            ThresholdEdgeA,
            ThresholdEdgeB));

    FTopologyBoundaryHalfEdge ShortGeneratedEdge;
    ShortGeneratedEdge.Origin = FVector(0.0, 0.0, 0.0);
    ShortGeneratedEdge.Destination = FVector(0.06, 0.0, 0.0);
    ShortGeneratedEdge.Direction = FVector::ForwardVector;
    ShortGeneratedEdge.Length = 0.06;
    FTopologyBoundaryHalfEdge ShortRetainedSegment;
    ShortRetainedSegment.Origin = FVector(0.06, 0.0, 0.0);
    ShortRetainedSegment.Destination = FVector(0.02, 0.0, 0.0);
    ShortRetainedSegment.Direction = -FVector::ForwardVector;
    ShortRetainedSegment.Length = 0.04;
    TestTrue(
        TEXT("Generated lateral tolerance does not suppress a short valid seam interval"),
        DoOppositeTopologyBoundaryEdgesOverlapCollinearly(
            ShortGeneratedEdge,
            ShortRetainedSegment,
            GeneratedTopologyEdgeConformanceTolerance));

    const auto CountTwinnedGeneratedSeamEdges = [](
        const FUnrealGeoTopologySnapshot& SeamSnapshot)
    {
        int32 TwinnedGeneratedSeamEdgeCount = 0;
        for (int32 PolygonIndex = 0;
             PolygonIndex < SeamSnapshot.Polygons.Num();
             ++PolygonIndex)
        {
            const FUnrealGeoTopologyPolygon& Polygon =
                SeamSnapshot.Polygons[PolygonIndex];
            if (Polygon.Provenance != ERedFactionSurfaceProvenance::GeneratedCutter)
            {
                continue;
            }
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    SeamSnapshot.HalfEdges[HalfEdgeIndex];
                const int32 DestinationVertexIndex =
                    SeamSnapshot.HalfEdges[
                        HalfEdge.NextHalfEdgeIndex].OriginVertexIndex;
                const FVector& Origin =
                    SeamSnapshot.Vertices[HalfEdge.OriginVertexIndex].Position;
                const FVector& Destination =
                    SeamSnapshot.Vertices[DestinationVertexIndex].Position;
                if (FMath::Abs(Origin.Y) <= TopologyEdgeConformanceTolerance &&
                    FMath::Abs(Destination.Y) <= TopologyEdgeConformanceTolerance &&
                    SeamSnapshot.HalfEdges.IsValidIndex(
                        HalfEdge.TwinHalfEdgeIndex))
                {
                    const FUnrealGeoTopologyHalfEdge& Twin =
                        SeamSnapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex];
                    if (SeamSnapshot.Polygons.IsValidIndex(Twin.PolygonIndex) &&
                        SeamSnapshot.Polygons[Twin.PolygonIndex].Provenance ==
                            ERedFactionSurfaceProvenance::OriginalWorld &&
                        Twin.TwinHalfEdgeIndex == HalfEdgeIndex)
                    {
                        ++TwinnedGeneratedSeamEdgeCount;
                    }
                }
                HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
            }
        }
        return TwinnedGeneratedSeamEdgeCount;
    };

    FUnrealGeoTopologySnapshot SegmentedSeamSnapshot;
    TestTrue(
        TEXT("A long cutter edge and three reverse retained subedges build conforming topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildSegmentedWorldSeam(false), LongCutterSeam},
            100.0f,
            40,
            SegmentedSeamSnapshot,
            ValidationError));
    TestEqual(
        TEXT("The cutter seam is partitioned into three genuine reciprocal world twins"),
        CountTwinnedGeneratedSeamEdges(SegmentedSeamSnapshot),
        3);
    TestEqual(
        TEXT("Only the eight exterior fixture edges remain boundary after conformance"),
        SegmentedSeamSnapshot.BoundaryEdgeCount,
        8);
    TestEqual(
        TEXT("Conforming the cutter seam does not create a non-manifold edge"),
        SegmentedSeamSnapshot.NonManifoldEdgeCount,
        0);
    TestEqual(
        TEXT("Conforming the cutter seam preserves opposite seam winding"),
        SegmentedSeamSnapshot.OrientationConflictEdgeCount,
        0);
    const FUnrealGeoTopologyPolygon* ConformedLongCutterPolygon =
        SegmentedSeamSnapshot.Polygons.FindByPredicate(
            [](const FUnrealGeoTopologyPolygon& Polygon)
            {
                return Polygon.Provenance ==
                    ERedFactionSurfaceProvenance::GeneratedCutter;
            });
    TestTrue(
        TEXT("Conformed polygon bounds include the one-grid-unit inserted breakpoint"),
        ConformedLongCutterPolygon &&
            ConformedLongCutterPolygon->Bounds.Min.Y <= -0.009);

    FRedFactionMeshSection SegmentedCutterSeam = BuildSegmentedWorldSeam(false);
    SegmentedCutterSeam.TextureName = LongCutterSeam.TextureName;
    SegmentedCutterSeam.TriangleSourceFaceIndices.Init(INDEX_NONE, 3);
    SegmentedCutterSeam.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::GeneratedCutter,
        3);
    SegmentedCutterSeam.TriangleUnrealGeoPipelines.Init(
        EUnrealGeoDestructionPipeline::Original,
        3);
    SegmentedCutterSeam.TriangleUnrealGeoOperationSequences.Init(10, 3);
    SegmentedCutterSeam.bUnrealGeoInteriorSurface = true;
    FRedFactionMeshSection LongWorldSeam = LongCutterSeam;
    LongWorldSeam.TextureName = TEXT("rock03.tga");
    LongWorldSeam.TriangleSourceFaceIndices = {304};
    LongWorldSeam.TriangleProvenance = {
        ERedFactionSurfaceProvenance::OriginalWorld};
    LongWorldSeam.TriangleUnrealGeoPipelines.Reset();
    LongWorldSeam.TriangleUnrealGeoOperationSequences.Reset();
    LongWorldSeam.bUnrealGeoInteriorSurface = false;
    FUnrealGeoTopologySnapshot RetainedSegmentedSeamSnapshot;
    FUnrealGeoTopologySnapshot RepeatedRetainedSegmentedSeamSnapshot;
    TestTrue(
        TEXT("An RF retained-face fan T-junction is canonically subdivided without a generated cutter"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildSegmentedWorldSeam(false), LongWorldSeam},
            100.0f,
            41,
            RetainedSegmentedSeamSnapshot,
            ValidationError));
    TestTrue(
        TEXT("Retained-face fan subdivision is repeatable"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildSegmentedWorldSeam(false), LongWorldSeam},
            100.0f,
            41,
            RepeatedRetainedSegmentedSeamSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Retained-face conformance leaves only eight exterior fixture edges"),
        RetainedSegmentedSeamSnapshot.BoundaryEdgeCount,
        8);
    TestEqual(
        TEXT("Retained-face conformance creates no non-manifold edge"),
        RetainedSegmentedSeamSnapshot.NonManifoldEdgeCount,
        0);
    TestEqual(
        TEXT("Retained-face conformance preserves opposite seam winding"),
        RetainedSegmentedSeamSnapshot.OrientationConflictEdgeCount,
        0);
    TestEqual(
        TEXT("Retained-face conformance has a deterministic topology hash"),
        RepeatedRetainedSegmentedSeamSnapshot.TopologyHash,
        RetainedSegmentedSeamSnapshot.TopologyHash);

    FUnrealGeoTopologySnapshot InverseSegmentedSeamSnapshot;
    TestTrue(
        TEXT("Three cutter subedges and one reverse long world edge build conforming topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {LongWorldSeam, SegmentedCutterSeam},
            100.0f,
            41,
            InverseSegmentedSeamSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Inverse segmentation creates three genuine reciprocal cutter/world twins"),
        CountTwinnedGeneratedSeamEdges(InverseSegmentedSeamSnapshot),
        3);
    TestEqual(
        TEXT("Inverse segmentation also leaves only eight exterior boundary edges"),
        InverseSegmentedSeamSnapshot.BoundaryEdgeCount,
        8);
    TestEqual(
        TEXT("Inverse segmentation does not create a non-manifold edge"),
        InverseSegmentedSeamSnapshot.NonManifoldEdgeCount,
        0);
    TestEqual(
        TEXT("Inverse segmentation preserves opposite seam winding"),
        InverseSegmentedSeamSnapshot.OrientationConflictEdgeCount,
        0);

    FUnrealGeoTopologySnapshot ReverseSegmentedSeamSnapshot;
    FUnrealGeoTopologySnapshot RepeatedReverseSegmentedSeamSnapshot;
    TestTrue(
        TEXT("Reverse retained-triangle input ordering also builds conforming topology"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildSegmentedWorldSeam(true), LongCutterSeam},
            100.0f,
            40,
            ReverseSegmentedSeamSnapshot,
            ValidationError));
    TestTrue(
        TEXT("Reverse retained-triangle input ordering remains repeatable"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildSegmentedWorldSeam(true), LongCutterSeam},
            100.0f,
            40,
            RepeatedReverseSegmentedSeamSnapshot,
            ValidationError));
    TestEqual(
        TEXT("Reverse input ordering retains all three reciprocal seam twins"),
        CountTwinnedGeneratedSeamEdges(ReverseSegmentedSeamSnapshot),
        3);
    TestEqual(
        TEXT("Reverse input ordering leaves only eight exterior boundary edges"),
        ReverseSegmentedSeamSnapshot.BoundaryEdgeCount,
        8);
    TestEqual(
        TEXT("Reverse input ordering has a deterministic conformed topology hash"),
        RepeatedReverseSegmentedSeamSnapshot.TopologyHash,
        ReverseSegmentedSeamSnapshot.TopologyHash);

    const int32 TwinnedHalfEdgeIndex = Snapshot.HalfEdges.IndexOfByPredicate(
        [](const FUnrealGeoTopologyHalfEdge& HalfEdge)
        {
            return HalfEdge.TwinHalfEdgeIndex != INDEX_NONE;
        });
    TestTrue(TEXT("The fixture contains a seam twin to corrupt"), TwinnedHalfEdgeIndex != INDEX_NONE);
    if (TwinnedHalfEdgeIndex != INDEX_NONE)
    {
        Snapshot.HalfEdges[TwinnedHalfEdgeIndex].TwinHalfEdgeIndex = INDEX_NONE;
        TestFalse(
            TEXT("A non-reciprocal half-edge mutation is rejected"),
            ValidateRedFactionUnrealGeoTopologySnapshot(Snapshot, ValidationError));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoTopologyConnectedComponentsTest,
    "UnrealRed.UnrealGeo.Topology.ConnectedComponents",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoTopologyConnectedComponentsTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);

    const auto AppendFace = [](
        FRedFactionMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal,
        const int32 SourceFaceIndex,
        const bool bReverse)
    {
        const int32 BaseVertex = Section.Positions.Num();
        if (bReverse)
        {
            Section.Positions.Append({A, D, C, B});
            Section.Normals.Append({-Normal, -Normal, -Normal, -Normal});
        }
        else
        {
            Section.Positions.Append({A, B, C, D});
            Section.Normals.Append({Normal, Normal, Normal, Normal});
        }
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
        Section.TriangleSourceFaceIndices.Append({
            SourceFaceIndex,
            SourceFaceIndex,
        });
        Section.TriangleSourceNormals.Append({
            bReverse ? -Normal : Normal,
            bReverse ? -Normal : Normal,
        });
        Section.TrianglePortalValues.Append({0, 0});
        Section.TriangleSourceFaceFlags.Append({0, 0});
        Section.TriangleProvenance.Append({
            ERedFactionSurfaceProvenance::OriginalWorld,
            ERedFactionSurfaceProvenance::OriginalWorld,
        });
    };

    const auto BuildCubeSection = [&AppendFace](
        const FVector& Center,
        const int32 FirstSourceFaceIndex,
        const bool bReverse)
    {
        const FVector Minimum = Center - FVector(10.0);
        const FVector Maximum = Center + FVector(10.0);
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("rck_component_test.tga");
        Section.SourceRoomIndex = 4;
        Section.SourceRoomId = 40;
        AppendFace(
            Section,
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector::ForwardVector,
            FirstSourceFaceIndex + 0,
            bReverse);
        AppendFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            -FVector::ForwardVector,
            FirstSourceFaceIndex + 1,
            bReverse);
        AppendFace(
            Section,
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector::RightVector,
            FirstSourceFaceIndex + 2,
            bReverse);
        AppendFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            -FVector::RightVector,
            FirstSourceFaceIndex + 3,
            bReverse);
        AppendFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Minimum.Y, Maximum.Z),
            FVector(Maximum.X, Maximum.Y, Maximum.Z),
            FVector(Minimum.X, Maximum.Y, Maximum.Z),
            FVector::UpVector,
            FirstSourceFaceIndex + 4,
            bReverse);
        AppendFace(
            Section,
            FVector(Minimum.X, Minimum.Y, Minimum.Z),
            FVector(Minimum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Maximum.Y, Minimum.Z),
            FVector(Maximum.X, Minimum.Y, Minimum.Z),
            -FVector::UpVector,
            FirstSourceFaceIndex + 5,
            bReverse);
        return Section;
    };

    FString Error;
    FUnrealGeoTopologySnapshot ClosedSnapshot;
    const TArray<FRedFactionMeshSection> ClosedSections = {
        BuildCubeSection(FVector(-50.0, 0.0, 0.0), 100, false),
        BuildCubeSection(FVector(50.0, 0.0, 0.0), 200, false),
    };
    if (!TestTrue(
            TEXT("Two disconnected RF solids build one valid topology snapshot"),
            BuildRedFactionUnrealGeoTopologySnapshot(
                ClosedSections,
                100.0f,
                1,
                ClosedSnapshot,
                Error)))
    {
        AddError(Error);
        return false;
    }

    TArray<FUnrealGeoTopologyComponent> ClosedComponents;
    if (!TestTrue(
            TEXT("The validated topology flood-fills disconnected solids"),
            BuildRedFactionUnrealGeoTopologyComponents(
                ClosedSnapshot,
                ClosedComponents,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(
        TEXT("Two disconnected cubes produce two components"),
        ClosedComponents.Num(),
        2);
    for (const FUnrealGeoTopologyComponent& Component : ClosedComponents)
    {
        TestTrue(TEXT("Each cube component is closed"), Component.bClosed);
        TestEqual(
            TEXT("A closed cube has no unpaired half-edges"),
            Component.UnpairedHalfEdgeCount,
            0);
        TestEqual(
            TEXT("Each recovered cube has six polygon faces"),
            Component.PolygonIndices.Num(),
            6);
        TestTrue(
            TEXT("Each cube has exact surface area"),
            FMath::IsNearlyEqual(
                Component.SurfaceAreaSquareCentimeters,
                2400.0,
                0.001));
        TestTrue(
            TEXT("Each outward cube has exact positive signed volume"),
            FMath::IsNearlyEqual(
                Component.SignedVolumeCubicCentimeters,
                8000.0,
                0.001));
    }

    FUnrealGeoRfTerrainClassification ClosedRfClassification;
    TestTrue(
        TEXT("RF terrain classification accepts disconnected closed solids"),
        BuildRedFactionUnrealGeoTerrainComponentClassification(
            ClosedSnapshot,
            ClosedRfClassification,
            Error));
    TestEqual(
        TEXT("RF shared-vertex classification finds both disconnected cubes"),
        ClosedRfClassification.Components.Num(),
        2);
    TestEqual(
        TEXT("RF's strict greater-than comparison retains the first equal component"),
        ClosedRfClassification.LargestTerrainComponentIndex,
        0);
    TestEqual(
        TEXT("RF shell validation accepts the smaller closed cube"),
        ClosedRfClassification.AcceptedDetachedComponentCount,
        1);
    if (ClosedRfClassification.Components.Num() == 2)
    {
        TestTrue(
            TEXT("The first equal cube remains terrain"),
            ClosedRfClassification.Components[0].bLargestTerrainComponent);
        TestFalse(
            TEXT("The retained terrain component is never an extracted candidate"),
            ClosedRfClassification.Components[0].bAcceptedDetachedCandidate);
        TestTrue(
            TEXT("The second equal cube passes RF's outside-to-face shell ray"),
            ClosedRfClassification.Components[1].bPassesRfShellValidation);
        TestTrue(
            TEXT("The RF-detached closed cube remains Chaos-safe"),
            ClosedRfClassification.Components[1].bClosed);
    }

    FRedFactionMeshSection VertexTouchSection;
    VertexTouchSection.TextureName = TEXT("rck_vertex_touch_test.tga");
    VertexTouchSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(10.0, 0.0, 0.0),
        FVector(0.0, 10.0, 0.0),
        FVector(0.0, 0.0, 0.0),
        FVector(-10.0, 0.0, 0.0),
        FVector(0.0, -10.0, 0.0),
    };
    VertexTouchSection.Indices = {0, 1, 2, 3, 4, 5};
    VertexTouchSection.Normals.Init(FVector::UpVector, 6);
    VertexTouchSection.UV0.Init(FVector2D::ZeroVector, 6);
    VertexTouchSection.VertexColors.Init(FLinearColor::White, 6);
    VertexTouchSection.TriangleSourceFaceIndices = {250, 251};
    VertexTouchSection.TriangleSourceNormals.Init(FVector::UpVector, 2);
    VertexTouchSection.TrianglePortalValues = {0, 0};
    VertexTouchSection.TriangleSourceFaceFlags = {0, 0};
    VertexTouchSection.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        2);
    FUnrealGeoTopologySnapshot VertexTouchSnapshot;
    TestTrue(
        TEXT("Vertex-touching RF faces build a valid topology snapshot"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {VertexTouchSection},
            100.0f,
            1,
            VertexTouchSnapshot,
            Error));
    TArray<FUnrealGeoTopologyComponent> VertexTouchTopologyComponents;
    TestTrue(
        TEXT("Vertex-touching RF faces can be edge-classified"),
        BuildRedFactionUnrealGeoTopologyComponents(
            VertexTouchSnapshot,
            VertexTouchTopologyComponents,
            Error));
    TestEqual(
        TEXT("Chaos-safe reciprocal-edge classification keeps vertex-only faces separate"),
        VertexTouchTopologyComponents.Num(),
        2);
    FUnrealGeoRfTerrainClassification VertexTouchRfClassification;
    TestTrue(
        TEXT("Vertex-touching RF faces can be RF-classified"),
        BuildRedFactionUnrealGeoTerrainComponentClassification(
            VertexTouchSnapshot,
            VertexTouchRfClassification,
            Error));
    TestEqual(
        TEXT("RF flood-fill joins faces through a shared vertex"),
        VertexTouchRfClassification.Components.Num(),
        1);

    FRedFactionMeshSection EligibilitySection;
    EligibilitySection.TextureName = TEXT("rck_rf_eligibility_test.tga");
    for (int32 TriangleIndex = 0; TriangleIndex < 4; ++TriangleIndex)
    {
        const double BaseX = static_cast<double>(TriangleIndex) * 100.0;
        const int32 BaseVertex = EligibilitySection.Positions.Num();
        EligibilitySection.Positions.Append({
            FVector(BaseX, 0.0, 0.0),
            FVector(BaseX + 10.0, 0.0, 0.0),
            FVector(BaseX, 10.0, 0.0),
        });
        EligibilitySection.Indices.Append({
            BaseVertex,
            BaseVertex + 1,
            BaseVertex + 2,
        });
        EligibilitySection.Normals.Append({
            FVector::UpVector,
            FVector::UpVector,
            FVector::UpVector,
        });
        EligibilitySection.UV0.Append({
            FVector2D::ZeroVector,
            FVector2D::ZeroVector,
            FVector2D::ZeroVector,
        });
        EligibilitySection.VertexColors.Append({
            FLinearColor::White,
            FLinearColor::White,
            FLinearColor::White,
        });
        EligibilitySection.TriangleSourceFaceIndices.Add(600 + TriangleIndex);
        EligibilitySection.TriangleSourceNormals.Add(FVector::UpVector);
        EligibilitySection.TrianglePortalValues.Add(
            TriangleIndex == 3 ? 1 : 0);
        EligibilitySection.TriangleSourceFaceFlags.Add(
            TriangleIndex == 1 ? 0x04 :
            (TriangleIndex == 2 ? 0x08 : 0));
        EligibilitySection.TriangleProvenance.Add(
            ERedFactionSurfaceProvenance::OriginalWorld);
    }
    FUnrealGeoTopologySnapshot EligibilitySnapshot;
    TestTrue(
        TEXT("RF face-eligibility fixture builds a topology snapshot"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {EligibilitySection},
            100.0f,
            1,
            EligibilitySnapshot,
            Error));
    FUnrealGeoRfTerrainClassification EligibilityClassification;
    TestTrue(
        TEXT("RF face-eligibility fixture can be classified"),
        BuildRedFactionUnrealGeoTerrainComponentClassification(
            EligibilitySnapshot,
            EligibilityClassification,
            Error));
    TestEqual(
        TEXT("Only the unflagged non-portal face passes RF 0x00517CC0"),
        EligibilityClassification.EligiblePolygonCount,
        1);
    TestEqual(
        TEXT("RF bits 0x04/0x08 and a positive signed portal marker are excluded"),
        EligibilityClassification.IneligiblePolygonCount,
        3);

    FUnrealGeoTopologySnapshot RepeatedClosedSnapshot;
    TArray<FUnrealGeoTopologyComponent> RepeatedClosedComponents;
    TestTrue(
        TEXT("Repeated closed-solid topology construction succeeds"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            ClosedSections,
            100.0f,
            1,
            RepeatedClosedSnapshot,
            Error));
    TestTrue(
        TEXT("Repeated closed-solid component construction succeeds"),
        BuildRedFactionUnrealGeoTopologyComponents(
            RepeatedClosedSnapshot,
            RepeatedClosedComponents,
            Error));
    TestEqual(
        TEXT("Repeated construction preserves component count"),
        RepeatedClosedComponents.Num(),
        ClosedComponents.Num());
    for (int32 ComponentIndex = 0;
         ComponentIndex < ClosedComponents.Num() &&
            RepeatedClosedComponents.IsValidIndex(ComponentIndex);
         ++ComponentIndex)
    {
        TestTrue(
            TEXT("Stable identity orders repeated components deterministically"),
            RepeatedClosedComponents[ComponentIndex].MinimumStablePolygonId ==
                ClosedComponents[ComponentIndex].MinimumStablePolygonId);
        TestTrue(
            TEXT("Repeated components preserve exact polygon membership"),
            RepeatedClosedComponents[ComponentIndex].PolygonIndices ==
                ClosedComponents[ComponentIndex].PolygonIndices);
    }

    FUnrealGeoTopologySnapshot InwardSnapshot;
    TestTrue(
        TEXT("A consistently inward cube remains a valid topology graph"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {BuildCubeSection(FVector::ZeroVector, 300, true)},
            100.0f,
            1,
            InwardSnapshot,
            Error));
    TArray<FUnrealGeoTopologyComponent> InwardComponents;
    TestTrue(
        TEXT("The inward cube component can be classified"),
        BuildRedFactionUnrealGeoTopologyComponents(
            InwardSnapshot,
            InwardComponents,
            Error));
    TestEqual(TEXT("The inward cube is one component"), InwardComponents.Num(), 1);
    if (InwardComponents.Num() == 1)
    {
        TestTrue(TEXT("Consistent inward winding is still topologically closed"), InwardComponents[0].bClosed);
        TestTrue(
            TEXT("Signed volume distinguishes inward from extractable outward shells"),
            FMath::IsNearlyEqual(
                InwardComponents[0].SignedVolumeCubicCentimeters,
                -8000.0,
                0.001));
    }

    FRedFactionMeshSection OpenSection;
    OpenSection.TextureName = TEXT("rck_open_component_test.tga");
    OpenSection.SourceRoomIndex = 4;
    OpenSection.SourceRoomId = 40;
    AppendFace(
        OpenSection,
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 100.0, 0.0),
        FVector(0.0, 100.0, 0.0),
        FVector::UpVector,
        400,
        false);
    AppendFace(
        OpenSection,
        FVector(100.0, 0.0, 0.0),
        FVector(200.0, 0.0, 0.0),
        FVector(200.0, 100.0, 0.0),
        FVector(100.0, 100.0, 0.0),
        FVector::UpVector,
        401,
        false);
    FUnrealGeoTopologySnapshot OpenSnapshot;
    TestTrue(
        TEXT("Adjacent open wall faces build a valid topology graph"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {OpenSection},
            100.0f,
            1,
            OpenSnapshot,
            Error));
    TArray<FUnrealGeoTopologyComponent> OpenComponents;
    TestTrue(
        TEXT("Adjacent open wall faces can be classified"),
        BuildRedFactionUnrealGeoTopologyComponents(
            OpenSnapshot,
            OpenComponents,
            Error));
    TestEqual(TEXT("Adjacent wall faces remain one connected component"), OpenComponents.Num(), 1);
    if (OpenComponents.Num() == 1)
    {
        TestFalse(TEXT("A planar receiving surface cannot become detached debris"), OpenComponents[0].bClosed);
        TestEqual(
            TEXT("The two-quad wall exposes six exterior half-edges"),
            OpenComponents[0].UnpairedHalfEdgeCount,
            6);
        TestTrue(
            TEXT("The planar wall has no enclosed signed volume"),
            FMath::IsNearlyZero(
                OpenComponents[0].SignedVolumeCubicCentimeters,
                0.001));
    }

    FRedFactionMeshSection ConcaveSection;
    ConcaveSection.TextureName = TEXT("rck_concave_component_test.tga");
    ConcaveSection.SourceRoomIndex = 4;
    ConcaveSection.SourceRoomId = 40;
    ConcaveSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(100.0, 0.0, 0.0),
        FVector(100.0, 50.0, 0.0),
        FVector(50.0, 50.0, 0.0),
        FVector(50.0, 100.0, 0.0),
        FVector(0.0, 100.0, 0.0),
    };
    ConcaveSection.Indices = {
        0, 1, 3,
        1, 2, 3,
        0, 3, 5,
        3, 4, 5,
    };
    ConcaveSection.Normals.Init(FVector::UpVector, 6);
    ConcaveSection.UV0.Init(FVector2D::ZeroVector, 6);
    ConcaveSection.VertexColors.Init(FLinearColor::White, 6);
    ConcaveSection.TriangleSourceFaceIndices.Init(500, 4);
    ConcaveSection.TriangleSourceNormals.Init(FVector::UpVector, 4);
    ConcaveSection.TrianglePortalValues.Init(0, 4);
    ConcaveSection.TriangleSourceFaceFlags.Init(0, 4);
    ConcaveSection.TriangleProvenance.Init(
        ERedFactionSurfaceProvenance::OriginalWorld,
        4);
    FUnrealGeoTopologySnapshot ConcaveSnapshot;
    TestTrue(
        TEXT("A triangulated concave RF face recovers one topology polygon"),
        BuildRedFactionUnrealGeoTopologySnapshot(
            {ConcaveSection},
            100.0f,
            1,
            ConcaveSnapshot,
            Error));
    TArray<FUnrealGeoTopologyComponent> ConcaveComponents;
    TestTrue(
        TEXT("The concave RF face can be component-classified"),
        BuildRedFactionUnrealGeoTopologyComponents(
            ConcaveSnapshot,
            ConcaveComponents,
            Error));
    if (ConcaveComponents.Num() == 1)
    {
        TestTrue(
            TEXT("Concave polygon area does not overcount an exterior fan"),
            FMath::IsNearlyEqual(
                ConcaveComponents[0].SurfaceAreaSquareCentimeters,
                7500.0,
                0.001));
    }
    else
    {
        AddError(TEXT("The concave RF face did not remain one component."));
    }
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionTopologySourcePlaneNormalTest,
    "UnrealRed.UnrealGeo.TopologySourcePlaneNormal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionTopologySourcePlaneNormalTest::RunTest(const FString& Parameters)
{
    FRedFactionMeshSection Section;
    Section.Positions = {FVector(0,0,0), FVector(100,0,0), FVector(0,100,0)};
    Section.Indices = {0,1,2};
    Section.TriangleSourceFaceIndices = {17};
    Section.TriangleSourceNormals = {FVector(0,0,0.05f)};
    Section.TriangleProvenance = {ERedFactionSurfaceProvenance::OriginalWorld};
    FUnrealGeoTopologySnapshot Below;
    FString Error;
    if (!TestTrue(TEXT("Nonunit authored plane builds"),
        BuildRedFactionUnrealGeoTopologySnapshot({Section}, 100.0f, 1, Below, Error)) ||
        !TestEqual(TEXT("One source face retained"), Below.Polygons.Num(), 1))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Raw source Y survives unit topology normal construction"),
        Below.Polygons[0].RfPlaneNormalY, 0.05f);
    TestTrue(TEXT("Topology geometry still has the unit normal"),
        Below.Polygons[0].Normal.Equals(FVector::UpVector));

    Section.TriangleSourceNormals = {FVector(0,0,0.2f)};
    FUnrealGeoTopologySnapshot Above;
    if (!TestTrue(TEXT("Changed source plane builds"),
        BuildRedFactionUnrealGeoTopologySnapshot({Section}, 100.0f, 2, Above, Error)))
    {
        return false;
    }
    TestEqual(TEXT("Changed raw source plane is retained"), Above.Polygons[0].RfPlaneNormalY, 0.2f);
    TestTrue(TEXT("Only raw magnitude changes, unit normals remain equal"),
        Below.Polygons[0].Normal.Equals(Above.Polygons[0].Normal));
    TestNotEqual(TEXT("Source plane changes invalidate topology and shadow cache identity"),
        Below.TopologyHash, Above.TopologyHash);
    FUnrealGeoTopologyDelta Delta;
    TestTrue(TEXT("Raw-normal-only changes form a valid topology delta"),
        BuildRedFactionUnrealGeoTopologyDelta(Below, Above,
            FBox(FVector(-1,-1,-1), FVector(101,101,1)), 1.0f, Delta, Error));
    TestEqual(TEXT("Normal magnitude is metadata, not replacement geometry"),
        Delta.MetadataChangedPolygonCount, 1);
    TestEqual(TEXT("No polygon added for raw-normal-only change"), Delta.AddedPolygonCount, 0);
    TestEqual(TEXT("No polygon removed for raw-normal-only change"), Delta.RemovedPolygonCount, 0);

    Section.TriangleSourceNormals = {FVector(0,0,0.0)};
    FUnrealGeoTopologySnapshot Zero;
    TestTrue(TEXT("Zero authored normal retains a source gate independently of fallback geometry"),
        BuildRedFactionUnrealGeoTopologySnapshot({Section}, 100.0f, 3, Zero, Error));
    if (Zero.Polygons.Num() == 1)
    {
        TestEqual(TEXT("Zero authored normal is not replaced for shadow admission"),
            Zero.Polygons[0].RfPlaneNormalY, 0.0f);
        Section.TriangleSourceNormals = {FVector(0,0,-0.0)};
        FUnrealGeoTopologySnapshot NegativeZero;
        TestTrue(TEXT("Signed zero source builds"),
            BuildRedFactionUnrealGeoTopologySnapshot({Section}, 100.0f, 4, NegativeZero, Error));
        TestNotEqual(TEXT("Raw-bit source identity distinguishes signed zero"),
            Zero.TopologyHash, NegativeZero.TopologyHash);
        TestTrue(TEXT("Signed-zero hash/equivalence agree on metadata change"),
            BuildRedFactionUnrealGeoTopologyDelta(Zero, NegativeZero,
                FBox(FVector(-1,-1,-1), FVector(101,101,1)), 1.0f, Delta, Error));
        TestEqual(TEXT("Signed zero produces metadata change"), Delta.MetadataChangedPolygonCount, 1);
    }
    Section.TriangleSourceNormals = {FVector(0,0,0.05f)};
    Section.TriangleProvenance = {ERedFactionSurfaceProvenance::GeneratedCutter};
    FUnrealGeoTopologySnapshot Generated;
    TestTrue(TEXT("Generated cutter normal derives from its owned loop"),
        BuildRedFactionUnrealGeoTopologySnapshot({Section}, 100.0f, 5, Generated, Error));
    if (Generated.Polygons.Num() == 1)
    {
        TestEqual(TEXT("Generated gate uses computed normal, not stale authored magnitude"),
            Generated.Polygons[0].RfPlaneNormalY, 1.0f);
    }

    FUnrealGeoTopologySnapshot Corrupt = Below;
    Corrupt.Polygons[0].RfPlaneNormalY = 0.2f;
    TestFalse(TEXT("Changing raw normal without updating hash fails validation"),
        ValidateRedFactionUnrealGeoTopologySnapshot(Corrupt, Error));
    Corrupt = Below;
    uint32 NonFiniteBits = 0x7fc00000u;
    FMemory::Memcpy(&Corrupt.Polygons[0].RfPlaneNormalY, &NonFiniteBits, sizeof(NonFiniteBits));
    TestFalse(TEXT("Nonfinite shadow admission metadata is rejected before hashing"),
        ValidateRedFactionUnrealGeoTopologySnapshot(Corrupt, Error));
    Corrupt = Below;
    Corrupt.SchemaVersion = 5;
    TestFalse(TEXT("Older snapshots cannot omit raw shadow-admission state"),
        ValidateRedFactionUnrealGeoTopologySnapshot(Corrupt, Error));
    return true;
}

#endif
