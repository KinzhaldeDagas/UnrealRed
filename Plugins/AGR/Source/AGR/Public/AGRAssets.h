#pragma once
#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "Engine/DataAsset.h"
#include "Engine/DeveloperSettings.h"
#include "GameFramework/Actor.h"
#include "AGRAssets.generated.h"

class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

UENUM(BlueprintType)
enum class EAGRMode : uint8
{
	Auto,         // chosen per mesh from confidence, depth and hard edges
	Shading,      // no geometry: normals, occlusion and roughness from the height
	Tessellation, // engine feature: Nanite moves its own micropolygons along the normal at run time
	OfflineMesh,  // our extension: new vertices, moved in any direction, then built as Nanite
	Hybrid        // offline mesh for broad shape, Nanite tessellation for what is finer
};

UENUM(BlueprintType)
enum class EAGRFidelity : uint8 { Physical, Enhanced, Dramatic };

UENUM(BlueprintType)
enum class EAGRCollision : uint8
{
	Original,   // simple shapes and triangles of the source mesh
	Simplified, // triangles of the new mesh within an error bound
	ConvexHulls // convex pieces of the new mesh through Geometry Script
};

UENUM(BlueprintType)
enum class EAGRTiling : uint8 { Auto, Repeats, Single };

USTRUCT(BlueprintType)
struct AGR_API FAGROptions
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "AGR") EAGRMode Mode = EAGRMode::Auto;
	UPROPERTY(EditAnywhere, Category = "AGR") EAGRFidelity Fidelity = EAGRFidelity::Enhanced;
	// Class per material slot name, or under * for all. Wins over names and pictures.
	UPROPERTY(EditAnywhere, Category = "AGR") TMap<FString, FString> Materials;
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 4)) float Macro = 1;
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 4)) float Meso = 1;
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 4)) float Micro = 1;
	// Times measured depth. 0 takes the fidelity's: 1, 2 or 3.5.
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 10)) float DepthScale = 0;
	// Hard limit of the whole range. 0 takes the class's own.
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 200)) float MaxDepthMm = 0;
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0, ClampMax = 1)) float PlaneQuantile = .75f;
	// Real size of one texture repeat. 0 measures it on the mesh.
	UPROPERTY(EditAnywhere, Category = "Relief", meta = (ClampMin = 0)) float TileMm = 0;
	UPROPERTY(EditAnywhere, Category = "Relief") EAGRTiling Tiling = EAGRTiling::Auto;
	UPROPERTY(EditAnywhere, Category = "Texture", meta = (ClampMin = 64, ClampMax = 4096)) int32 MaxTextureSize = 1024;
	UPROPERTY(EditAnywhere, Category = "Texture", meta = (ClampMin = 0.5)) float TargetTexelMm = 4;
	// Largest full size of all textures made for one mesh. Sizes are halved to fit.
	UPROPERTY(EditAnywhere, Category = "Texture", meta = (ClampMin = 1)) float MaxTextureMB = 24;
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ClampMin = 1000, ClampMax = 8000000)) int32 MaxTriangles = 400000;
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ClampMin = 0.05)) float TargetErrorMm = 1;
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ClampMin = 1)) float MinEdgeMm = 10;
	// Displacement fades to nothing over this distance where it would tear the surface.
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ClampMin = 0)) float SeamFalloffMm = 40;
	UPROPERTY(EditAnywhere, Category = "Mesh") bool bLockOpenEdges = true;
	UPROPERTY(EditAnywhere, Category = "Mesh") bool bMeshOcclusion = true;
	UPROPERTY(EditAnywhere, Category = "Collision") EAGRCollision Collision = EAGRCollision::Original;
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = 0.1)) float CollisionErrorMm = 5;
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = 1, ClampMax = 64)) int32 MaxHulls = 8;
	// Below this confidence a surface only gets shading.
	UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = 0, ClampMax = 1)) float MinConfidence = .5f;
	// Shallower relief than this is not worth geometry.
	UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = 0)) float MinDisplacementMm = 1.5f;

	float Depth() const { return DepthScale > 0 ? DepthScale : Fidelity == EAGRFidelity::Physical ? 1.f : Fidelity == EAGRFidelity::Enhanced ? 2.f : 3.5f; }
};

