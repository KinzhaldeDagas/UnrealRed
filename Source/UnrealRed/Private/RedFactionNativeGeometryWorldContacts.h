#pragma once

#include "RedFactionNativeGeometryShapeSweep.h"

//4D36F0's continuous world-contact pass. These are complete owned value
//frames, not a constructor4D13C0 sweep with different arguments.
struct FRedFactionNativeGeometryWorldContactFaceMetadata
{
    bool bMaterialKnown = false;
    int32 Material464 = INDEX_NONE;
    bool bRawMaterialKnown = false;
    int32 RawMaterial488 = INDEX_NONE;
    bool bNativeFaceKnown = false;
    uint32 NativeFace496 = 0;
};
struct FRedFactionNativeGeometryWorldContactSolid
{
    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    //Optional, indexed by the retained Scene face ordinal. Empty does not
    //mean native bitmap/material -1. Scene identity is checked on lookup.
    TArray<FRedFactionNativeGeometryWorldContactFaceMetadata> FaceMetadata;
};
struct FRedFactionNativeGeometryWorldContactMover
{
    FRedFactionNativeGeometryWorldContactSolid Solid;
    FVector3f CurrentPosition228 = FVector3f::ZeroVector;
    FVector3f PredictedPosition240 = FVector3f::ZeroVector;
    FRedFactionNativeGeometrySweepRows Common72;
    float Remaining432 = 0.0f;
    bool bCurrentPoseKnown = false;
    bool bPredictedPositionKnown = false;
    bool bRemainingKnown = false;
    FVector3f BoundsMinimum400 = FVector3f::ZeroVector;
    FVector3f BoundsMaximum412 = FVector3f::ZeroVector;
    bool bBoundsKnown = false;
    uint32 CommonFlags124 = 0, CommonFlagsKnownMask = 0;
    FVector3f LinearVelocity324 = FVector3f::ZeroVector;
    bool bLinearVelocityKnown = false;
    uint32 NativeHandle44 = 0;
    bool bNativeHandleKnown = false;
};
struct FRedFactionNativeGeometryWorldContactInput
{
    //The provider admits the complete source physics value frame. Defaults
    //are not a fabricated source trajectory or no-contact result.
    bool bSourceKnown = false;
    int32 CommonType36 = 0;
    uint32 PhysicsFlags424 = 0, PhysicsFlagsKnownMask = 0;
    FVector3f CurrentPosition228 = FVector3f::ZeroVector;
    FVector3f PredictedPosition240 = FVector3f::ZeroVector;
    FRedFactionNativeGeometrySweepRows Current252, Predicted288;
    float EnclosingRadius384 = 0.0f;
    uint32 QueryFlags428 = 0;
    float Remaining432 = 0.0f;
    float MaximumFraction460 = 0.0f;
    FVector3f BoundsMinimum400 = FVector3f::ZeroVector;
    FVector3f BoundsMaximum412 = FVector3f::ZeroVector;
    TArray<FRedFactionNativeGeometryShapeSphere> Spheres;
};
struct FRedFactionNativeGeometryWorldContactResult
{
    bool bGeometryComplete = false, bHit = false;
    int32 CandidateCount = 0;
    //Bounds are an independently committed native prefix, even if a mover
    //hit was discarded from the near-time bucket or a later provider fails.
    bool bBoundsChanged = false;
    FVector3f BoundsMinimum400 = FVector3f::ZeroVector;
    FVector3f BoundsMaximum412 = FVector3f::ZeroVector;
    FRedFactionNativeGeometrySphereContact Contact;
    bool bMaterialKnown = false;
    int32 Material464 = INDEX_NONE;
    bool bRawMaterialKnown = false;
    int32 RawMaterial488 = INDEX_NONE;
    bool bNativeFaceKnown = false;
    uint32 NativeFace496 = 0;
    bool bOtherVelocityKnown = false;
    FVector3f OtherVelocity472 = FVector3f::ZeroVector;
    bool bOtherHandleKnown = false;
    uint32 OtherHandle484 = 0;
    //These two writes are literal0 on a completed native contact. They are
    //distinct from entity current material4992 and sparse miss preservation.
    float Reciprocal468 = 0.0f;
    uint32 Liquid492 = 0, Extra500 = 0;
    bool bLiquidKnown = false;
    //Host face identity is retained even when an RF native pointer is unknown.
    TSharedPtr<const FRedFactionNativeGeometryScene> FaceScene;
    int32 FaceIndex = INDEX_NONE;
    bool HasCompleteNativePayload() const
    {
        return bGeometryComplete && (!bHit || (bMaterialKnown &&
            bRawMaterialKnown && bNativeFaceKnown && bOtherVelocityKnown &&
            bOtherHandleKnown && bLiquidKnown));
    }
};

//Ready denotes geometric completion. Callers separately consume the typed
//metadata knownness; no material/handle/native-pointer defaults are invented.
//The caller supplies the shared native-order cache. Native processed exits
//clear it; unavailable leaves preserve their already-completed bounds prefix.
ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometryWorldContacts(
    const FRedFactionNativeGeometryWorldContactInput& Input,
    TConstArrayView<FRedFactionNativeGeometryWorldContactMover> Movers,
    const FRedFactionNativeGeometryWorldContactSolid& World,
    FRedFactionNativeGeometryFaceCache& Cache,
    FRedFactionNativeGeometryWorldContactResult& InOutResult,
    FString& OutError, IRedFactionNativeGeometryAlphaSampler* Alpha = nullptr);
