#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// Schema 6 retains raw RF plane-normal Y for projected-shadow admission.
// Schema 5 added deterministic one-grid endpoint reconciliation before
// half-edge pairing so repeated Boolean cuts cannot accumulate open seams.
inline constexpr int32 RedFactionUnrealGeoTopologySchemaVersion = 6;
inline constexpr double RedFactionUnrealGeoTopologyPositionScale = 100.0;
inline constexpr int32 RedFactionGeoModTerrainExcludedFaceFlags = 0x0c;

struct FUnrealGeoTopologyVertex
{
    FVector Position = FVector::ZeroVector;
    int32 FirstOutgoingHalfEdgeIndex = INDEX_NONE;
};

struct FUnrealGeoTopologyHalfEdge
{
    int32 OriginVertexIndex = INDEX_NONE;
    int32 NextHalfEdgeIndex = INDEX_NONE;
    int32 TwinHalfEdgeIndex = INDEX_NONE;
    int32 PolygonIndex = INDEX_NONE;
};

struct FUnrealGeoTopologyPolygon
{
    uint64 StableId = 0;
    int32 FirstHalfEdgeIndex = INDEX_NONE;
    int32 HalfEdgeCount = 0;
    int32 OwnerChunkIndex = INDEX_NONE;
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
    // RF Face+0x04 is the stored plane normal's Y component. RF is Y-up;
    // converted source normals carry it in Z. Shadow admission reads that
    // scalar before any normalization, independently of topology's unit normal.
    float RfPlaneNormalY = 0.0f;
    FIntVector OwnerCell = FIntVector::ZeroValue;
    FBox Bounds = FBox(EForceInit::ForceInit);
    FString TextureName;
    bool bRecoveredSourceLoop = false;
};

struct FUnrealGeoTopologyChunk
{
    int64 Generation = 0;
    FIntVector Cell = FIntVector::ZeroValue;
    FBox Bounds = FBox(EForceInit::ForceInit);
    TArray<int32> OwnedPolygonIndices;
    TArray<int32> GhostPolygonIndices;
    TArray<int32> NeighborChunkIndices;
};

struct FUnrealGeoTopologyDelta
{
    int64 PreviousGeneration = 0;
    int64 StagedGeneration = 0;
    int64 PreviousTopologyHash = 0;
    int64 StagedTopologyHash = 0;
    int32 AddedPolygonCount = 0;
    int32 RemovedPolygonCount = 0;
    int32 RetainedPolygonCount = 0;
    int32 MetadataChangedPolygonCount = 0;
    FBox ChangedBounds = FBox(EForceInit::ForceInit);
    TArray<FIntVector> DirtyCells;

    void Reset()
    {
        *this = FUnrealGeoTopologyDelta();
    }
};

struct FUnrealGeoTopologyComponent
{
    int32 ComponentIndex = INDEX_NONE;
    int32 SeedPolygonIndex = INDEX_NONE;
    uint64 MinimumStablePolygonId = 0;
    int32 UnpairedHalfEdgeCount = 0;
    double SurfaceAreaSquareCentimeters = 0.0;
    double SignedVolumeCubicCentimeters = 0.0;
    FBox Bounds = FBox(EForceInit::ForceInit);
    TArray<int32> PolygonIndices;
    bool bClosed = false;
};

struct FUnrealGeoRfTerrainComponent
{
    int32 ComponentIndex = INDEX_NONE;
    int32 SeedPolygonIndex = INDEX_NONE;
    uint64 MinimumStablePolygonId = 0;
    int32 UnpairedHalfEdgeCount = 0;
    double SurfaceAreaSquareCentimeters = 0.0;
    double SignedVolumeCubicCentimeters = 0.0;
    FBox Bounds = FBox(EForceInit::ForceInit);
    TArray<int32> PolygonIndices;
    bool bLargestTerrainComponent = false;
    bool bClosed = false;
    bool bPassesRfShellValidation = false;
    bool bAcceptedDetachedCandidate = false;
};

struct FUnrealGeoRfTerrainClassification
{
    int32 EligiblePolygonCount = 0;
    int32 IneligiblePolygonCount = 0;
    int32 LargestTerrainComponentIndex = INDEX_NONE;
    int32 AcceptedDetachedComponentCount = 0;
    int32 RejectedShellComponentCount = 0;
    TArray<FUnrealGeoRfTerrainComponent> Components;
};

struct FUnrealGeoTopologySnapshot
{
    int32 SchemaVersion = RedFactionUnrealGeoTopologySchemaVersion;
    int64 Generation = 0;
    int64 TopologyHash = 0;
    int32 RecoveredSourcePolygonCount = 0;
    int32 SourceTriangleFallbackPolygonCount = 0;
    int32 GeneratedPolygonCount = 0;
    int32 BoundaryEdgeCount = 0;
    int32 NonManifoldEdgeCount = 0;
    int32 OrientationConflictEdgeCount = 0;
    TArray<FUnrealGeoTopologyVertex> Vertices;
    TArray<FUnrealGeoTopologyHalfEdge> HalfEdges;
    TArray<FUnrealGeoTopologyPolygon> Polygons;
    TArray<FUnrealGeoTopologyChunk> Chunks;

    void Reset()
    {
        *this = FUnrealGeoTopologySnapshot();
    }
};

// Source records with no triangle area on RF/UnrealGeo's deterministic
// 0.01 cm grid cannot contribute a Boolean boundary or a topology polygon.
UNREALRED_API bool IsRedFactionUnrealGeoSourcePolygonRepresentable(
    TConstArrayView<FVector> Positions);

UNREALRED_API bool BuildRedFactionUnrealGeoTopologySnapshot(
    const TArray<FRedFactionMeshSection>& Sections,
    float ChunkSize,
    int64 Generation,
    FUnrealGeoTopologySnapshot& OutSnapshot,
    FString& OutError);

UNREALRED_API bool ValidateRedFactionUnrealGeoTopologySnapshot(
    const FUnrealGeoTopologySnapshot& Snapshot,
    FString& OutError);

// Flood-fills the validated half-edge graph through reciprocal twins. Results
// are ordered by stable polygon identity rather than traversal allocation.
UNREALRED_API bool BuildRedFactionUnrealGeoTopologyComponents(
    const FUnrealGeoTopologySnapshot& Snapshot,
    TArray<FUnrealGeoTopologyComponent>& OutComponents,
    FString& OutError);

// Mirrors RF.exe 0x0051B320: filter faces through 0x00517CC0, flood-fill
// shared-vertex incidence, preserve the first strictly largest component, and
// run RF's outside-to-face shell ray on every smaller component. Exact Chaos
// extraction still requires the stricter reciprocal-edge component contract.
UNREALRED_API bool BuildRedFactionUnrealGeoTerrainComponentClassification(
    const FUnrealGeoTopologySnapshot& Snapshot,
    FUnrealGeoRfTerrainClassification& OutClassification,
    FString& OutError);

UNREALRED_API bool BuildRedFactionUnrealGeoTopologyDelta(
    const FUnrealGeoTopologySnapshot& PreviousSnapshot,
    const FUnrealGeoTopologySnapshot& StagedSnapshot,
    const FBox& MutationBounds,
    float BoundsTolerance,
    FUnrealGeoTopologyDelta& OutDelta,
    FString& OutError);
