#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "RedFactionUnrealGeoDebrisGeometry.h"
#include "RedFactionUnrealGeoTopology.h"

struct FUnrealGeoExtractedSolidPayload
{
    FVector SourceLocalCenter = FVector::ZeroVector;
    TArray<FUnrealGeoDebrisMeshSection> MeshSections;
    FUnrealGeoValidatedDetachedSolid ValidatedGeometry;
    // Unreal-only structural collapse promotes this exact terrain component to
    // Chaos. It does not replace or synthesize any source geometry.
    bool bStructuralCollapse = false;

    struct FSourceSectionTriangles
    {
        int32 SourceSectionIndex = INDEX_NONE;
        TArray<int32> TriangleIndices;
    };

    // Exact source ownership used to remove the promoted component from the
    // terrain transaction. Entries and triangle indices are ascending.
    TArray<FSourceSectionTriangles> SourceSectionTriangles;
};

// Converts one authenticated post-CSG topology component into centered debris
// mesh data. Source triangles and RF material attributes remain authoritative;
// invalid, open, inward, or disconnected solids fail closed. Physical collision
// decomposition is intentionally deferred until after terrain commit.
UNREALRED_API bool BuildRedFactionUnrealGeoDetachedSolidPayload(
    const TArray<FRedFactionMeshSection>& Sections,
    const FUnrealGeoTopologySnapshot& Snapshot,
    const FUnrealGeoTopologyComponent& Component,
    FUnrealGeoExtractedSolidPayload& OutPayload,
    FString& OutError);
