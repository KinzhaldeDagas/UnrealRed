#pragma once

#include "CoreMinimal.h"
#include "RedFactionUnrealGeoDebrisGeometry.generated.h"

inline constexpr int32 UnrealGeoMaximumDetachedSolidSections = 32;
inline constexpr int32 UnrealGeoMaximumDetachedSolidVertices = 8192;
inline constexpr int32 UnrealGeoMaximumDetachedSolidTriangles = 4096;
inline constexpr int32 UnrealGeoMaximumDetachedSolidCollisionHulls = 256;

USTRUCT(BlueprintType)
struct FUnrealGeoDebrisMeshSection
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    FString TextureName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FVector> Positions;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<int32> Indices;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FVector> Normals;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FVector2D> UV0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    TArray<FLinearColor> VertexColors;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="Red Faction|UnrealGeo")
    bool bUseVertexColorsAsSurfaceShading = false;
};

struct FUnrealGeoValidatedDetachedSolid
{
    int64 GeometryHash = 0;
    int32 TriangleCount = 0;
    double SignedVolumeCubicCentimeters = 0.0;
    FBox LocalBounds = FBox(EForceInit::ForceInit);
    FVector InteriorKernelPoint = FVector::ZeroVector;
    bool bHasInteriorKernelPoint = false;
    // One hull for convex solids; exact kernel tetrahedra for admitted
    // star-shaped concave solids.
    TArray<TArray<FVector>> ConvexCollisionHulls;
    // Compatibility alias populated only by the one-hull convex path.
    TArray<FVector> ConvexCollisionVertices;
};

// Validates RF's exact connected shell contract. Callers authenticating terrain
// extraction may skip collision construction; physical debris callers require
// a bounded, volume-checked Chaos decomposition.
UNREALRED_API bool ValidateRedFactionUnrealGeoDetachedSolidGeometry(
    const TArray<FUnrealGeoDebrisMeshSection>& Sections,
    FUnrealGeoValidatedDetachedSolid& OutGeometry,
    FString& OutError,
    bool bBuildCollisionGeometry = true,
    double MinimumNormalWindingDot = 0.5,
    // Set by callers that turn away a solid without a kernel point: splitting
    // such a solid into hulls can take a minute, for nothing.
    bool bOnlyWithKernel = false);
