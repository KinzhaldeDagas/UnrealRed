#include "RedFactionUnrealGeoStructuralCollapse.h"

namespace
{
    struct FStructuralPolygonMeasure
    {
        double AreaSquareCentimeters = 0.0;
        double MinimumUpProjection = 0.0;
        double MaximumUpProjection = 0.0;
        double MinimumAxisUProjection = 0.0;
        double MaximumAxisUProjection = 0.0;
        double MinimumAxisVProjection = 0.0;
        double MaximumAxisVProjection = 0.0;
    };

    struct FStructuralComponentMeasure
    {
        double SurfaceAreaSquareCentimeters = 0.0;
        double HorizontalSurfaceAreaSquareCentimeters = 0.0;
        double UpwardSurfaceAreaSquareCentimeters = 0.0;
        double DownwardSurfaceAreaSquareCentimeters = 0.0;
        double MinimumUpProjection = TNumericLimits<double>::Max();
        double MaximumUpProjection = TNumericLimits<double>::Lowest();
        double MinimumAxisUProjection = TNumericLimits<double>::Max();
        double MaximumAxisUProjection = TNumericLimits<double>::Lowest();
        double MinimumAxisVProjection = TNumericLimits<double>::Max();
        double MaximumAxisVProjection = TNumericLimits<double>::Lowest();
    };

    struct FPreviousPolygonAncestry
    {
        int32 ComponentIndex = INDEX_NONE;
        double AreaSquareCentimeters = 0.0;
    };

    struct FStagedComponentAnalysis
    {
        int32 ComponentIndex = INDEX_NONE;
        int32 PreviousComponentIndex = INDEX_NONE;
        double InheritedSurfaceAreaSquareCentimeters = 0.0;
        FStructuralComponentMeasure Measure;
        bool bContainsCurrentGeneratedSurface = false;
    };

    bool IsFiniteStructuralVector(const FVector& Value)
    {
        return !Value.ContainsNaN() &&
            FMath::IsFinite(Value.X) &&
            FMath::IsFinite(Value.Y) &&
            FMath::IsFinite(Value.Z);
    }

