#pragma once

#include "CoreMinimal.h"

/** The pose of one character while the Unreal look works on it, and what it remembers between frames. */
struct FRedFactionUnrealPose
{
    // The skeleton, found once per mesh. Bones not found stay INDEX_NONE.
    FString Skeleton;
    TArray<int32> Parents;
    TArray<int32> Order;
    TArray<int32> Spine;
    int32 Pelvis = INDEX_NONE;
    int32 Head = INDEX_NONE;
    int32 Hips[2] = {INDEX_NONE, INDEX_NONE};
    int32 Knees[2] = {INDEX_NONE, INDEX_NONE};
    int32 Feet[2] = {INDEX_NONE, INDEX_NONE};

    // This frame, in the space of the mesh and of each parent bone.
    TArray<FTransform> Model;
    TArray<FTransform> Local;
    FVector ModelFront = FVector(0.0, -1.0, 0.0);

    // Between frames.
    bool bRunning = false;
    FString LastKey;
    TArray<FQuat> LastLocal;
    TArray<FQuat> TakeOver;
    float TakeOverAge = 0.0f;
    FVector LastVelocity = FVector::ZeroVector;
    FVector Push = FVector::ZeroVector;
    FVector Lean = FVector::ZeroVector;
    FVector LeanSpeed = FVector::ZeroVector;
    FVector Hit = FVector::ZeroVector;
    FVector HitSpeed = FVector::ZeroVector;
    float Pitch = 0.0f;
    float Lift[2] = {0.0f, 0.0f};
    FVector Floor[2] = {FVector::UpVector, FVector::UpVector};
    float Sink = 0.0f;

    void Load(const TArray<FTransform>& InModel);
    // Brings along what hangs on a bone whose Model transform was changed.
    void Touch(int32 Bone);
    void Rotate(int32 Bone, const FQuat& Turn);
    // Bends one leg so that its foot moves by Raise and lies on the floor.
    bool PlantFoot(int32 Side, const FVector& Up, float Raise, const FVector& FloorNormal, float Share);
};
