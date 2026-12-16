#pragma once
#include "RedFactionNativeGeometryScene.h"

//Value frames for4D13C0's consumed constructor sweep. They are captured from
//the sole body24/current physics owner, not rebuilt from a render capsule.
struct FRedFactionNativeGeometrySweepRows
{
    FVector3f Right = FVector3f::ZeroVector;
    FVector3f Up = FVector3f::ZeroVector;
    FVector3f Forward = FVector3f::ZeroVector;
};
struct FRedFactionNativeGeometryShapeSphere
{
    FVector3f Offset = FVector3f::ZeroVector;
    float Radius = 0.0f;
};
struct FRedFactionNativeGeometryShapeSweepInput
{
    FVector3f Start = FVector3f::ZeroVector;
    FVector3f End = FVector3f::ZeroVector;
    FRedFactionNativeGeometrySweepRows CurrentRows;
    float BroadphaseRadius = 0.0f;
    uint32 QueryFlags = 0;
    TArray<FRedFactionNativeGeometryShapeSphere> Spheres;
};
struct FRedFactionNativeGeometryMoverSweepFrame
{
    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    FVector3f CurrentPosition = FVector3f::ZeroVector;
    FRedFactionNativeGeometrySweepRows CommonRows;
    FVector3f BoundsMinimum = FVector3f::ZeroVector;
    FVector3f BoundsMaximum = FVector3f::ZeroVector;
    FVector3f LinearVelocity = FVector3f::ZeroVector;
    bool bLinearVelocityKnown = false;
    uint32 CommonFlags = 0;
    uint32 CommonFlagsKnownMask = 0;
    //The constructor consumer needs fraction only. Preserve the distinct
    //handle availability instead of inventing a native generation handle.
    bool bNativeHandleKnown = false;
    uint32 NativeHandle = 0;
};
struct FRedFactionNativeGeometryShapeSweepResult
{
    bool bHit = false;
    FRedFactionNativeGeometrySphereContact Contact;
    TSharedPtr<const FRedFactionNativeGeometryScene> HitScene;
    int32 MoverIndex = INDEX_NONE;
    FVector3f OtherVelocity = FVector3f::ZeroVector;
    bool bOtherVelocityKnown = false;
    bool bNativeHandleKnown = false;
    uint32 NativeHandle = 0;
};
//Mover order is the represented native type9 ring order supplied by the
//provider. INOUT contact fraction is seeded once and retained across spheres.
ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometryShape(
    const FRedFactionNativeGeometryShapeSweepInput& Inputs,
    TConstArrayView<FRedFactionNativeGeometryMoverSweepFrame> Movers,
    const TSharedPtr<const FRedFactionNativeGeometryScene>& World,
    FRedFactionNativeGeometryFaceCache& Cache,
    FRedFactionNativeGeometryShapeSweepResult& InOutResult, FString& OutError,
    IRedFactionNativeGeometryAlphaSampler* Alpha = nullptr);
//4D98A0 publishes the BODY origin interpolation, not Contact.Position.
FVector3f RedFactionNativeGeometrySnapdownPosition(
    const FVector3f& Start, const FVector3f& End, float Fraction);
