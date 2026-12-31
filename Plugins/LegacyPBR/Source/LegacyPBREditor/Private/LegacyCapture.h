#pragma once
#include "CoreMinimal.h"
class UMaterialInterface;
namespace LegacyCapture
{
bool Compare(const FString &Directory, const FString &Key, const FString &SourceFile,
             class UMaterialInterface *Instance);
}
