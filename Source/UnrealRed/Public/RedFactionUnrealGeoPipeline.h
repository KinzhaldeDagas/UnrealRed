#pragma once

#include "CoreMinimal.h"
#include "RedFactionUnrealGeoPipeline.generated.h"

// This is deliberately separate from ERedFactionGraphicsPipeline. Graphics is
// a live presentation choice; UnrealGeo is immutable operation semantics.
UENUM(BlueprintType)
enum class EUnrealGeoDestructionPipeline : uint8
{
    // Records serialized before pipeline stamping have the zero value. They
    // were produced by UnrealRed's existing UnrealGeo implementation.
    Unspecified UMETA(Hidden),
    Original UMETA(DisplayName="Original"),
    Unreal UMETA(DisplayName="Unreal"),
};

// Version 1 used RF GeoRegion, duplicate, and operation-budget admission for
// both pipelines. Version 2 keeps that decoded policy in Original while Unreal
// admits all resident world geometry without gameplay destruction limits.
// Version 3 adds topology-authenticated structural collapse to Unreal only.
// Version 4 matches RF face-ray voting, nearest-hit ownership and retry order.
// Version 5 preserves ordered Boolean boundary corners and finite split intervals.
// Version 6 uses RF retry basis, projected containment and supporting-line boundary tests.
// Older histories retain their historical classifier/topology during replay.
inline constexpr int32 RedFactionUnrealGeoLegacyBoundedPipelineSemanticsVersion = 1;
inline constexpr int32 RedFactionUnrealGeoUnboundedWorldPolicySemanticsVersion = 2;
inline constexpr int32 RedFactionUnrealGeoStructuralCollapseSemanticsVersion = 3;
inline constexpr int32 RedFactionUnrealGeoVerifiedFragmentClassificationSemanticsVersion = 4;
inline constexpr int32 RedFactionUnrealGeoFiniteBoundarySemanticsVersion = 5;
inline constexpr int32 RedFactionUnrealGeoNativePolygonMathSemanticsVersion = 6;
inline constexpr int32 RedFactionUnrealGeoPipelineSemanticsVersion = 6;

inline EUnrealGeoDestructionPipeline ResolveRecordedUnrealGeoDestructionPipeline(
    const EUnrealGeoDestructionPipeline Pipeline)
{
    return Pipeline == EUnrealGeoDestructionPipeline::Original
        ? EUnrealGeoDestructionPipeline::Original
        : EUnrealGeoDestructionPipeline::Unreal;
}

inline bool UsesUnboundedUnrealGeoWorldPolicy(
    const EUnrealGeoDestructionPipeline Pipeline,
    const int32 PipelineSemanticsVersion =
        RedFactionUnrealGeoPipelineSemanticsVersion)
{
    return Pipeline == EUnrealGeoDestructionPipeline::Unreal &&
        PipelineSemanticsVersion >=
            RedFactionUnrealGeoUnboundedWorldPolicySemanticsVersion;
}

inline bool UsesUnrealGeoStructuralCollapse(
    const EUnrealGeoDestructionPipeline Pipeline,
    const int32 PipelineSemanticsVersion =
        RedFactionUnrealGeoPipelineSemanticsVersion)
{
    return Pipeline == EUnrealGeoDestructionPipeline::Unreal &&
        PipelineSemanticsVersion >=
            RedFactionUnrealGeoStructuralCollapseSemanticsVersion;
}

inline const TCHAR* DescribeUnrealGeoDestructionPipeline(
    const EUnrealGeoDestructionPipeline Pipeline)
{
    switch (ResolveRecordedUnrealGeoDestructionPipeline(Pipeline))
    {
    case EUnrealGeoDestructionPipeline::Original:
        return TEXT("Original");
    case EUnrealGeoDestructionPipeline::Unreal:
    default:
        return TEXT("Unreal");
    }
}
