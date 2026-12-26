#include "RedFactionBrowserCharacter.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGameSettings.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionRagdollRig.h"
#include "TwoBoneIK.h"

// The Unreal look works on the pose after the original's clips are mixed: feet
// stand on the floor that is there, the upper body follows the aim, turns and
// stops have weight, hits push, and a new clip takes over without a jump. The
// Original look never comes here.

namespace RedFactionUnrealPosePrivate
{
    constexpr float FarthestCentimeters = 4500.0f;
    constexpr float HighestStepCentimeters = 38.0f;
    constexpr float TakeOverSeconds = 0.18f;

    int32 FindBone(const TArray<FRedFactionMeshBone>& Bones, const ERedFactionRagdollPart Part, const int32 Below = INDEX_NONE)
    {
        const auto Hangs = [&Bones, Below](int32 Bone)
        {
            for (int32 Steps = 0; Bones.IsValidIndex(Bone) && Steps < Bones.Num(); ++Steps, Bone = Bones[Bone].ParentIndex)
                if (Bone == Below) return true;
            return false;
        };
        for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
            if (FRedFactionRagdollRig::ClassifyBone(Bones[Bone].Name) == Part && (Below == INDEX_NONE || Hangs(Bone))) return Bone;
        return INDEX_NONE;
    }

    // A spring that settles without swinging back more than once.
    void Settle(FVector& Value, FVector& Speed, const FVector& Goal, const float Stiffness, const float Damping, const float Seconds)
    {
        float Left = FMath::Min(Seconds, 0.1f);
        while (Left > 0.0f)
        {
            const float Step = FMath::Min(Left, 1.0f / 120.0f);
            Speed += ((Goal - Value) * Stiffness - Speed * Damping) * Step;
            Value += Speed * Step;
            Left -= Step;
        }
    }
}

void FRedFactionUnrealPose::Rotate(const int32 Bone, const FQuat& Turn)
{
    if (!Model.IsValidIndex(Bone)) return;
    Model[Bone].SetRotation((Turn * Model[Bone].GetRotation()).GetNormalized());
    Touch(Bone);
}

void FRedFactionUnrealPose::Touch(const int32 Bone)
{
    // Everything that hangs on the bone comes along.
    const int32 Parent = Parents[Bone];
    Local[Bone] = Model.IsValidIndex(Parent) ? Model[Bone].GetRelativeTransform(Model[Parent]) : Model[Bone];
    bool bBelow = false;
    for (const int32 Next : Order)
    {
        if (Next == Bone) { bBelow = true; continue; }
        if (bBelow && Model.IsValidIndex(Parents[Next])) Model[Next] = Local[Next] * Model[Parents[Next]];
    }
}

void FRedFactionUnrealPose::Load(const TArray<FTransform>& InModel)
{
    Model = InModel;
    Local.SetNum(Model.Num());
    for (int32 Bone = 0; Bone < Model.Num(); ++Bone)
        Local[Bone] = Model.IsValidIndex(Parents[Bone]) ? Model[Bone].GetRelativeTransform(Model[Parents[Bone]]) : Model[Bone];
}

bool FRedFactionUnrealPose::PlantFoot(const int32 Side, const FVector& Up, const float Raise, const FVector& FloorNormal, const float Share)
{
    const int32 Hip = Hips[Side], Knee = Knees[Side], Foot = Feet[Side];
    if (Hip == INDEX_NONE || Knee == INDEX_NONE || Foot == INDEX_NONE) return false;
    const FVector Goal = Model[Foot].GetLocation() + Up * Raise;
    const FQuat FootTurn = Model[Foot].GetRotation();
    FTransform Thigh = Model[Hip], Shin = Model[Knee], End = Model[Foot];
    // The knee keeps bending the way the clip bends it, or to the front.
    const FVector Straight = (End.GetLocation() - Thigh.GetLocation()).GetSafeNormal();
    FVector Bend = Shin.GetLocation() - Thigh.GetLocation();
    Bend -= Straight * FVector::DotProduct(Bend, Straight);
    const FVector Front = FVector::VectorPlaneProject(ModelFront, Up).GetSafeNormal();
    const FVector Pole = Shin.GetLocation() + (Bend.Size() > 1.0 ? Bend.GetSafeNormal() : Front) * 40.0;
    AnimationCore::SolveTwoBoneIK(Thigh, Shin, End, Pole, Goal, false, 1.0, 1.0);
    if (Thigh.ContainsNaN() || Shin.ContainsNaN() || End.ContainsNaN()) return false;
    Model[Hip] = Thigh; Touch(Hip);
    Model[Knee] = Shin; Touch(Knee);
    // The sole lies on the slope, whatever the shin does.
    const FQuat Tilt = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Up, FloorNormal), Share);
    Model[Foot].SetRotation((Tilt * FootTurn).GetNormalized());
    Touch(Foot);
    return true;
}