    bool MeasureStructuralPolygon(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const FUnrealGeoTopologyPolygon& Polygon,
        const FVector& LocalUp,
        const FVector& LocalAxisU,
        const FVector& LocalAxisV,
        FStructuralPolygonMeasure& OutMeasure)
    {
        OutMeasure = FStructuralPolygonMeasure();
        if (Polygon.HalfEdgeCount < 3 ||
            !Snapshot.HalfEdges.IsValidIndex(Polygon.FirstHalfEdgeIndex))
        {
            return false;
        }

        TArray<FVector, TInlineAllocator<16>> LoopPositions;
        LoopPositions.Reserve(Polygon.HalfEdgeCount);
        int32 HalfEdgeIndex = Polygon.FirstHalfEdgeIndex;
        for (int32 EdgeOffset = 0;
             EdgeOffset < Polygon.HalfEdgeCount;
             ++EdgeOffset)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(HalfEdgeIndex))
            {
                return false;
            }
            const FUnrealGeoTopologyHalfEdge& HalfEdge =
                Snapshot.HalfEdges[HalfEdgeIndex];
            if (!Snapshot.Vertices.IsValidIndex(HalfEdge.OriginVertexIndex))
            {
                return false;
            }
            const FVector& Position =
                Snapshot.Vertices[HalfEdge.OriginVertexIndex].Position;
            if (!IsFiniteStructuralVector(Position))
            {
                return false;
            }
            LoopPositions.Add(Position);
            HalfEdgeIndex = HalfEdge.NextHalfEdgeIndex;
        }

        FVector AreaVector = FVector::ZeroVector;
        const FVector ReferencePosition = LoopPositions[0];
        OutMeasure.MinimumUpProjection = TNumericLimits<double>::Max();
        OutMeasure.MaximumUpProjection = TNumericLimits<double>::Lowest();
        OutMeasure.MinimumAxisUProjection = TNumericLimits<double>::Max();
        OutMeasure.MaximumAxisUProjection = TNumericLimits<double>::Lowest();
        OutMeasure.MinimumAxisVProjection = TNumericLimits<double>::Max();
        OutMeasure.MaximumAxisVProjection = TNumericLimits<double>::Lowest();
        for (int32 VertexIndex = 0;
             VertexIndex < LoopPositions.Num();
             ++VertexIndex)
        {
            const FVector& Position = LoopPositions[VertexIndex];
            AreaVector += FVector::CrossProduct(
                Position - ReferencePosition,
                LoopPositions[(VertexIndex + 1) % LoopPositions.Num()] -
                    ReferencePosition);
            const double UpProjection = FVector::DotProduct(Position, LocalUp);
            OutMeasure.MinimumUpProjection = FMath::Min(
                OutMeasure.MinimumUpProjection,
                UpProjection);
            OutMeasure.MaximumUpProjection = FMath::Max(
                OutMeasure.MaximumUpProjection,
                UpProjection);
            const double AxisUProjection =
                FVector::DotProduct(Position, LocalAxisU);
            const double AxisVProjection =
                FVector::DotProduct(Position, LocalAxisV);
            OutMeasure.MinimumAxisUProjection = FMath::Min(
                OutMeasure.MinimumAxisUProjection,
                AxisUProjection);
            OutMeasure.MaximumAxisUProjection = FMath::Max(
                OutMeasure.MaximumAxisUProjection,
                AxisUProjection);
            OutMeasure.MinimumAxisVProjection = FMath::Min(
                OutMeasure.MinimumAxisVProjection,
                AxisVProjection);
            OutMeasure.MaximumAxisVProjection = FMath::Max(
                OutMeasure.MaximumAxisVProjection,
                AxisVProjection);
        }
        OutMeasure.AreaSquareCentimeters = AreaVector.Length() * 0.5;
        return FMath::IsFinite(OutMeasure.AreaSquareCentimeters) &&
            OutMeasure.AreaSquareCentimeters > UE_DOUBLE_SMALL_NUMBER &&
            FMath::IsFinite(OutMeasure.MinimumUpProjection) &&
            FMath::IsFinite(OutMeasure.MaximumUpProjection) &&
            FMath::IsFinite(OutMeasure.MinimumAxisUProjection) &&
            FMath::IsFinite(OutMeasure.MaximumAxisUProjection) &&
            FMath::IsFinite(OutMeasure.MinimumAxisVProjection) &&
            FMath::IsFinite(OutMeasure.MaximumAxisVProjection);
    }

    bool MeasureStructuralComponent(
        const FUnrealGeoTopologySnapshot& Snapshot,
        const FUnrealGeoTopologyComponent& Component,
        const FVector& LocalUp,
        const FVector& LocalAxisU,
        const FVector& LocalAxisV,
        const double HorizontalNormalMinimumDot,
        FStructuralComponentMeasure& OutMeasure)
    {
        OutMeasure = FStructuralComponentMeasure();
        for (const int32 PolygonIndex : Component.PolygonIndices)
        {
            if (!Snapshot.Polygons.IsValidIndex(PolygonIndex))
            {
                return false;
            }
            const FUnrealGeoTopologyPolygon& Polygon =
                Snapshot.Polygons[PolygonIndex];
            FStructuralPolygonMeasure PolygonMeasure;
            if (!MeasureStructuralPolygon(
                    Snapshot,
                    Polygon,
                    LocalUp,
                    LocalAxisU,
                    LocalAxisV,
                    PolygonMeasure))
            {
                return false;
            }
            OutMeasure.SurfaceAreaSquareCentimeters +=
                PolygonMeasure.AreaSquareCentimeters;
            const FVector PolygonNormal = Polygon.Normal.GetSafeNormal();
            if (!PolygonNormal.IsNearlyZero() &&
                FMath::Abs(FVector::DotProduct(PolygonNormal, LocalUp)) >=
                    HorizontalNormalMinimumDot)
            {
                OutMeasure.HorizontalSurfaceAreaSquareCentimeters +=
                    PolygonMeasure.AreaSquareCentimeters;
                if (FVector::DotProduct(PolygonNormal, LocalUp) > 0.0)
                {
                    OutMeasure.UpwardSurfaceAreaSquareCentimeters +=
                        PolygonMeasure.AreaSquareCentimeters;
                }
                else
                {
                    OutMeasure.DownwardSurfaceAreaSquareCentimeters +=
                        PolygonMeasure.AreaSquareCentimeters;
                }
            }
            OutMeasure.MinimumUpProjection = FMath::Min(
                OutMeasure.MinimumUpProjection,
                PolygonMeasure.MinimumUpProjection);
            OutMeasure.MaximumUpProjection = FMath::Max(
                OutMeasure.MaximumUpProjection,
                PolygonMeasure.MaximumUpProjection);
            OutMeasure.MinimumAxisUProjection = FMath::Min(
                OutMeasure.MinimumAxisUProjection,
                PolygonMeasure.MinimumAxisUProjection);
            OutMeasure.MaximumAxisUProjection = FMath::Max(
                OutMeasure.MaximumAxisUProjection,
                PolygonMeasure.MaximumAxisUProjection);
            OutMeasure.MinimumAxisVProjection = FMath::Min(
                OutMeasure.MinimumAxisVProjection,
                PolygonMeasure.MinimumAxisVProjection);
            OutMeasure.MaximumAxisVProjection = FMath::Max(
                OutMeasure.MaximumAxisVProjection,
                PolygonMeasure.MaximumAxisVProjection);
        }
        return FMath::IsFinite(OutMeasure.SurfaceAreaSquareCentimeters) &&
            OutMeasure.SurfaceAreaSquareCentimeters > UE_DOUBLE_SMALL_NUMBER &&
            FMath::IsFinite(
                OutMeasure.HorizontalSurfaceAreaSquareCentimeters) &&
            FMath::IsFinite(OutMeasure.UpwardSurfaceAreaSquareCentimeters) &&
            FMath::IsFinite(OutMeasure.DownwardSurfaceAreaSquareCentimeters) &&
            FMath::IsFinite(OutMeasure.MinimumUpProjection) &&
            FMath::IsFinite(OutMeasure.MaximumUpProjection) &&
            FMath::IsFinite(OutMeasure.MinimumAxisUProjection) &&
            FMath::IsFinite(OutMeasure.MaximumAxisUProjection) &&
            FMath::IsFinite(OutMeasure.MinimumAxisVProjection) &&
            FMath::IsFinite(OutMeasure.MaximumAxisVProjection);
    }

    double EstimateStructuralSupportArea(
        const FStructuralComponentMeasure& Supported,
        const FStructuralComponentMeasure& Provider,
        const double ContactToleranceCentimeters)
    {
        if (Supported.DownwardSurfaceAreaSquareCentimeters <= 0.0 ||
            Provider.UpwardSurfaceAreaSquareCentimeters <= 0.0 ||
            Provider.MinimumUpProjection >= Supported.MinimumUpProjection ||
            FMath::Abs(
                Provider.MaximumUpProjection -
                Supported.MinimumUpProjection) >
                ContactToleranceCentimeters)
        {
            return 0.0;
        }
        const double AxisUOverlap = FMath::Max(
            0.0,
            FMath::Min(
                Supported.MaximumAxisUProjection,
                Provider.MaximumAxisUProjection) -
                FMath::Max(
                    Supported.MinimumAxisUProjection,
                    Provider.MinimumAxisUProjection));
        const double AxisVOverlap = FMath::Max(
            0.0,
            FMath::Min(
                Supported.MaximumAxisVProjection,
                Provider.MaximumAxisVProjection) -
                FMath::Max(
                    Supported.MinimumAxisVProjection,
                    Provider.MinimumAxisVProjection));
        return FMath::Min3(
            AxisUOverlap * AxisVOverlap,
            Supported.DownwardSurfaceAreaSquareCentimeters,
            Provider.UpwardSurfaceAreaSquareCentimeters);
    }
}

