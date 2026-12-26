#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

using FRedFactionSkinWeights = TArray<TPair<int32, double>, TInlineAllocator<4>>;

/** One end of a cut limb, in the bind pose. */
struct FRedFactionLimbCap
{
    TArray<FVector> Positions;
    TArray<FVector2D> UVs;
    TArray<int32> Indices;
    TArray<FRedFactionSkinWeights> Weights;
    // One for each position.
    TArray<FVector> Normals;
    // The way the wound faces.
    FVector Normal = FVector::UpVector;
};

using FRedFactionReadSkin = TFunctionRef<bool(
    const FRedFactionMeshSection&, int32, FVector&, FVector&, FRedFactionSkinWeights&)>;

/**
 * Separates the skin that follows the given bones from the rest. Each side
 * then follows only its own bones, so that nothing stretches between them.
 * OutBodyCap closes the body and OutLimbCap the limb.
 */
bool CutRedFactionLimb(
    TArray<FRedFactionMeshSection>& Sections, const TBitArray<>& LimbBones, FRedFactionReadSkin ReadSkin,
    FRedFactionLimbCap& OutBodyCap, FRedFactionLimbCap& OutLimbCap);
