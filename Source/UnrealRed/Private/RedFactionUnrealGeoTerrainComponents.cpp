#include "RedFactionUnrealGeoTopology.h"

namespace
{
    constexpr double RfGeometryUnitCentimeters = 100.0;
    constexpr double RfGeometryEpsilonCentimeters =
        0.0001 * RfGeometryUnitCentimeters;
    constexpr double RfBoundaryDistanceSquaredCentimeters =
        1.0e-8 * RfGeometryUnitCentimeters * RfGeometryUnitCentimeters;

    int32 DecodeRfSignedPortalValue(const int32 PortalValue)
    {
        const uint32 RawValue = static_cast<uint32>(PortalValue) & 0xffffu;
        return RawValue <= 0x7fffu
            ? static_cast<int32>(RawValue)
            : static_cast<int32>(RawValue) - 0x10000;
    }

    bool IsRfTerrainComponentFaceEligible(
        const FUnrealGeoTopologyPolygon& Polygon)
    {
        return (Polygon.RfFaceFlags &
                RedFactionGeoModTerrainExcludedFaceFlags) == 0 &&
            DecodeRfSignedPortalValue(Polygon.PortalValue) <= 0;
    }

    void GatherTopologyPolygonLoop(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const int32 PolygonIndex,
        TArray<FVector>& OutPositions)
    {
        OutPositions.Reset();
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        OutPositions.Reserve(Polygon.HalfEdgeCount);
        int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
        for (int32 EdgeOffset = 0;
             EdgeOffset < Polygon.HalfEdgeCount;
             ++EdgeOffset)
        {
            const FUnrealGeoTopologyHalfEdge& HalfEdge =
                Snapshot.HalfEdges[HalfEdgeIndex];
            OutPositions.Add(
                Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position);
            HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
        }
    }

    FVector2D ProjectRfShellPoint(
        const FVector& Position,
        const int32 DroppedAxis)
    {
        if (DroppedAxis == 0)
        {
            return FVector2D(Position.Y, Position.Z);
        }
        if (DroppedAxis == 1)
        {
            return FVector2D(Position.X, Position.Z);
        }
        return FVector2D(Position.X, Position.Y);
    }

    bool IsPointInsideRfShellPolygon(
        const TArray<FVector>& LoopPositions,
        const FVector& FaceNormal,
        const FVector& Point)
    {
        const double AbsNormalX = FMath::Abs(FaceNormal.X);
        const double AbsNormalY = FMath::Abs(FaceNormal.Y);
        const double AbsNormalZ = FMath::Abs(FaceNormal.Z);
        const int32 DroppedAxis = AbsNormalX >= AbsNormalY &&
                AbsNormalX >= AbsNormalZ
            ? 0
            : (AbsNormalY >= AbsNormalZ ? 1 : 2);
        const FVector2D ProjectedPoint = ProjectRfShellPoint(Point, DroppedAxis);
        bool bInside = false;
        FVector2D Previous = ProjectRfShellPoint(
            LoopPositions.Last(),
            DroppedAxis);
        for (const FVector& LoopPosition : LoopPositions)
        {
            const FVector2D Current = ProjectRfShellPoint(
                LoopPosition,
                DroppedAxis);
            if (((ProjectedPoint.Y >= Current.Y &&
                        Previous.Y > ProjectedPoint.Y) ||
                    (ProjectedPoint.Y >= Previous.Y &&
                        Current.Y > ProjectedPoint.Y)) &&
                ProjectedPoint.X <
                    (Previous.X - Current.X) *
                        (ProjectedPoint.Y - Current.Y) /
                        (Previous.Y - Current.Y) +
                    Current.X)
            {
                bInside = !bInside;
            }
            Previous = Current;
        }
        return bInside;
    }