void ARedFactionBrowserCharacter::PushUnrealPose(const FVector& WorldDirection, const float Damage)
{
    // Speed in radians per second, about the axis across the push.
    const FVector Flat = WorldDirection.GetSafeNormal2D();
    if (Flat.IsNearlyZero() || !(Damage > 0.0f)) return;
    UnrealPose.HitSpeed += FVector(Flat.X, Flat.Y, 0.0) * FMath::Clamp(Damage * 0.12f, 0.6f, 4.5f);
}

void ARedFactionBrowserCharacter::RefineUnrealPose(const float DeltaSeconds)
{
    using namespace RedFactionUnrealPosePrivate;
    FRedFactionUnrealPose& Pose = UnrealPose;
    UWorld* World = GetWorld();
    const APlayerController* Viewer = World ? World->GetFirstPlayerController() : nullptr;
    const TArray<FRedFactionMeshBone>& Bones = LoadedVisualMeshAsset->Bones;
    const float Distance = Viewer && Viewer->PlayerCameraManager
        ? static_cast<float>(FVector::Dist(Viewer->PlayerCameraManager->GetCameraLocation(), GetActorLocation())) : FarthestCentimeters;
    // One's own body carries the camera and is not seen.
    if (!World || Distance >= FarthestCentimeters || IsCombatDead() || bUnrealRagdollActive ||
        (IsPlayerControlled() && IsLocallyControlled()) || CurrentBoneTransforms.Num() != Bones.Num() ||
        BoneEvaluationOrder.Num() != Bones.Num() ||
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) != ERedFactionGraphicsPipeline::Unreal ||
        FRedFactionGameSettings::Get(ERedFactionSetting::UnrealAnimation) < 0.5f)
    {
        Pose.bRunning = false;
        return;
    }
    if (Pose.Skeleton != LoadedCharacterMeshFileName || Pose.Parents.Num() != Bones.Num())
    {
        Pose = FRedFactionUnrealPose();
        Pose.Skeleton = LoadedCharacterMeshFileName;
        for (const FRedFactionMeshBone& Bone : Bones) Pose.Parents.Add(Bone.ParentIndex);
        Pose.Order = BoneEvaluationOrder;
        Pose.Pelvis = FindBone(Bones, ERedFactionRagdollPart::Core);
        Pose.Head = FindBone(Bones, ERedFactionRagdollPart::Head);
        for (const int32 Bone : BoneEvaluationOrder)
            if (FRedFactionRagdollRig::ClassifyBone(Bones[Bone].Name) == ERedFactionRagdollPart::Spine && Pose.Spine.Num() < 3) Pose.Spine.Add(Bone);
        int32 Side = 0;
        for (int32 Bone = 0; Bone < Bones.Num() && Side < 2; ++Bone)
        {
            if (FRedFactionRagdollRig::ClassifyBone(Bones[Bone].Name) != ERedFactionRagdollPart::UpperLeg) continue;
            const int32 Knee = FindBone(Bones, ERedFactionRagdollPart::LowerLeg, Bone);
            const int32 Foot = Knee == INDEX_NONE ? INDEX_NONE : FindBone(Bones, ERedFactionRagdollPart::Foot, Knee);
            if (Foot == INDEX_NONE) continue;
            Pose.Hips[Side] = Bone; Pose.Knees[Side] = Knee; Pose.Feet[Side] = Foot;
            ++Side;
        }
    }
    const float Seconds = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
    const FTransform Frame = CharacterVisualMeshComponent->GetComponentTransform();
    const FVector Up = Frame.InverseTransformVectorNoScale(FVector::UpVector).GetSafeNormal();
    const FVector Right = Frame.InverseTransformVectorNoScale(GetActorRightVector()).GetSafeNormal();
    Pose.ModelFront = Frame.InverseTransformVectorNoScale(GetActorForwardVector()).GetSafeNormal();
    Pose.Load(CurrentBoneTransforms);

    // A clip that takes over starts from where the body is. What differs at
    // that moment is kept as an offset and runs out.
    const bool bContinues = Pose.bRunning && Pose.LastLocal.Num() == Bones.Num();
    if (bContinues && Pose.LastKey != ActiveAnimationKey)
    {
        Pose.TakeOver.SetNum(Bones.Num());
        for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
        {
            FQuat Difference = Pose.LastLocal[Bone] * Pose.Local[Bone].GetRotation().Inverse();
            Difference.EnforceShortestArcWith(FQuat::Identity);
            Pose.TakeOver[Bone] = Difference.GetNormalized();
        }
        Pose.TakeOverAge = 0.0f;
    }
    Pose.LastKey = ActiveAnimationKey;
    if (!bContinues) Pose.TakeOver.Reset();
    if (!Pose.TakeOver.IsEmpty())
    {
        Pose.TakeOverAge += Seconds;
        const float Left = 1.0f - FMath::Clamp(Pose.TakeOverAge / TakeOverSeconds, 0.0f, 1.0f);
        const float Share = Left * Left * (3.0f - 2.0f * Left);
        if (Share <= 0.0f) Pose.TakeOver.Reset();
        else
        {
            for (const int32 Bone : Pose.Order)
            {
                Pose.Local[Bone].SetRotation((FQuat::Slerp(FQuat::Identity, Pose.TakeOver[Bone], Share) * Pose.Local[Bone].GetRotation()).GetNormalized());
                Pose.Model[Bone] = Pose.Model.IsValidIndex(Pose.Parents[Bone])
                    ? Pose.Local[Bone] * Pose.Model[Pose.Parents[Bone]] : Pose.Local[Bone];
            }
        }
    }
    Pose.LastLocal.SetNum(Bones.Num());
    for (int32 Bone = 0; Bone < Bones.Num(); ++Bone) Pose.LastLocal[Bone] = Pose.Local[Bone].GetRotation();

    const UCharacterMovementComponent* Movement = GetCharacterMovement();
    const bool bOnFloor = Movement && Movement->IsMovingOnGround();
    const bool bScripted = !ScriptedCyclicStateKeys.IsEmpty();
    const float Speed = static_cast<float>(GetVelocity().Size2D());

    // Weight: the body lags behind when it speeds up, stops or turns.
    const FVector Change = bContinues && Seconds > KINDA_SMALL_NUMBER ? (GetVelocity() - Pose.LastVelocity) / Seconds : FVector::ZeroVector;
    Pose.LastVelocity = GetVelocity();
    Pose.Push = FMath::Lerp(Pose.Push, bOnFloor ? Change.GetClampedToMaxSize2D(1400.0) : FVector::ZeroVector, 1.0f - FMath::Exp(-Seconds * 9.0f));
    const FVector Lean(Pose.Push.X * 0.00011, Pose.Push.Y * 0.00011, 0.0);
    Settle(Pose.Lean, Pose.LeanSpeed, Lean, 90.0f, 17.0f, Seconds);
    Settle(Pose.Hit, Pose.HitSpeed, FVector::ZeroVector, 160.0f, 15.0f, Seconds);
    const auto Tilt = [&](const int32 Bone, const FVector& World2D, const float Share)
    {
        // Tips the bone towards a direction on the floor.
        const FVector Towards = Frame.InverseTransformVectorNoScale(World2D);
        const FVector Axis = FVector::CrossProduct(Up, Towards);
        const double Angle = FMath::Min(Axis.Size(), 0.5) * Share;
        if (Angle > 0.0005) Pose.Rotate(Bone, FQuat(Axis.GetSafeNormal(), Angle));
    };
    if (Pose.Pelvis != INDEX_NONE) Tilt(Pose.Pelvis, Pose.Lean, 0.6f);
    for (const int32 Bone : Pose.Spine) Tilt(Bone, Pose.Lean * 0.4 + Pose.Hit, 1.0f / Pose.Spine.Num());

    // Aim: the chest and the head look up and down with the gun.
    float Pitch = FRotator::NormalizeAxis(GetBaseAimRotation().Pitch);
    if (bScripted) Pitch = 0.0f;
    Pose.Pitch = FMath::FInterpTo(Pose.Pitch, FMath::Clamp(Pitch, -55.0f, 55.0f), Seconds, 12.0f);
    if (FMath::Abs(Pose.Pitch) > 0.5f)
    {
        const float ForSpine = Pose.Spine.IsEmpty() ? 0.0f : 0.75f / Pose.Spine.Num();
        for (const int32 Bone : Pose.Spine) Pose.Rotate(Bone, FQuat(Right, -FMath::DegreesToRadians(Pose.Pitch * ForSpine)));
        if (Pose.Head != INDEX_NONE) Pose.Rotate(Pose.Head, FQuat(Right, -FMath::DegreesToRadians(Pose.Pitch * 0.25f)));
    }

    // Feet: each finds its floor. The hips sink until the lower one reaches it.
    float Goals[2] = {};
    FVector Normals[2] = {FVector::UpVector, FVector::UpVector};
    const bool bTwoFeet = Pose.Feet[1] != INDEX_NONE;
    if (bTwoFeet && bOnFloor && !bScripted)
    {
        const double Sole = GetActorLocation().Z - GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        FCollisionQueryParams Params(TEXT("RedFactionFootPlacement"), false, this);
        const FCollisionObjectQueryParams Floors(ECC_TO_BITFIELD(ECC_WorldStatic) | ECC_TO_BITFIELD(ECC_WorldDynamic));
        for (int32 Side = 0; Side < 2; ++Side)
        {
            FVector From = Frame.TransformPosition(Pose.Model[Pose.Feet[Side]].GetLocation());
            FHitResult Floor;
            From.Z = Sole + HighestStepCentimeters + 4.0;
            const FVector To(From.X, From.Y, Sole - HighestStepCentimeters);
            if (!World->LineTraceSingleByObjectType(Floor, From, To, Floors, Params) || Floor.bStartPenetrating || Floor.ImpactNormal.Z < 0.6) continue;
            Goals[Side] = static_cast<float>(Floor.ImpactPoint.Z - Sole);
            Normals[Side] = Floor.ImpactNormal;
        }
    }
    // Walking feet leave the floor; their clip decides more.
    const float Planted = FMath::GetMappedRangeValueClamped(FVector2f(60.0f, 420.0f), FVector2f(1.0f, 0.45f), Speed);
    for (int32 Side = 0; Side < 2; ++Side)
    {
        Pose.Lift[Side] = bContinues ? FMath::FInterpTo(Pose.Lift[Side], Goals[Side] * Planted, Seconds, 14.0f) : Goals[Side] * Planted;
        Pose.Floor[Side] = bContinues ? FMath::VInterpNormalRotationTo(Pose.Floor[Side], Normals[Side], Seconds, 360.0f) : Normals[Side];
    }
    Pose.Sink = FMath::Min3(Pose.Lift[0], Pose.Lift[1], 0.0f);
    if (bTwoFeet && (FMath::Abs(Pose.Lift[0]) > 0.3f || FMath::Abs(Pose.Lift[1]) > 0.3f ||
        Pose.Floor[0].Z < 0.999 || Pose.Floor[1].Z < 0.999))
    {
        const int32 Root = Pose.Pelvis != INDEX_NONE ? Pose.Pelvis : LoadedVisualMeshAsset->RootBoneIndex;
        if (Pose.Model.IsValidIndex(Root) && Pose.Sink < 0.0f)
        {
            Pose.Model[Root].AddToTranslation(Up * Pose.Sink);
            Pose.Touch(Root);
        }
        for (int32 Side = 0; Side < 2; ++Side)
            Pose.PlantFoot(Side, Up, Pose.Lift[Side] - Pose.Sink, Frame.InverseTransformVectorNoScale(Pose.Floor[Side]).GetSafeNormal(), Planted);
    }

    Pose.bRunning = true;
    if (!Pose.Model.ContainsByPredicate([](const FTransform& Bone) { return Bone.ContainsNaN(); })) CurrentBoneTransforms = Pose.Model;
}
