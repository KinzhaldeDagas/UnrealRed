#pragma once
#include "AGRCore.h"
#include "CoreMinimal.h"

class UMaterial;
class UMaterialInstanceConstant;
class UMaterialInterface;
class UTexture;
class UTexture2D;
struct FImage;

namespace AGRMaterials
{
// Magnitude is part of the compiled shader, so all surfaces share these few.
inline constexpr float Buckets[] = {1, 2, 4, 8, 16, 32};
float BucketFor(float MinCm, float MaxCm); // 0 when nothing fits

template <class T> T* New(const FString& Package);
bool Save(UObject* Asset);
UTexture2D* MakeTexture(const FString& Package, const FImage& Image, bool bNormal, bool bHeight, bool bWrap);
FString SharedName(); // differs with Substrate, where the graph differs
UMaterialInterface* Parent(const FString& Root, float BucketCm, bool bTwoSided, FString& Error); // 0 is flat
UTexture2D* PlateTexture(const FString& Root, const FString& Class, const agr::Priors& Data, FString& Error);
UMaterialInterface* Plain(const FString& Root, const FString& Package, UTexture* Color); // stand-in for the old look
bool Compiles(UMaterialInterface* Material, FString& Error);

inline constexpr float PlateMm = 256;
inline constexpr int32 PlateSize = 512;
} // namespace AGRMaterials
