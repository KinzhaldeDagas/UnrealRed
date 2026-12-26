#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

enum class ERedFactionRagdollPart : uint8
{
    Other,
    // Fingers, toes, jaws and loose clothing follow the part they sit on.
    Detail,
    Core,
    Spine,
    Head,
    UpperArm,
    LowerArm,
    Hand,
    UpperLeg,
    LowerLeg,
    Foot,
};

/** One capsule of a ragdoll and the joint that ties it to its parent. */
struct FRedFactionRagdollBody
{
    int32 BoneIndex = INDEX_NONE;
    int32 ParentBody = INDEX_NONE;
    ERedFactionRagdollPart Part = ERedFactionRagdollPart::Other;
    float Radius = 6.0f;
    float HalfHeight = 6.0f;
    float MassKg = 3.0f;
    // The capsule in the space of its bone; its length runs along Z.
    FTransform Capsule = FTransform::Identity;

    // The joint sits at the bone. X runs along the limb and Z is the axis of
    // Swing1; both frames meet in the middle of the allowed range.
    FTransform JointInParentBone = FTransform::Identity;
    FTransform JointInBone = FTransform::Identity;
    float Swing1Degrees = 45.0f;
    float Swing2Degrees = 45.0f;
    float TwistDegrees = 30.0f;
};

/**
 * Physics bodies for a Red Faction skeleton, which brings none of its own.
 * Built in the bind pose, so that a knee bends like a knee whatever pose a
 * character died in. Models stand along Z and face -Y.
 */
struct FRedFactionRagdollRig
{
    static constexpr int32 MaximumBodies = 20;

    TArray<FRedFactionRagdollBody> Bodies;
    // The body that carries each bone.
    TArray<int32> BodyOfBone;
    // Parts that already touch by design and must not push each other apart.
    TArray<FIntPoint> IgnoredPairs;

    static ERedFactionRagdollPart ClassifyBone(const FString& BoneName);
    static bool Build(
        const TArray<FRedFactionMeshBone>& Bones,
        const TArray<FTransform>& BindTransforms,
        // Bind positions of the vertices that mostly follow each bone.
        const TArray<TArray<FVector>>& VerticesByBone,
        int32 RootBoneIndex,
        FRedFactionRagdollRig& OutRig);

    // How deep two capsules reach into each other, in centimetres.
    static double CapsuleOverlap(
        const FTransform& First, float FirstRadius, float FirstHalfHeight,
        const FTransform& Second, float SecondRadius, float SecondHalfHeight);
};
