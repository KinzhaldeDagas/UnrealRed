#pragma once
#include "CoreMinimal.h"

class UMaterialFunction;
class UMaterial;
class UMaterialParameterCollection;
class URuntimeVirtualTexture;
class UTexture2D;
namespace LegacyGraph
{
using FMaps = TMap<FName, class UTexture2D *>;
void DetailFunction(class UMaterialFunction *Function);
void Master(class UMaterial *Material, const FMaps &Textures, class UMaterialFunction *Function,
            class UMaterialParameterCollection *Weather, class URuntimeVirtualTexture *RVT, FString Mode,
            FString Profile, FString Relief, float DepthCm);
void Lean(UMaterial *M, const FMaps &Maps);
} // namespace LegacyGraph
