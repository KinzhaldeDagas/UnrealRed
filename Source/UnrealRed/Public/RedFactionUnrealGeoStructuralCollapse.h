#pragma once

#include "CoreMinimal.h"
#include "RedFactionUnrealGeoPipeline.h"
#include "RedFactionUnrealGeoTopology.h"

struct FUnrealGeoStructuralCollapseSettings
{
    // All measurements are in the imported level's local centimeter space.
    FVector LocalUp = FVector::UpVector;
    double MinimumHorizontalSurfaceAreaSquareCentimeters = 25000.0;
    double MinimumHorizontalSurfaceRatio = 0.20;
    double MinimumVolumeCubicCentimeters = 125000.0;
    double MinimumElevationAboveParentBaseCentimeters = 75.0;
    double ParentBaseContactToleranceCentimeters = 2.0;
    double HorizontalNormalMinimumDot = 0.65;
    double MinimumPreviousSupportAreaSquareCentimeters = 2500.0;
    double MinimumPreviousSupportRatio = 0.05;
    double MinimumLostSupportRatio = 0.75;
    int32 MaximumCandidates = 8;
};

enum class EUnrealGeoStructuralCollapseReason : uint8
{
    ParentSplit,
    LostExternalSupport,
};

struct FUnrealGeoStructuralCollapseCandidate
{
    int32 PreviousComponentIndex = INDEX_NONE;
    int32 StagedComponentIndex = INDEX_NONE;
    int32 AnchorStagedComponentIndex = INDEX_NONE;
    int32 SupportingPreviousComponentIndex = INDEX_NONE;
    uint64 MinimumStablePolygonId = 0;
    double InheritedSurfaceAreaSquareCentimeters = 0.0;
    double HorizontalSurfaceAreaSquareCentimeters = 0.0;
    double HorizontalSurfaceRatio = 0.0;
    double ElevationAboveParentBaseCentimeters = 0.0;
    EUnrealGeoStructuralCollapseReason Reason =
        EUnrealGeoStructuralCollapseReason::ParentSplit;
};

struct FUnrealGeoStructuralCollapseResult
{
    int32 SplitParentComponentCount = 0;
    int32 ExaminedStagedComponentCount = 0;
    TArray<FUnrealGeoStructuralCollapseCandidate> Candidates;
};

// Detects an elevated exact solid that became unsupported by the current
// Unreal cut. Stable polygon ancestry proves either a direct parent split or
// loss of a separate pre-cut support; Original mode always returns no result.
UNREALRED_API bool BuildRedFactionUnrealGeoStructuralCollapseCandidates(
    const FUnrealGeoTopologySnapshot& PreviousSnapshot,
    const FUnrealGeoTopologySnapshot& StagedSnapshot,
    EUnrealGeoDestructionPipeline Pipeline,
    int32 CurrentOperationSequence,
    const FUnrealGeoStructuralCollapseSettings& Settings,
    FUnrealGeoStructuralCollapseResult& OutResult,
    FString& OutError);