USTRUCT(BlueprintType)
struct AGR_API FAGRSurface
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, Category = "AGR") FString Slot;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FString Source;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FString Class;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float Confidence = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float ClassConfidence = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float StructureConfidence = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float ReferenceConfidence = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float ScaleConfidence = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FVector2f TileMm = FVector2f::ZeroVector;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float MinMm = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float MaxMm = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FVector3f LayerRmsMm = FVector3f::ZeroVector; // macro, meso, micro
	UPROPERTY(VisibleAnywhere, Category = "AGR") int32 Elements = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") int32 Fixtures = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float NormalErrorDeg = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float SeamRatio = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float BucketCm = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TArray<FString> References;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FString Note;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UMaterialInterface> Displaced;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UMaterialInterface> Shading;
};

/** One finished reconstruction. The source assets are only referenced, never changed. */
UCLASS(BlueprintType)
class AGR_API UAGRReconstruction : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category = "AGR") FString Identity;
	UPROPERTY(VisibleAnywhere, Category = "AGR") int32 AlgorithmVersion = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UStaticMesh> Source;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UStaticMesh> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "AGR") EAGRMode Mode = EAGRMode::Shading;
	UPROPERTY(VisibleAnywhere, Category = "AGR") FAGROptions Options;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TArray<FAGRSurface> Surfaces; // in slot order of Mesh
	UPROPERTY(VisibleAnywhere, Category = "AGR") int32 SourceTriangles = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") int32 Triangles = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") bool bTriangleBudgetHit = false;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float MaxErrorMm = 0; // what the mesh misses of the height it was made from
	UPROPERTY(VisibleAnywhere, Category = "AGR") int64 TextureBytes = 0;
	UPROPERTY(VisibleAnywhere, Category = "AGR") float LargestDisplacementCm = 0; // moved at run time by Nanite
	UPROPERTY(VisibleAnywhere, Category = "AGR") TArray<FString> Notes;
};

/** Leads from a generated mesh back to how it was made. */
UCLASS()
class AGR_API UAGRMeshData : public UAssetUserData
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UAGRReconstruction> Reconstruction;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Adaptive Geometric Reconstruction"))
class AGR_API UAGRSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	UPROPERTY(Config, EditAnywhere, Category = "Build") FAGROptions Defaults;
	UPROPERTY(Config, EditAnywhere, Category = "Build") FString OutputRoot = TEXT("/Game/AGR");
	// Run time limits. The rest falls back to shading, smallest on screen first.
	UPROPERTY(Config, EditAnywhere, Category = "Budget") bool bManageBudget = true;
	UPROPERTY(Config, EditAnywhere, Category = "Budget", meta = (ClampMin = 0)) int32 MaxDisplacedComponents = 96;
	UPROPERTY(Config, EditAnywhere, Category = "Budget", meta = (ClampMin = 1)) float MaxDisplacedTextureMB = 256;
	// A component whose deepest relief is smaller than this on screen is drawn flat.
	UPROPERTY(Config, EditAnywhere, Category = "Budget", meta = (ClampMin = 0)) float MinDisplacementPixels = 1;
	// Coarser micropolygons when the GPU is slower than this. 0 leaves r.Nanite.DicingRate alone.
	UPROPERTY(Config, EditAnywhere, Category = "Budget", meta = (ClampMin = 0)) float TargetGpuMs = 0;
	UPROPERTY(Config, EditAnywhere, Category = "Budget", meta = (ClampMin = 1, ClampMax = 16)) float MaxDicingRate = 6;
};

UENUM(BlueprintType)
enum class EAGRView : uint8 { Original, Reconstructed, SideBySide };

/** Shows the source and the result of one reconstruction in a level. */
UCLASS()
class AGR_API AAGRComparisonActor : public AActor
{
	GENERATED_BODY()
public:
	AAGRComparisonActor();
	virtual void OnConstruction(const FTransform& Transform) override;
	UFUNCTION(BlueprintCallable, Category = "AGR") void Show(UAGRReconstruction* InReconstruction, EAGRView InView, bool bInFlat = false);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "AGR") TObjectPtr<UAGRReconstruction> Reconstruction;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "AGR") EAGRView View = EAGRView::SideBySide;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "AGR") bool bFlat = false; // result with its shading only materials
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UStaticMeshComponent> Before;
	UPROPERTY(VisibleAnywhere, Category = "AGR") TObjectPtr<UStaticMeshComponent> After;
private:
	void Refresh();
};