    double DistanceSquaredToRfShellEdge(
        const FVector& Point,
        const FVector& EdgeStart,
        const FVector& EdgeEnd)
    {
        const FVector Edge = EdgeEnd - EdgeStart;
        const double EdgeLengthSquared = Edge.SizeSquared();
        if (EdgeLengthSquared <= UE_DOUBLE_SMALL_NUMBER)
        {
            return FVector::DistSquared(Point, EdgeStart);
        }
        const double EdgeFraction =
            FVector::DotProduct(Point - EdgeStart, Edge) /
                EdgeLengthSquared;
        return FVector::DistSquared(
            Point,
            EdgeStart + Edge * EdgeFraction);
    }

    bool IsRfShellRayHitNearBoundary(
        const TArray<FVector>& LoopPositions,
        const FVector& HitPoint)
    {
        for (int32 EdgeIndex = 0;
             EdgeIndex < LoopPositions.Num();
             ++EdgeIndex)
        {
            if (DistanceSquaredToRfShellEdge(
                    HitPoint,
                    LoopPositions[EdgeIndex],
                    LoopPositions[(EdgeIndex + 1) % LoopPositions.Num()]) <
                RfBoundaryDistanceSquaredCentimeters)
            {
                return true;
            }
        }
        return false;
    }

    bool DoesRfShellSegmentIntersectFaceBounds(
        const FVector& SegmentStart,
        const FVector& SegmentEnd,
        const FBox& FaceBounds)
    {
        const FBox ExpandedFaceBounds = FaceBounds.ExpandBy(
            RfGeometryEpsilonCentimeters);
        const FVector SegmentDirection = SegmentEnd - SegmentStart;
        double MinimumFraction = 0.0;
        double MaximumFraction = 1.0;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            if (SegmentDirection[Axis] == 0.0)
            {
                if (SegmentStart[Axis] < ExpandedFaceBounds.Min[Axis] ||
                    SegmentStart[Axis] > ExpandedFaceBounds.Max[Axis])
                {
                    return false;
                }
                continue;
            }

            double EntryFraction =
                (ExpandedFaceBounds.Min[Axis] - SegmentStart[Axis]) /
                SegmentDirection[Axis];
            double ExitFraction =
                (ExpandedFaceBounds.Max[Axis] - SegmentStart[Axis]) /
                SegmentDirection[Axis];
            if (EntryFraction > ExitFraction)
            {
                Swap(EntryFraction, ExitFraction);
            }
            MinimumFraction = FMath::Max(MinimumFraction, EntryFraction);
            MaximumFraction = FMath::Min(MaximumFraction, ExitFraction);
            if (MinimumFraction > MaximumFraction)
            {
                return false;
            }
        }
        return true;
    }

    bool ValidateRfTerrainComponentShell(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const FUnrealGeoRfTerrainComponent& Component)
    {
        if (Component.PolygonIndices.IsEmpty() || !Component.Bounds.IsValid)
        {
            return false;
        }

        const FBox ExpandedBounds = Component.Bounds.ExpandBy(
            RfGeometryEpsilonCentimeters);
        const FVector BoundsSize = ExpandedBounds.GetSize();
        const double RayOffset = BoundsSize.X + BoundsSize.Y + BoundsSize.Z;
        if (!FMath::IsFinite(RayOffset) ||
            RayOffset <= RfGeometryEpsilonCentimeters)
        {
            return false;
        }

        TArray<FVector> SeedLoop;
        TArray<FVector> CandidateLoop;
        for (const int32 SeedPolygonIndex : Component.PolygonIndices)
        {
            GatherTopologyPolygonLoop(
                Snapshot,
                SeedPolygonIndex,
                SeedLoop);
            const FVector SeedNormal =
                Snapshot.Polygons[SeedPolygonIndex].Normal.GetSafeNormal();
            if (SeedLoop.Num() < 3 || SeedNormal.IsNearlyZero())
            {
                continue;
            }

            FVector SeedCentroid = FVector::ZeroVector;
            for (const FVector& Position : SeedLoop)
            {
                SeedCentroid += Position;
            }
            SeedCentroid /= static_cast<double>(SeedLoop.Num());
            const FVector RayStart = SeedCentroid + SeedNormal * RayOffset;
            const FVector RayDirection = -SeedNormal;
            const double RayLength = RayOffset + RfGeometryUnitCentimeters;
            const FVector RayEnd = RayStart + RayDirection * RayLength;
            double NearestDistance = TNumericLimits<double>::Max();
            bool bHasNearestHit = false;
            bool bNearestHitFacesRayStart = false;
            bool bAmbiguousSeed = false;

            for (const int32 CandidatePolygonIndex : Component.PolygonIndices)
            {
                const FUnrealGeoTopologyPolygon& CandidatePolygon =
                    Snapshot.Polygons[CandidatePolygonIndex];
                if (!DoesRfShellSegmentIntersectFaceBounds(
                        RayStart,
                        RayEnd,
                        CandidatePolygon.Bounds))
                {
                    continue;
                }
                GatherTopologyPolygonLoop(
                    Snapshot,
                    CandidatePolygonIndex,
                    CandidateLoop);
                const FVector CandidateNormal =
                    CandidatePolygon.Normal.GetSafeNormal();
                if (CandidateLoop.Num() < 3 || CandidateNormal.IsNearlyZero())
                {
                    continue;
                }

                const double DirectionDotNormal = FVector::DotProduct(
                    RayDirection,
                    CandidateNormal);
                if (DirectionDotNormal == 0.0)
                {
                    continue;
                }
                const double StartPlaneDistance = FVector::DotProduct(
                    RayStart - CandidateLoop[0],
                    CandidateNormal);
                const double HitDistance =
                    -StartPlaneDistance / DirectionDotNormal;
                if (HitDistance <= -RfGeometryEpsilonCentimeters)
                {
                    continue;
                }

                const FVector HitPoint =
                    RayStart + RayDirection * HitDistance;
                if (!IsPointInsideRfShellPolygon(
                        CandidateLoop,
                        CandidateNormal,
                        HitPoint))
                {
                    continue;
                }
                if (HitDistance > RfGeometryEpsilonCentimeters &&
                    IsRfShellRayHitNearBoundary(CandidateLoop, HitPoint))
                {
                    bAmbiguousSeed = true;
                    break;
                }

                // The shell caller supplies no owner face. RF therefore maps a
                // coplanar query start to the positive orientation class.
                const bool bHitFacesRayStart =
                    StartPlaneDistance >= -RfGeometryEpsilonCentimeters;
                const double AbsoluteHitDistance = FMath::Abs(HitDistance);
                bool bReplaceNearest = !bHasNearestHit ||
                    AbsoluteHitDistance <
                        NearestDistance - RfGeometryEpsilonCentimeters;
                if (bHasNearestHit &&
                    FMath::IsNearlyEqual(
                        AbsoluteHitDistance,
                        NearestDistance,
                        RfGeometryEpsilonCentimeters))
                {
                    bReplaceNearest =
                        !bNearestHitFacesRayStart && bHitFacesRayStart;
                }
                if (bReplaceNearest)
                {
                    bHasNearestHit = true;
                    NearestDistance = AbsoluteHitDistance;
                    bNearestHitFacesRayStart = bHitFacesRayStart;
                }
            }

            if (bAmbiguousSeed)
            {
                continue;
            }
            return bHasNearestHit && bNearestHitFacesRayStart;
        }
        return false;
    }

    void BuildRfTerrainComponentMetrics(
        const FUnrealGeoTopologySnapshot& Snapshot,
        FUnrealGeoRfTerrainComponent& Component)
    {
        TSet<int32> ComponentPolygonIndices;
        ComponentPolygonIndices.Reserve(Component.PolygonIndices.Num());
        for (const int32 PolygonIndex : Component.PolygonIndices)
        {
            ComponentPolygonIndices.Add(PolygonIndex);
        }

        TArray<FVector> LoopPositions;
        for (const int32 PolygonIndex : Component.PolygonIndices)
        {
            const FUnrealGeoTopologyPolygon& Polygon =
                Snapshot.Polygons[PolygonIndex];
            Component.MinimumStablePolygonId = FMath::Min(
                Component.MinimumStablePolygonId,
                Polygon.StableId);
            Component.Bounds += Polygon.Bounds;
            GatherTopologyPolygonLoop(Snapshot, PolygonIndex, LoopPositions);

            FVector AreaVector = FVector::ZeroVector;
            const FVector Reference = LoopPositions[0];
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                const FUnrealGeoTopologyHalfEdge& HalfEdge =
                    Snapshot.HalfEdges[HalfEdgeIndex];
                const bool bTwinBelongsToComponent =
                    HalfEdge.TwinHalfEdgeIndex != INDEX_NONE &&
                    ComponentPolygonIndices.Contains(
                        Snapshot.HalfEdges[HalfEdge.TwinHalfEdgeIndex]
                            .PolygonIndex);
                Component.UnpairedHalfEdgeCount +=
                    bTwinBelongsToComponent ? 0 : 1;
                AreaVector += FVector::CrossProduct(
                    LoopPositions[EdgeOffset] - Reference,
                    LoopPositions[(EdgeOffset + 1) % LoopPositions.Num()] -
                        Reference);
                HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
            }
            Component.SurfaceAreaSquareCentimeters +=
                AreaVector.Length() * 0.5;
        }

        const FVector VolumeReference = Component.Bounds.GetCenter();
        double SignedVolumeTimesSix = 0.0;
        for (const int32 PolygonIndex : Component.PolygonIndices)
        {
            GatherTopologyPolygonLoop(Snapshot, PolygonIndex, LoopPositions);
            for (FVector& Position : LoopPositions)
            {
                Position -= VolumeReference;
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
        Component.SignedVolumeCubicCentimeters =
            SignedVolumeTimesSix / 6.0;
        Component.bClosed = Component.UnpairedHalfEdgeCount == 0;
    }
}

