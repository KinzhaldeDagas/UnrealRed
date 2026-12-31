#pragma once

#include "RedFactionLimbCut.h"

/** Moves a bind position and normal to where the skin is now. */
using FRedFactionPoseSkin = TFunctionRef<void(FVector& Position, FVector& Normal, const FRedFactionSkinWeights& Weights)>;

struct FRedFactionWoundRay
{
    FVector Point = FVector::ZeroVector;
    FVector Direction = FVector::ForwardVector;
    float Radius = 8.0f;
    // Where the shot leaves the body again, instead of where it enters.
    bool bExit = false;
};

/**
 * Lifts the piece of skin around a wound off the body, so that blood can be
 * drawn on it. It follows the same bones as the skin below. The middle of its
 * picture is the wound and V runs towards Down.
 */
bool BuildRedFactionWoundPatch(const TArray<FRedFactionMeshSection>& Sections, FRedFactionReadSkin ReadSkin,
    FRedFactionPoseSkin PoseSkin, const FRedFactionWoundRay& Ray, const FVector& Down,
    FRedFactionLimbCap& OutPatch, FVector& OutPoint);

/** Another limb was cut off as well: the end of a cut stays whole with the side that carries most of it. */
void KeepRedFactionCapOnOneSide(FRedFactionLimbCap& Cap, const TBitArray<>& LimbBones);

/** A limb was cut off: no patch may stretch between it and the body. */
void SplitRedFactionWoundPatch(FRedFactionLimbCap& Patch, const TBitArray<>& LimbBones, bool bDropLimb);