bool BuildRedFactionUnrealGeoStructuralCollapseCandidates(
    const FUnrealGeoTopologySnapshot& PreviousSnapshot,
    const FUnrealGeoTopologySnapshot& StagedSnapshot,
    const EUnrealGeoDestructionPipeline Pipeline,
    const int32 CurrentOperationSequence,
    const FUnrealGeoStructuralCollapseSettings& Settings,
    FUnrealGeoStructuralCollapseResult& OutResult,
    FString& OutError)
{
    OutResult = FUnrealGeoStructuralCollapseResult();
    if (Pipeline == EUnrealGeoDestructionPipeline::Original)
    {
        OutError.Reset();
        return true;
    }
    if (Pipeline != EUnrealGeoDestructionPipeline::Unreal)
    {
        OutError = TEXT("Structural collapse requires an explicit Unreal destruction pipeline.");
        return false;
    }

    const FVector LocalUp = Settings.LocalUp.GetSafeNormal();
    const FVector BasisReference =
        FMath::Abs(FVector::DotProduct(LocalUp, FVector::UpVector)) < 0.9
            ? FVector::UpVector
            : FVector::ForwardVector;
    const FVector LocalAxisU =
        FVector::CrossProduct(BasisReference, LocalUp).GetSafeNormal();
    const FVector LocalAxisV =
        FVector::CrossProduct(LocalUp, LocalAxisU).GetSafeNormal();
    const bool bSettingsAreValid =
        IsFiniteStructuralVector(Settings.LocalUp) &&
        !LocalUp.IsNearlyZero() &&
        !LocalAxisU.IsNearlyZero() &&
        !LocalAxisV.IsNearlyZero() &&
        FMath::IsFinite(
            Settings.MinimumHorizontalSurfaceAreaSquareCentimeters) &&
        Settings.MinimumHorizontalSurfaceAreaSquareCentimeters > 0.0 &&
        FMath::IsFinite(Settings.MinimumHorizontalSurfaceRatio) &&
        Settings.MinimumHorizontalSurfaceRatio > 0.0 &&
        Settings.MinimumHorizontalSurfaceRatio <= 1.0 &&
        FMath::IsFinite(Settings.MinimumVolumeCubicCentimeters) &&
        Settings.MinimumVolumeCubicCentimeters > 0.0 &&
        FMath::IsFinite(
            Settings.MinimumElevationAboveParentBaseCentimeters) &&
        Settings.MinimumElevationAboveParentBaseCentimeters >= 0.0 &&
        FMath::IsFinite(Settings.ParentBaseContactToleranceCentimeters) &&
        Settings.ParentBaseContactToleranceCentimeters >= 0.0 &&
        FMath::IsFinite(Settings.HorizontalNormalMinimumDot) &&
        Settings.HorizontalNormalMinimumDot > 0.0 &&
        Settings.HorizontalNormalMinimumDot <= 1.0 &&
        FMath::IsFinite(
            Settings.MinimumPreviousSupportAreaSquareCentimeters) &&
        Settings.MinimumPreviousSupportAreaSquareCentimeters > 0.0 &&
        FMath::IsFinite(Settings.MinimumPreviousSupportRatio) &&
        Settings.MinimumPreviousSupportRatio > 0.0 &&
        Settings.MinimumPreviousSupportRatio <= 1.0 &&
        FMath::IsFinite(Settings.MinimumLostSupportRatio) &&
        Settings.MinimumLostSupportRatio > 0.0 &&
        Settings.MinimumLostSupportRatio <= 1.0 &&
        Settings.MaximumCandidates > 0 &&
        Settings.MaximumCandidates <= 64 &&
        CurrentOperationSequence >= 0;
    if (!bSettingsAreValid)
    {
        OutError = TEXT("UnrealGeo structural-collapse settings are invalid.");
        return false;
    }
    if (PreviousSnapshot.Generation == MAX_int64 ||
        StagedSnapshot.Generation != PreviousSnapshot.Generation + 1)
    {
        OutError = TEXT("Structural collapse requires exactly one topology generation advance.");
        return false;
    }

    TArray<FUnrealGeoTopologyComponent> PreviousComponents;
    TArray<FUnrealGeoTopologyComponent> StagedComponents;
    if (!BuildRedFactionUnrealGeoTopologyComponents(
            PreviousSnapshot,
            PreviousComponents,
            OutError) ||
        !BuildRedFactionUnrealGeoTopologyComponents(
            StagedSnapshot,
            StagedComponents,
            OutError))
    {
        OutResult = FUnrealGeoStructuralCollapseResult();
        return false;
    }
    OutResult.ExaminedStagedComponentCount = StagedComponents.Num();
    if (PreviousComponents.IsEmpty() || StagedComponents.IsEmpty())
    {
        OutError.Reset();
        return true;
    }

    TMap<uint64, FPreviousPolygonAncestry> PreviousPolygonAncestry;
    TArray<FStructuralComponentMeasure> PreviousMeasures;
    PreviousMeasures.SetNum(PreviousComponents.Num());
    for (const FUnrealGeoTopologyComponent& PreviousComponent :
         PreviousComponents)
    {
        if (!PreviousMeasures.IsValidIndex(PreviousComponent.ComponentIndex) ||
            !MeasureStructuralComponent(
                PreviousSnapshot,
                PreviousComponent,
                LocalUp,
                LocalAxisU,
                LocalAxisV,
                Settings.HorizontalNormalMinimumDot,
                PreviousMeasures[PreviousComponent.ComponentIndex]))
        {
            OutError = TEXT("UnrealGeo could not measure a pre-cut structural component.");
            OutResult = FUnrealGeoStructuralCollapseResult();
            return false;
        }
        for (const int32 PolygonIndex : PreviousComponent.PolygonIndices)
        {
            const FUnrealGeoTopologyPolygon& Polygon =
                PreviousSnapshot.Polygons[PolygonIndex];
            FStructuralPolygonMeasure PolygonMeasure;
            if (!MeasureStructuralPolygon(
                    PreviousSnapshot,
                    Polygon,
                    LocalUp,
                    LocalAxisU,
                    LocalAxisV,
                    PolygonMeasure))
            {
                OutError = TEXT("UnrealGeo could not measure pre-cut polygon ancestry.");
                OutResult = FUnrealGeoStructuralCollapseResult();
                return false;
            }
            FPreviousPolygonAncestry& Ancestry =
                PreviousPolygonAncestry.Add(Polygon.StableId);
            Ancestry.ComponentIndex = PreviousComponent.ComponentIndex;
            Ancestry.AreaSquareCentimeters =
                PolygonMeasure.AreaSquareCentimeters;
        }
    }

    TArray<FStagedComponentAnalysis> StagedAnalyses;
    StagedAnalyses.SetNum(StagedComponents.Num());
    TMap<int32, TArray<int32>> StagedChildrenByPreviousComponent;
    for (const FUnrealGeoTopologyComponent& StagedComponent : StagedComponents)
    {
        if (!StagedAnalyses.IsValidIndex(StagedComponent.ComponentIndex))
        {
            OutError = TEXT("UnrealGeo staged structural component index is invalid.");
            OutResult = FUnrealGeoStructuralCollapseResult();
            return false;
        }
        FStagedComponentAnalysis& Analysis =
            StagedAnalyses[StagedComponent.ComponentIndex];
        Analysis.ComponentIndex = StagedComponent.ComponentIndex;
        if (!MeasureStructuralComponent(
                StagedSnapshot,
                StagedComponent,
                LocalUp,
                LocalAxisU,
                LocalAxisV,
                Settings.HorizontalNormalMinimumDot,
                Analysis.Measure))
        {
            OutError = TEXT("UnrealGeo could not measure a staged structural component.");
            OutResult = FUnrealGeoStructuralCollapseResult();
            return false;
        }

        TSet<int32> PreviousComponentIndices;
        for (const int32 PolygonIndex : StagedComponent.PolygonIndices)
        {
            const FUnrealGeoTopologyPolygon& Polygon =
                StagedSnapshot.Polygons[PolygonIndex];
            Analysis.bContainsCurrentGeneratedSurface |=
                Polygon.Provenance ==
                    ERedFactionSurfaceProvenance::GeneratedCutter &&
                Polygon.Pipeline == EUnrealGeoDestructionPipeline::Unreal &&
                Polygon.SourceOperationSequence == CurrentOperationSequence;
            if (const FPreviousPolygonAncestry* Ancestry =
                    PreviousPolygonAncestry.Find(Polygon.StableId))
            {
                PreviousComponentIndices.Add(Ancestry->ComponentIndex);
                Analysis.InheritedSurfaceAreaSquareCentimeters +=
                    Ancestry->AreaSquareCentimeters;
            }
        }

        // A staged component containing retained polygons from multiple prior
        // solids has ambiguous support ancestry and must remain terrain.
        if (PreviousComponentIndices.Num() == 1)
        {
            Analysis.PreviousComponentIndex =
                *PreviousComponentIndices.CreateConstIterator();
            StagedChildrenByPreviousComponent.FindOrAdd(
                Analysis.PreviousComponentIndex).Add(
                    StagedComponent.ComponentIndex);
        }
    }

    TSet<int32> CurrentDamagedPreviousComponentIndices;
    for (const FStagedComponentAnalysis& Analysis : StagedAnalyses)
    {
        if (Analysis.PreviousComponentIndex != INDEX_NONE &&
            Analysis.bContainsCurrentGeneratedSurface)
        {
            CurrentDamagedPreviousComponentIndices.Add(
                Analysis.PreviousComponentIndex);
        }
    }
    TSet<int32> UnsupportedStagedComponentIndices;
    TSet<int32> AddedCandidateStagedComponentIndices;
    for (const TPair<int32, TArray<int32>>& ParentChildrenPair :
         StagedChildrenByPreviousComponent)
    {
        const int32 PreviousComponentIndex = ParentChildrenPair.Key;
        const TArray<int32>& ChildAnalysisIndices = ParentChildrenPair.Value;
        if (!PreviousComponents.IsValidIndex(PreviousComponentIndex) ||
            !PreviousMeasures.IsValidIndex(PreviousComponentIndex) ||
            ChildAnalysisIndices.Num() < 2)
        {
            continue;
        }
        const FUnrealGeoTopologyComponent& PreviousComponent =
            PreviousComponents[PreviousComponentIndex];
        if (!PreviousComponent.bClosed ||
            PreviousComponent.SignedVolumeCubicCentimeters <= 0.0)
        {
            continue;
        }
        ++OutResult.SplitParentComponentCount;

        const double ParentBaseProjection =
            PreviousMeasures[PreviousComponentIndex].MinimumUpProjection;
        int32 AnchorAnalysisIndex = ChildAnalysisIndices[0];
        for (int32 ChildOffset = 1;
             ChildOffset < ChildAnalysisIndices.Num();
             ++ChildOffset)
        {
            const int32 CandidateAnalysisIndex =
                ChildAnalysisIndices[ChildOffset];
            const FStagedComponentAnalysis& CurrentAnchor =
                StagedAnalyses[AnchorAnalysisIndex];
            const FStagedComponentAnalysis& CandidateAnchor =
                StagedAnalyses[CandidateAnalysisIndex];
            const bool bCurrentTouchesBase =
                CurrentAnchor.Measure.MinimumUpProjection <=
                    ParentBaseProjection +
                        Settings.ParentBaseContactToleranceCentimeters;
            const bool bCandidateTouchesBase =
                CandidateAnchor.Measure.MinimumUpProjection <=
                    ParentBaseProjection +
                        Settings.ParentBaseContactToleranceCentimeters;
            const FUnrealGeoTopologyComponent& CurrentAnchorComponent =
                StagedComponents[AnchorAnalysisIndex];
            const FUnrealGeoTopologyComponent& CandidateAnchorComponent =
                StagedComponents[CandidateAnalysisIndex];
            const bool bCandidateIsBetterAnchor =
                (bCandidateTouchesBase != bCurrentTouchesBase)
                    ? bCandidateTouchesBase
                    : (!FMath::IsNearlyEqual(
                            CandidateAnchor
                                .InheritedSurfaceAreaSquareCentimeters,
                            CurrentAnchor
                                .InheritedSurfaceAreaSquareCentimeters,
                            0.01)
                        ? CandidateAnchor
                                .InheritedSurfaceAreaSquareCentimeters >
                            CurrentAnchor
                                .InheritedSurfaceAreaSquareCentimeters
                        : CandidateAnchorComponent.MinimumStablePolygonId <
                            CurrentAnchorComponent.MinimumStablePolygonId);
            if (bCandidateIsBetterAnchor)
            {
                AnchorAnalysisIndex = CandidateAnalysisIndex;
            }
        }

        for (const int32 ChildAnalysisIndex : ChildAnalysisIndices)
        {
            if (ChildAnalysisIndex == AnchorAnalysisIndex ||
                !StagedComponents.IsValidIndex(ChildAnalysisIndex))
            {
                continue;
            }
            const FStagedComponentAnalysis& Analysis =
                StagedAnalyses[ChildAnalysisIndex];
            const FUnrealGeoTopologyComponent& Component =
                StagedComponents[ChildAnalysisIndex];
            const double HorizontalSurfaceRatio =
                Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters /
                Analysis.Measure.SurfaceAreaSquareCentimeters;
            const double ElevationAboveParentBase =
                Analysis.Measure.MinimumUpProjection - ParentBaseProjection;
            const bool bNewlyUnsupported =
                Analysis.bContainsCurrentGeneratedSurface &&
                Component.bClosed &&
                Component.SignedVolumeCubicCentimeters > 0.0 &&
                ElevationAboveParentBase >=
                    Settings.MinimumElevationAboveParentBaseCentimeters;
            if (!bNewlyUnsupported)
            {
                continue;
            }
            UnsupportedStagedComponentIndices.Add(ChildAnalysisIndex);
            if (Component.SignedVolumeCubicCentimeters <
                    Settings.MinimumVolumeCubicCentimeters ||
                Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters <
                    Settings.MinimumHorizontalSurfaceAreaSquareCentimeters ||
                HorizontalSurfaceRatio <
                    Settings.MinimumHorizontalSurfaceRatio)
            {
                continue;
            }

            FUnrealGeoStructuralCollapseCandidate& Candidate =
                OutResult.Candidates.AddDefaulted_GetRef();
            Candidate.PreviousComponentIndex = PreviousComponentIndex;
            Candidate.StagedComponentIndex = ChildAnalysisIndex;
            Candidate.AnchorStagedComponentIndex = AnchorAnalysisIndex;
            Candidate.MinimumStablePolygonId =
                Component.MinimumStablePolygonId;
            Candidate.InheritedSurfaceAreaSquareCentimeters =
                Analysis.InheritedSurfaceAreaSquareCentimeters;
            Candidate.HorizontalSurfaceAreaSquareCentimeters =
                Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters;
            Candidate.HorizontalSurfaceRatio = HorizontalSurfaceRatio;
            Candidate.ElevationAboveParentBaseCentimeters =
                ElevationAboveParentBase;
            Candidate.Reason =
                EUnrealGeoStructuralCollapseReason::ParentSplit;
            AddedCandidateStagedComponentIndices.Add(ChildAnalysisIndex);
        }
    }

    // A pillar and the slab it supports are often authored as separate closed
    // RF solids. Preserve that exact slab, but promote it when a current cut
    // disconnects every contact-reaching child of its prior support provider.
    for (const FStagedComponentAnalysis& Analysis : StagedAnalyses)
    {
        if (Analysis.PreviousComponentIndex == INDEX_NONE ||
            AddedCandidateStagedComponentIndices.Contains(
                Analysis.ComponentIndex) ||
            UnsupportedStagedComponentIndices.Contains(
                Analysis.ComponentIndex) ||
            !PreviousComponents.IsValidIndex(
                Analysis.PreviousComponentIndex) ||
            !PreviousMeasures.IsValidIndex(
                Analysis.PreviousComponentIndex) ||
            !StagedComponents.IsValidIndex(Analysis.ComponentIndex))
        {
            continue;
        }
        const TArray<int32>* CandidateDescendants =
            StagedChildrenByPreviousComponent.Find(
                Analysis.PreviousComponentIndex);
        if (!CandidateDescendants || CandidateDescendants->Num() != 1)
        {
            continue;
        }

        const FUnrealGeoTopologyComponent& PreviousComponent =
            PreviousComponents[Analysis.PreviousComponentIndex];
        const FUnrealGeoTopologyComponent& Component =
            StagedComponents[Analysis.ComponentIndex];
        const FStructuralComponentMeasure& PreviousMeasure =
            PreviousMeasures[Analysis.PreviousComponentIndex];
        const double HorizontalSurfaceRatio =
            Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters /
            Analysis.Measure.SurfaceAreaSquareCentimeters;
        const double RetainedSurfaceRatio =
            Analysis.InheritedSurfaceAreaSquareCentimeters /
            PreviousMeasure.SurfaceAreaSquareCentimeters;
        if (!PreviousComponent.bClosed ||
            PreviousComponent.SignedVolumeCubicCentimeters <= 0.0 ||
            !Component.bClosed ||
            Component.SignedVolumeCubicCentimeters <
                Settings.MinimumVolumeCubicCentimeters ||
            Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters <
                Settings.MinimumHorizontalSurfaceAreaSquareCentimeters ||
            HorizontalSurfaceRatio <
                Settings.MinimumHorizontalSurfaceRatio ||
            RetainedSurfaceRatio < 0.8 ||
            PreviousMeasure.DownwardSurfaceAreaSquareCentimeters <= 0.0)
        {
            continue;
        }

        double PreviousSupportArea = 0.0;
        double SupportingBaseProjection =
            TNumericLimits<double>::Max();
        int32 DamagedSupportingPreviousComponentIndex = INDEX_NONE;
        for (int32 ProviderIndex = 0;
             ProviderIndex < PreviousMeasures.Num();
             ++ProviderIndex)
        {
            if (ProviderIndex == Analysis.PreviousComponentIndex)
            {
                continue;
            }
            const double SupportArea = EstimateStructuralSupportArea(
                PreviousMeasure,
                PreviousMeasures[ProviderIndex],
                Settings.ParentBaseContactToleranceCentimeters);
            if (SupportArea <= 0.0)
            {
                continue;
            }
            PreviousSupportArea += SupportArea;
            SupportingBaseProjection = FMath::Min(
                SupportingBaseProjection,
                PreviousMeasures[ProviderIndex].MinimumUpProjection);
            if (DamagedSupportingPreviousComponentIndex == INDEX_NONE &&
                CurrentDamagedPreviousComponentIndices.Contains(
                    ProviderIndex))
            {
                DamagedSupportingPreviousComponentIndex = ProviderIndex;
            }
        }
        PreviousSupportArea = FMath::Min(
            PreviousSupportArea,
            PreviousMeasure.DownwardSurfaceAreaSquareCentimeters);
        const double PreviousSupportRatio = PreviousSupportArea /
            PreviousMeasure.DownwardSurfaceAreaSquareCentimeters;
        if (DamagedSupportingPreviousComponentIndex == INDEX_NONE ||
            PreviousSupportArea <
                Settings.MinimumPreviousSupportAreaSquareCentimeters ||
            PreviousSupportRatio <
                Settings.MinimumPreviousSupportRatio ||
            !FMath::IsFinite(SupportingBaseProjection))
        {
            continue;
        }

        double RemainingSupportArea = 0.0;
        for (const FStagedComponentAnalysis& ProviderAnalysis :
             StagedAnalyses)
        {
            if (ProviderAnalysis.ComponentIndex == Analysis.ComponentIndex ||
                UnsupportedStagedComponentIndices.Contains(
                    ProviderAnalysis.ComponentIndex))
            {
                continue;
            }
            RemainingSupportArea += EstimateStructuralSupportArea(
                Analysis.Measure,
                ProviderAnalysis.Measure,
                Settings.ParentBaseContactToleranceCentimeters);
        }
        RemainingSupportArea = FMath::Min(
            RemainingSupportArea,
            Analysis.Measure.DownwardSurfaceAreaSquareCentimeters);
        const double LostSupportRatio = 1.0 - FMath::Clamp(
            RemainingSupportArea / PreviousSupportArea,
            0.0,
            1.0);
        const double ElevationAboveSupportingBase =
            Analysis.Measure.MinimumUpProjection - SupportingBaseProjection;
        if (LostSupportRatio < Settings.MinimumLostSupportRatio ||
            ElevationAboveSupportingBase <
                Settings.MinimumElevationAboveParentBaseCentimeters)
        {
            continue;
        }

        FUnrealGeoStructuralCollapseCandidate& Candidate =
            OutResult.Candidates.AddDefaulted_GetRef();
        Candidate.PreviousComponentIndex =
            Analysis.PreviousComponentIndex;
        Candidate.StagedComponentIndex = Analysis.ComponentIndex;
        Candidate.SupportingPreviousComponentIndex =
            DamagedSupportingPreviousComponentIndex;
        Candidate.MinimumStablePolygonId = Component.MinimumStablePolygonId;
        Candidate.InheritedSurfaceAreaSquareCentimeters =
            Analysis.InheritedSurfaceAreaSquareCentimeters;
        Candidate.HorizontalSurfaceAreaSquareCentimeters =
            Analysis.Measure.HorizontalSurfaceAreaSquareCentimeters;
        Candidate.HorizontalSurfaceRatio = HorizontalSurfaceRatio;
        Candidate.ElevationAboveParentBaseCentimeters =
            ElevationAboveSupportingBase;
        Candidate.Reason =
            EUnrealGeoStructuralCollapseReason::LostExternalSupport;
        AddedCandidateStagedComponentIndices.Add(Analysis.ComponentIndex);
    }

    OutResult.Candidates.Sort([](
        const FUnrealGeoStructuralCollapseCandidate& A,
        const FUnrealGeoStructuralCollapseCandidate& B)
    {
        if (!FMath::IsNearlyEqual(
                A.HorizontalSurfaceAreaSquareCentimeters,
                B.HorizontalSurfaceAreaSquareCentimeters,
                0.01))
        {
            return A.HorizontalSurfaceAreaSquareCentimeters >
                B.HorizontalSurfaceAreaSquareCentimeters;
        }
        if (!FMath::IsNearlyEqual(
                A.ElevationAboveParentBaseCentimeters,
                B.ElevationAboveParentBaseCentimeters,
                0.01))
        {
            return A.ElevationAboveParentBaseCentimeters >
                B.ElevationAboveParentBaseCentimeters;
        }
        return A.MinimumStablePolygonId < B.MinimumStablePolygonId;
    });
    if (OutResult.Candidates.Num() > Settings.MaximumCandidates)
    {
        OutResult.Candidates.SetNum(
            Settings.MaximumCandidates,
            EAllowShrinking::No);
    }
    OutError.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    void AppendStructuralTestFace(
        FRedFactionMeshSection& Section,
        const FVector& A,
        const FVector& B,
        const FVector& C,
        const FVector& D,
        const FVector& Normal,
        const int32 SourceFaceIndex,
        const ERedFactionSurfaceProvenance Provenance,
        const EUnrealGeoDestructionPipeline Pipeline,
        const int32 OperationSequence)
    {
        const int32 BaseVertexIndex = Section.Positions.Num();
        Section.Positions.Append({A, B, C, D});
        Section.Normals.Append({Normal, Normal, Normal, Normal});
        Section.UV0.Append({
            FVector2D(0.0, 0.0),
            FVector2D(1.0, 0.0),
            FVector2D(1.0, 1.0),
            FVector2D(0.0, 1.0),
        });
        Section.Indices.Append({
            BaseVertexIndex + 0,
            BaseVertexIndex + 1,
            BaseVertexIndex + 2,
            BaseVertexIndex + 0,
            BaseVertexIndex + 2,
            BaseVertexIndex + 3,
        });
        Section.TriangleSourceFaceIndices.Append({
            SourceFaceIndex,
            SourceFaceIndex,
        });
        Section.TriangleSourceNormals.Append({Normal, Normal});
        Section.TrianglePortalValues.Append({0, 0});
        Section.TriangleSourceFaceFlags.Append({0, 0});
        Section.TriangleProvenance.Append({Provenance, Provenance});
        Section.TriangleUnrealGeoPipelines.Append({Pipeline, Pipeline});
        Section.TriangleUnrealGeoOperationSequences.Append({
            OperationSequence,
            OperationSequence,
        });
    }

    FRedFactionMeshSection BuildStructuralTestBox(
        const double MinimumZ,
        const double MaximumZ,
        const bool bGeneratedBottom,
        const bool bGeneratedTop,
        const int32 OperationSequence)
    {
        constexpr double MinimumX = -100.0;
        constexpr double MaximumX = 100.0;
        constexpr double MinimumY = -100.0;
        constexpr double MaximumY = 100.0;
        FRedFactionMeshSection Section;
        Section.TextureName = TEXT("rck_structural_test.tga");
        Section.SourceRoomIndex = 8;
        Section.SourceRoomId = 80;
        const auto AppendOriginalFace = [&Section](
            const FVector& A,
            const FVector& B,
            const FVector& C,
            const FVector& D,
            const FVector& Normal,
            const int32 SourceFaceIndex)
        {
            AppendStructuralTestFace(
                Section,
                A,
                B,
                C,
                D,
                Normal,
                SourceFaceIndex,
                ERedFactionSurfaceProvenance::OriginalWorld,
                EUnrealGeoDestructionPipeline::Unspecified,
                INDEX_NONE);
        };
        AppendOriginalFace(
            FVector(MaximumX, MinimumY, MinimumZ),
            FVector(MaximumX, MaximumY, MinimumZ),
            FVector(MaximumX, MaximumY, MaximumZ),
            FVector(MaximumX, MinimumY, MaximumZ),
            FVector::ForwardVector,
            100);
        AppendOriginalFace(
            FVector(MinimumX, MinimumY, MinimumZ),
            FVector(MinimumX, MinimumY, MaximumZ),
            FVector(MinimumX, MaximumY, MaximumZ),
            FVector(MinimumX, MaximumY, MinimumZ),
            -FVector::ForwardVector,
            101);
        AppendOriginalFace(
            FVector(MinimumX, MaximumY, MinimumZ),
            FVector(MinimumX, MaximumY, MaximumZ),
            FVector(MaximumX, MaximumY, MaximumZ),
            FVector(MaximumX, MaximumY, MinimumZ),
            FVector::RightVector,
            102);
        AppendOriginalFace(
            FVector(MinimumX, MinimumY, MinimumZ),
            FVector(MaximumX, MinimumY, MinimumZ),
            FVector(MaximumX, MinimumY, MaximumZ),
            FVector(MinimumX, MinimumY, MaximumZ),
            -FVector::RightVector,
            103);

        const auto AppendHorizontalFace = [
            &Section,
            OperationSequence](
                const FVector& A,
                const FVector& B,
                const FVector& C,
                const FVector& D,
                const FVector& Normal,
                const int32 SourceFaceIndex,
                const bool bGenerated)
        {
            AppendStructuralTestFace(
                Section,
                A,
                B,
                C,
                D,
                Normal,
                bGenerated ? INDEX_NONE : SourceFaceIndex,
                bGenerated
                    ? ERedFactionSurfaceProvenance::GeneratedCutter
                    : ERedFactionSurfaceProvenance::OriginalWorld,
                bGenerated
                    ? EUnrealGeoDestructionPipeline::Unreal
                    : EUnrealGeoDestructionPipeline::Unspecified,
                bGenerated ? OperationSequence : INDEX_NONE);
        };
        AppendHorizontalFace(
            FVector(MinimumX, MinimumY, MaximumZ),
            FVector(MaximumX, MinimumY, MaximumZ),
            FVector(MaximumX, MaximumY, MaximumZ),
            FVector(MinimumX, MaximumY, MaximumZ),
            FVector::UpVector,
            104,
            bGeneratedTop);
        AppendHorizontalFace(
            FVector(MinimumX, MinimumY, MinimumZ),
            FVector(MinimumX, MaximumY, MinimumZ),
            FVector(MaximumX, MaximumY, MinimumZ),
            FVector(MaximumX, MinimumY, MinimumZ),
            -FVector::UpVector,
            105,
            bGeneratedBottom);
        return Section;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FUnrealGeoStructuralCollapseTopologyAncestryTest,
    "UnrealRed.UnrealGeo.Chaos.StructuralCollapseTopologyAncestry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealGeoStructuralCollapseTopologyAncestryTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    constexpr int32 OperationSequence = 7;
    FString Error;
    FUnrealGeoTopologySnapshot PreviousSnapshot;
    FUnrealGeoTopologySnapshot StagedSnapshot;
    if (!TestTrue(
            TEXT("The pre-cut structural solid builds valid topology"),
            BuildRedFactionUnrealGeoTopologySnapshot(
                {BuildStructuralTestBox(
                    0.0,
                    300.0,
                    false,
                    false,
                    OperationSequence)},
                1000.0f,
                1,
                PreviousSnapshot,
                Error)) ||
        !TestTrue(
            TEXT("The staged support cut builds two exact closed solids"),
            BuildRedFactionUnrealGeoTopologySnapshot(
                {
                    BuildStructuralTestBox(
                        0.0,
                        100.0,
                        false,
                        true,
                        OperationSequence),
                    BuildStructuralTestBox(
                        200.0,
                        300.0,
                        true,
                        false,
                        OperationSequence),
                },
                1000.0f,
                2,
                StagedSnapshot,
                Error)))
    {
        AddError(Error);
        return false;
    }

    FUnrealGeoStructuralCollapseSettings Settings;
    FUnrealGeoStructuralCollapseResult Result;
    if (!TestTrue(
            TEXT("Unreal mode classifies the newly unsupported upper solid"),
            BuildRedFactionUnrealGeoStructuralCollapseCandidates(
                PreviousSnapshot,
                StagedSnapshot,
                EUnrealGeoDestructionPipeline::Unreal,
                OperationSequence,
                Settings,
                Result,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("One prior solid split"), Result.SplitParentComponentCount, 1);
    TestEqual(TEXT("Only the elevated child collapses"), Result.Candidates.Num(), 1);
    if (Result.Candidates.Num() == 1)
    {
        TestNotEqual(
            TEXT("The collapse candidate is not the grounded anchor"),
            Result.Candidates[0].StagedComponentIndex,
            Result.Candidates[0].AnchorStagedComponentIndex);
        TestTrue(
            TEXT("The candidate preserves substantial horizontal structure"),
            Result.Candidates[0]
                    .HorizontalSurfaceAreaSquareCentimeters >=
                Settings.MinimumHorizontalSurfaceAreaSquareCentimeters);
        TestTrue(
            TEXT("The candidate is elevated above the parent base"),
            Result.Candidates[0]
                    .ElevationAboveParentBaseCentimeters >=
                Settings.MinimumElevationAboveParentBaseCentimeters);
        TestEqual(
            TEXT("The direct fixture records split-parent causality"),
            Result.Candidates[0].Reason,
            EUnrealGeoStructuralCollapseReason::ParentSplit);
    }

    FUnrealGeoStructuralCollapseResult OriginalResult;
    TestTrue(
        TEXT("Original mode leaves decoded GeoMod component policy unchanged"),
        BuildRedFactionUnrealGeoStructuralCollapseCandidates(
            PreviousSnapshot,
            StagedSnapshot,
            EUnrealGeoDestructionPipeline::Original,
            OperationSequence,
            Settings,
            OriginalResult,
            Error));
    TestEqual(
        TEXT("Original mode never emits structural collapse candidates"),
        OriginalResult.Candidates.Num(),
        0);

    FUnrealGeoStructuralCollapseResult WrongOperationResult;
    TestTrue(
        TEXT("A different operation cannot claim an older generated cap"),
        BuildRedFactionUnrealGeoStructuralCollapseCandidates(
            PreviousSnapshot,
            StagedSnapshot,
            EUnrealGeoDestructionPipeline::Unreal,
            OperationSequence + 1,
            Settings,
            WrongOperationResult,
            Error));
    TestEqual(
        TEXT("Current-operation provenance is mandatory"),
        WrongOperationResult.Candidates.Num(),
        0);

    FUnrealGeoStructuralCollapseSettings OversizedThresholds = Settings;
    OversizedThresholds.MinimumHorizontalSurfaceAreaSquareCentimeters =
        1000000.0;
    FUnrealGeoStructuralCollapseResult ThresholdResult;
    TestTrue(
        TEXT("Structural area thresholds remain deterministic policy inputs"),
        BuildRedFactionUnrealGeoStructuralCollapseCandidates(
            PreviousSnapshot,
            StagedSnapshot,
            EUnrealGeoDestructionPipeline::Unreal,
            OperationSequence,
            OversizedThresholds,
            ThresholdResult,
            Error));
    TestEqual(
        TEXT("Sub-threshold solids remain static terrain"),
        ThresholdResult.Candidates.Num(),
        0);
    return !HasAnyErrors();
}
#endif