bool BuildRedFactionUnrealGeoTerrainComponentClassification(
    const FUnrealGeoTopologySnapshot& Snapshot,
    FUnrealGeoRfTerrainClassification& OutClassification,
    FString& OutError)
{
    OutClassification = FUnrealGeoRfTerrainClassification();
    if (!ValidateRedFactionUnrealGeoTopologySnapshot(Snapshot, OutError))
    {
        return false;
    }

    TArray<TArray<int32>> IncidentPolygonIndices;
    IncidentPolygonIndices.SetNum(Snapshot.Vertices.Num());
    TBitArray<> EligiblePolygons(false, Snapshot.Polygons.Num());
    for (int32 PolygonIndex = 0;
         PolygonIndex < Snapshot.Polygons.Num();
         ++PolygonIndex)
    {
        const FUnrealGeoTopologyPolygon& Polygon =
            Snapshot.Polygons[PolygonIndex];
        const bool bEligible = IsRfTerrainComponentFaceEligible(Polygon);
        EligiblePolygons[PolygonIndex] = bEligible;
        if (!bEligible)
        {
            ++OutClassification.IneligiblePolygonCount;
            continue;
        }
        ++OutClassification.EligiblePolygonCount;

        int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
        for (int32 EdgeOffset = 0;
             EdgeOffset < Polygon.HalfEdgeCount;
             ++EdgeOffset)
        {
            IncidentPolygonIndices[
                Snapshot.HalfEdges[HalfEdgeIndex].OriginVertexIndex].Add(
                    PolygonIndex);
            HalfEdgeIndex = Snapshot.HalfEdges[HalfEdgeIndex].NextHalfEdgeIndex;
        }
    }

    TArray<int32> PolygonLabels;
    PolygonLabels.Init(INDEX_NONE, Snapshot.Polygons.Num());
    TBitArray<> VisitedVertices(false, Snapshot.Vertices.Num());
    int32 LargestPolygonCount = INDEX_NONE;
    for (int32 SeedPolygonIndex = 0;
         SeedPolygonIndex < Snapshot.Polygons.Num();
         ++SeedPolygonIndex)
    {
        if (!EligiblePolygons[SeedPolygonIndex] ||
            PolygonLabels[SeedPolygonIndex] != INDEX_NONE)
        {
            continue;
        }

        FUnrealGeoRfTerrainComponent& Component =
            OutClassification.Components.AddDefaulted_GetRef();
        Component.ComponentIndex = OutClassification.Components.Num() - 1;
        Component.SeedPolygonIndex = SeedPolygonIndex;
        Component.MinimumStablePolygonId = MAX_uint64;
        TArray<int32, TInlineAllocator<64>> PendingPolygonIndices;
        PendingPolygonIndices.Add(SeedPolygonIndex);
        PolygonLabels[SeedPolygonIndex] = Component.ComponentIndex;

        while (!PendingPolygonIndices.IsEmpty())
        {
            const int32 PolygonIndex = PendingPolygonIndices.Pop(
                EAllowShrinking::No);
            Component.PolygonIndices.Add(PolygonIndex);
            const FUnrealGeoTopologyPolygon& Polygon =
                Snapshot.Polygons[PolygonIndex];
            int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
            for (int32 EdgeOffset = 0;
                 EdgeOffset < Polygon.HalfEdgeCount;
                 ++EdgeOffset)
            {
                const int32 VertexIndex =
                    Snapshot.HalfEdges[HalfEdgeIndex].OriginVertexIndex;
                if (!VisitedVertices[VertexIndex])
                {
                    VisitedVertices[VertexIndex] = true;
                    for (const int32 IncidentPolygonIndex :
                         IncidentPolygonIndices[VertexIndex])
                    {
                        if (EligiblePolygons[IncidentPolygonIndex] &&
                            PolygonLabels[IncidentPolygonIndex] == INDEX_NONE)
                        {
                            PolygonLabels[IncidentPolygonIndex] =
                                Component.ComponentIndex;
                            PendingPolygonIndices.Add(IncidentPolygonIndex);
                        }
                    }
                }
                HalfEdgeIndex =
                    Snapshot.HalfEdges[HalfEdgeIndex].NextHalfEdgeIndex;
            }
        }

        Component.PolygonIndices.Sort();
        BuildRfTerrainComponentMetrics(Snapshot, Component);
        if (!FMath::IsFinite(Component.SurfaceAreaSquareCentimeters) ||
            !FMath::IsFinite(Component.SignedVolumeCubicCentimeters))
        {
            OutError = TEXT("UnrealGeo RF terrain component metrics are non-finite.");
            OutClassification = FUnrealGeoRfTerrainClassification();
            return false;
        }
        if (OutClassification.LargestTerrainComponentIndex == INDEX_NONE ||
            Component.PolygonIndices.Num() > LargestPolygonCount)
        {
            OutClassification.LargestTerrainComponentIndex =
                Component.ComponentIndex;
            LargestPolygonCount = Component.PolygonIndices.Num();
        }
    }

    if (OutClassification.Components.IsValidIndex(
            OutClassification.LargestTerrainComponentIndex))
    {
        OutClassification.Components[
            OutClassification.LargestTerrainComponentIndex]
                .bLargestTerrainComponent = true;
    }

    if (OutClassification.Components.Num() > 1)
    {
        for (FUnrealGeoRfTerrainComponent& Component :
             OutClassification.Components)
        {
            if (Component.bLargestTerrainComponent)
            {
                continue;
            }
            Component.bPassesRfShellValidation =
                ValidateRfTerrainComponentShell(Snapshot, Component);
            Component.bAcceptedDetachedCandidate =
                Component.bPassesRfShellValidation;
            if (Component.bAcceptedDetachedCandidate)
            {
                ++OutClassification.AcceptedDetachedComponentCount;
            }
            else
            {
                ++OutClassification.RejectedShellComponentCount;
            }
        }
    }

    OutError.Reset();
    return true;
}
