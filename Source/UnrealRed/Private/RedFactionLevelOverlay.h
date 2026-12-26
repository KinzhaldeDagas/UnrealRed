#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

/** Where a placed picture lies once it is cut to the walls behind it. */
struct FRedFactionPlacedDecal
{
    int32 DecalIndex = INDEX_NONE;
    // The largest wall that carries it.
    FVector Center = FVector::ZeroVector;
    FVector Normal = FVector::UpVector;
    double Area = 0.0;
};

bool IsRedFactionBloodTextureName(const FString& TextureName);
bool IsRedFactionSandbagTextureName(const FString& TextureName);

/** Cuts every placed picture to the visible level faces inside its box. */
void BuildRedFactionLevelDecalSections(
    const TArray<FRedFactionLevelDecal>& Decals,
    const TArray<FRedFactionMeshSection>& LevelSections,
    TFunctionRef<bool(const FRedFactionLevelDecal&)> IsWanted,
    TArray<FRedFactionMeshSection>& OutSections,
    TArray<FRedFactionPlacedDecal>& OutPlaced);

/** The bag at a place on the sandbag picture. */
struct FRedFactionSandbagPlace
{
    int32 Row = 0;
    int32 Bag = 0;
    // From one tied end to the other, and from the upper to the lower side: -1 to 1.
    double Along = 0.0;
    double Across = 0.0;
    // How far it stands out, from 0 to 1.
    double Height = 0.0;
};
FRedFactionSandbagPlace ResolveRedFactionSandbag(const FVector2D& UV, bool bTop);

/** Rounded bags in front of the flat faces that only carry a picture of them. */
void BuildRedFactionSandbagSections(
    const TArray<FRedFactionMeshSection>& LevelSections, TArray<FRedFactionMeshSection>& OutSections);
