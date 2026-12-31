#pragma once
#include "AGRAssets.h"
#include "AGRCore.h"

class UTexture2D;

struct FAGRBuildResult
{
	UAGRReconstruction* Asset = nullptr;
	bool bReused = false;
	FString Error;
	double Seconds = 0, SurfaceSeconds = 0, MeshSeconds = 0, AssetSeconds = 0;
};

/** Makes new assets from old ones. Never writes to a source asset. */
namespace AGRBuilder
{
// The same source, options and algorithm give the same folder, which is reused.
AGREDITOR_API FAGRBuildResult Build(UStaticMesh* Source, const FAGROptions& Options, const FString& OutputRoot, const FString& PreviewDir = FString(), bool bRebuild = false);
// A plain box wall that wears one old texture, for textures without a mesh.
AGREDITOR_API UStaticMesh* MakePanel(const FString& OutputRoot, UTexture2D* Texture, float TileMm, FString& Error);
AGREDITOR_API UTexture2D* ImportPicture(const FString& OutputRoot, const FString& File, FString& Error);
AGREDITOR_API const agr::Priors* Priors(FString& Error);
} // namespace AGRBuilder
