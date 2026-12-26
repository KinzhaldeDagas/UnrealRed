// Blood and dismemberment of the Unreal look. RF never cuts people apart, so
// none of this is a reconstruction; the Original look does not use it.
#include "RedFactionBrowserCharacter.h"

#include "RedFactionBlood.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionLimbCut.h"
#include "RedFactionRagdollRig.h"
#include "RedFactionSeverPower.h"
#include "Components/CapsuleComponent.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "ProceduralMeshComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionGore, Log, All);

namespace RedFactionGorePrivate
{
    bool ComesOff(const ERedFactionRagdollPart Part)
    {
        switch (Part)
        {
            case ERedFactionRagdollPart::Head:
            case ERedFactionRagdollPart::UpperArm:
            case ERedFactionRagdollPart::LowerArm:
            case ERedFactionRagdollPart::UpperLeg:
            case ERedFactionRagdollPart::LowerLeg:
                return true;
            default:
                return false;
        }
    }

    bool IsBelow(const FRedFactionRagdollRig& Rig, int32 Body, const int32 Top)
    {
        for (int32 Steps = 0; Rig.Bodies.IsValidIndex(Body) && Steps <= Rig.Bodies.Num(); ++Steps)
        {
            if (Body == Top) return true;
            Body = Rig.Bodies[Body].ParentBody;
        }
        return false;
    }
}

uint8 ARedFactionBrowserCharacter::ResolveUnrealSeverCount(const FString& DamageTypeName, const float Damage,
    const AActor* DamageSource, const FRedFactionDecodedDamageContext& DamageContext, const bool bDeadBody)
{
    if (DamageContext.Delivery == ERedFactionDecodedDamageDelivery::Generic || !CharacterMetadata.bFleshEntityClass ||
        !URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled()) return 0;
    const bool bBlast = DamageContext.Delivery == ERedFactionDecodedDamageDelivery::RadialExplosion;
    FRedFactionSeverPower Power = GetRedFactionSeverPower(DamageContext.WeaponName, DamageTypeName, Damage, bBlast);
    const AActor* Shooter = DamageContext.SourceBodyIdentity.IsValid() ? DamageContext.SourceBodyIdentity.Get() : DamageSource;
    const float Distance = !bBlast && IsValid(Shooter) && Shooter != this
        ? static_cast<float>(FVector::Dist(Shooter->GetActorLocation(), DamageContext.WorldPoint)) : 0.0f;
    if (bDeadBody && !bBlast)
    {
        // A dead limb gives way once enough hits land in the same place.
        if (FVector::Dist(UnrealWearPoint, DamageContext.WorldPoint) > 40.0) UnrealWear = 0.0f;
        UnrealWearPoint = DamageContext.WorldPoint;
        Power.Limbs = Power.Wear;
        UnrealWear += Power.Wear * FMath::Clamp(1.2f - Distance / FMath::Max(Power.EndReach, 1.0f), 0.2f, 1.0f);
        if (UnrealWear < 1.0f) return 0;
        const int32 Worn = FMath::Clamp(FMath::FloorToInt32(UnrealWear), 1, 3);
        UnrealWear = 0.0f;
        return static_cast<uint8>(Worn);
    }
    const int32 Count = CountRedFactionSeveredLimbs(Power, Distance, FMath::FRand());
    return Count == 0 ? 0 : static_cast<uint8>(Count) |
        (Power.bTears ? FRedFactionCorpsePresentationSnapshot::SeverTears : 0);
}

void ARedFactionBrowserCharacter::PresentUnrealBloodHit(
    const FVector& Point, const FVector& Direction, const float Damage, const bool bBlast)
{
    if (!CharacterMetadata.bFleshEntityClass) return;
    if (URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(this))
        Blood->Hit(Point, Direction, Damage, bBlast, this);
}

void ARedFactionBrowserCharacter::MulticastUnrealBloodHit_Implementation(
    const FVector_NetQuantize Point, const FVector_NetQuantizeNormal Direction, const float Damage, const bool bBlast)
{
    PresentUnrealBloodHit(Point, Direction, Damage, bBlast);
}

void ARedFactionBrowserCharacter::SeverUnrealRagdoll(const FVector& WorldPoint, const FVector& WorldDirection,
    const float Strength, const uint8 Count, const uint32 Seed)
{
    using namespace RedFactionGorePrivate;
    if (Count == 0 || !bUnrealRagdollActive || !UnrealRagdollRig.IsValid() ||
        !URedFactionGraphicsPipelineSubsystem::IsDismembermentEnabled()) return;
    const TArray<FRedFactionRagdollBody>& Parts = UnrealRagdollRig->Bodies;
    const auto Attached = [&](const int32 Body)
    {
        return !UnrealRagdollSeveredBodies.ContainsByPredicate(
            [&](const int32 Known) { return IsBelow(*UnrealRagdollRig, Body, Known); });
    };
    const float Speed = FMath::Clamp(Strength * 0.075f, 160.0f, 520.0f);
    const bool bTears = (Count & FRedFactionCorpsePresentationSnapshot::SeverTears) != 0;
    const int32 Wanted = Count & ~FRedFactionCorpsePresentationSnapshot::SeverTears;
    const bool bBlast = MultiplayerCorpsePresentationSnapshot.bRagdollImpulseRadial;
    // Every peer rolls the same dice.
    FRandomStream Random(static_cast<int32>(Seed * 7919u) + Parts.Num());
    TArray<TPair<double, int32>> Order;
    double NearestOther = 1.e9;
    for (int32 Body = 0; Body < Parts.Num(); ++Body)
    {
        if (!UnrealRagdollBodies.IsValidIndex(Body) || !UnrealRagdollBodies[Body]) continue;
        // Hands and feet go with the limb they hang on.
        int32 Limb = Body;
        while (Parts.IsValidIndex(Limb) && (Parts[Limb].Part == ERedFactionRagdollPart::Hand ||
            Parts[Limb].Part == ERedFactionRagdollPart::Foot || Parts[Limb].Part == ERedFactionRagdollPart::Detail))
            Limb = Parts[Limb].ParentBody;
        const bool bLimb = Parts.IsValidIndex(Limb) && ComesOff(Parts[Limb].Part);
        const FVector Axis = UnrealRagdollBodies[Body]->GetUpVector() * FMath::Max(Parts[Body].HalfHeight - Parts[Body].Radius, 0.0f);
        const FVector Middle = UnrealRagdollBodies[Body]->GetComponentLocation();
        double Away = FMath::PointDistToSegment(WorldPoint, Middle - Axis, Middle + Axis) - Parts[Body].Radius;
        // A blast takes what faces it first, with some luck. A shot at a joint counts for the limb, not for the trunk.
        if (bBlast) Away = FMath::Max(Away, 1.0) * Random.FRandRange(0.5f, 1.5f);
        else if (bLimb) Away -= 3.0;
        if (!bLimb) { NearestOther = FMath::Min(NearestOther, Away); continue; }
        if (!Attached(Limb)) continue;
        TPair<double, int32>* Known = Order.FindByPredicate([Limb](const TPair<double, int32>& Entry) { return Entry.Value == Limb; });
        if (!Known) Order.Emplace(Away, Limb);
        else Known->Key = FMath::Min(Known->Key, Away);
    }
    Order.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
    // A clean hit on the chest leaves the limbs alone.
    if (!bBlast && !bTears && (Order.IsEmpty() || Order[0].Key > FMath::Min(NearestOther, 35.0))) return;
    const double Reach = bBlast ? 1.e9 : (bTears ? 70.0 : 35.0);
    // All limbs of one hit are cut together, because the skin is built anew for every cut.
    TArray<FUnrealSeveredLimb> Limbs;
    for (const TPair<double, int32>& Entry : Order)
    {
        if (Limbs.Num() >= Wanted || Entry.Key > Reach) break;
        if (!Attached(Entry.Value) || Limbs.ContainsByPredicate([&](const FUnrealSeveredLimb& Known)
            { return IsBelow(*UnrealRagdollRig, Entry.Value, Known.Body); })) continue;
        const FVector Away = (UnrealRagdollBodies[Entry.Value]->GetComponentLocation() - WorldPoint).GetSafeNormal();
        // What a shot tears off flies on with it, spreading a little.
        const FVector Way = bBlast ? Away + FVector(0.0, 0.0, 0.6) : WorldDirection.GetSafeNormal() + Away * 0.35 + FVector(0.0, 0.0, 0.2);
        Limbs.Add({Entry.Value, Way, Speed * Random.FRandRange(0.8f, 1.2f)});
    }
    SeverUnrealRagdollBodies(Limbs);
}

void ARedFactionBrowserCharacter::SeverUnrealRagdollBodies(const TConstArrayView<FUnrealSeveredLimb> Limbs)
{
    if (!UnrealRagdollRig.IsValid() || VisualMeshSubmeshLods.IsEmpty()) return;
    TArray<FUnrealSeveredLimb> Cut;
    for (const FUnrealSeveredLimb& Limb : Limbs)
    {
        if (!UnrealRagdollRig->Bodies.IsValidIndex(Limb.Body) || UnrealRagdollRig->Bodies[Limb.Body].ParentBody == INDEX_NONE ||
            UnrealRagdollSeveredBodies.Contains(Limb.Body)) continue;
        UnrealRagdollSeveredBodies.Add(Limb.Body);
        Cut.Add(Limb);
    }
    if (Cut.IsEmpty()) return;
    FString Error;
    const TArray<int32> Lods = ActiveVisualMeshSubmeshLodIndices;
    const bool bBuilt = ApplySelectedVisualMeshLods(Lods, Error);
    // A part that no skin follows stays on.
    const int32 Known = Cut.RemoveAll([&](const FUnrealSeveredLimb& Limb)
    {
        if (bBuilt && !UnrealRagdollUncutBodies.Contains(Limb.Body)) return false;
        UnrealRagdollSeveredBodies.Remove(Limb.Body);
        return true;
    });
    if (Known > 0)
    {
        ApplySelectedVisualMeshLods(Lods, Error);
        if (!Error.IsEmpty()) UE_LOG(LogRedFactionGore, Warning, TEXT("Unable to cut %s: %s"), *GetName(), *Error);
    }
    for (const FUnrealSeveredLimb& Limb : Cut) DetachUnrealRagdollBody(Limb.Body, Limb.Push, Limb.Speed);
    ApplyUnrealRagdollPoseToVisualMesh();
}

void ARedFactionBrowserCharacter::DetachUnrealRagdollBody(
    const int32 BodyIndex, const FVector& PushDirection, const float Speed)
{
    using namespace RedFactionGorePrivate;
    // Joints are stored in the order of the bodies that have a parent.
    int32 Joint = 0;
    for (int32 Body = 0; Body < BodyIndex; ++Body) Joint += UnrealRagdollRig->Bodies[Body].ParentBody != INDEX_NONE;
    if (UnrealRagdollConstraints.IsValidIndex(Joint) && UnrealRagdollConstraints[Joint])
    {
        UnrealRagdollConstraints[Joint]->BreakConstraint();
        UnrealRagdollConstraints[Joint]->DestroyComponent();
        UnrealRagdollConstraints[Joint] = nullptr;
    }
    const FVector Push = Speed > 0.0f
        ? PushDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector) * Speed + FVector(0.0, 0.0, 90.0) : FVector::ZeroVector;
    for (int32 Body = 0; Body < UnrealRagdollBodies.Num(); ++Body)
    {
        UCapsuleComponent* Part = UnrealRagdollBodies[Body];
        if (!Part || !IsBelow(*UnrealRagdollRig, Body, BodyIndex)) continue;
        Part->AddImpulse(Push, NAME_None, true);
        Part->WakeAllRigidBodies();
    }
    bUnrealRagdollPoseDirty = bUnrealRagdollWasAwake = true;
    bUnrealBodyPoolsPresented = false;

    if (URedFactionBloodSubsystem* Blood = Speed > 0.0f ? URedFactionBloodSubsystem::Find(this) : nullptr)
    {
        // Both ends bleed, the body for longer.
        const FTransform Bone = CurrentBoneTransforms[UnrealRagdollRig->Bodies[BodyIndex].BoneIndex] *
            CharacterVisualMeshComponent->GetComponentTransform();
        const int32 Parent = UnrealRagdollRig->Bodies[BodyIndex].ParentBody;
        const int32 Ends[2] = {Parent, BodyIndex};
        const FVector Outward = (UnrealRagdollBodies[BodyIndex]->GetComponentLocation() - Bone.GetLocation()).GetSafeNormal();
        for (int32 End = 0; End < 2; ++End)
        {
            UCapsuleComponent* From = UnrealRagdollBodies[Ends[End]];
            if (!From) continue;
            const FTransform Frame = From->GetComponentTransform();
            Blood->Bleed(From, Frame.InverseTransformPositionNoScale(Bone.GetLocation()),
                Frame.InverseTransformVectorNoScale(End == 0 ? Outward : -Outward), End == 0 ? 6.0f : 2.5f);
        }
        Blood->Burst(Bone.GetLocation(), PushDirection, FMath::Clamp(Speed / 300.0f, 0.6f, 1.6f), this);
    }
}

void ARedFactionBrowserCharacter::ApplyUnrealRagdollCuts(TArray<FRedFactionMeshSection>& Sections)
{
    using namespace RedFactionGorePrivate;
    UnrealRagdollCaps.Reset();
    UnrealRagdollUncutBodies.Reset();
    if (UnrealRagdollCapComponent) UnrealRagdollCapComponent->ClearAllMeshSections();
    if (UnrealRagdollSeveredBodies.IsEmpty() || !UnrealRagdollRig.IsValid()) return;
    for (const int32 Severed : UnrealRagdollSeveredBodies)
    {
        TBitArray<> Bones(false, UnrealRagdollRig->BodyOfBone.Num());
        for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
            Bones[Bone] = IsBelow(*UnrealRagdollRig, UnrealRagdollRig->BodyOfBone[Bone], Severed);
        FRedFactionLimbCap BodyCap, LimbCap;
        if (!CutRedFactionLimb(Sections, Bones, &ARedFactionBrowserCharacter::ReadSkinInfluences, BodyCap, LimbCap))
        {
            UnrealRagdollUncutBodies.Add(Severed);
            continue;
        }
        UnrealRagdollCaps.Add(MoveTemp(BodyCap));
        UnrealRagdollCaps.Add(MoveTemp(LimbCap));
    }
    UpdateUnrealRagdollCaps();
}

void ARedFactionBrowserCharacter::UpdateUnrealRagdollCaps()
{
    if (UnrealRagdollCaps.IsEmpty() || !CharacterVisualMeshComponent ||
        CurrentBoneTransforms.Num() != InverseBindBoneTransforms.Num()) return;
    if (!UnrealRagdollCapComponent)
    {
        UnrealRagdollCapComponent = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        UnrealRagdollCapComponent->SetupAttachment(CharacterVisualMeshComponent);
        UnrealRagdollCapComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        UnrealRagdollCapComponent->SetCanEverAffectNavigation(false);
        UnrealRagdollCapComponent->SetReceivesDecals(false);
        UnrealRagdollCapComponent->RegisterComponent();
    }
    UMaterialInterface* Flesh = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealFlesh.M_RFUnrealFlesh"));
    const TArray<FVector2D> NoUVs;
    const TArray<FLinearColor> NoColors;
    const TArray<FProcMeshTangent> NoTangents;
    for (int32 Index = 0; Index < UnrealRagdollCaps.Num(); ++Index)
    {
        const FRedFactionLimbCap& Cap = UnrealRagdollCaps[Index];
        TArray<FVector> Positions, Normals;
        Positions.SetNumZeroed(Cap.Positions.Num());
        Normals.SetNumZeroed(Cap.Positions.Num());
        for (int32 Vertex = 0; Vertex < Cap.Positions.Num(); ++Vertex)
        {
            for (const TPair<int32, double>& Weight : Cap.Weights[Vertex])
            {
                if (!CurrentBoneTransforms.IsValidIndex(Weight.Key)) continue;
                const FTransform& Bone = CurrentBoneTransforms[Weight.Key];
                const FTransform& Bind = InverseBindBoneTransforms[Weight.Key];
                Positions[Vertex] += Weight.Value *
                    URedFactionImportLibrary::TransformFaithfulSkinnedPosition(Cap.Positions[Vertex], Bone, Bind);
                Normals[Vertex] += Weight.Value * Bone.TransformVectorNoScale(Bind.TransformVectorNoScale(Cap.Normals[Vertex]));
            }
            Normals[Vertex] = Normals[Vertex].GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
        }
        const FProcMeshSection* Drawn = UnrealRagdollCapComponent->GetProcMeshSection(Index);
        if (Drawn && Drawn->ProcVertexBuffer.Num() == Positions.Num())
        {
            UnrealRagdollCapComponent->UpdateMeshSection_LinearColor(Index, Positions, Normals, Cap.UVs, NoColors, NoTangents);
        }
        else
        {
            UnrealRagdollCapComponent->CreateMeshSection_LinearColor(
                Index, Positions, Cap.Indices, Normals, Cap.UVs, NoColors, NoTangents, false);
            if (Flesh) UnrealRagdollCapComponent->SetMaterial(Index, Flesh);
        }
    }
}

void ARedFactionBrowserCharacter::ClearUnrealRagdollCuts(const bool bRestoreMesh)
{
    bUnrealBodyPoolsPresented = false;
    if (UnrealRagdollSeveredBodies.IsEmpty()) return;
    if (!bRestoreMesh) return;
    UnrealRagdollSeveredBodies.Reset();
    const TArray<int32> Lods = ActiveVisualMeshSubmeshLodIndices;
    FString Error;
    if (!ApplySelectedVisualMeshLods(Lods, Error) && !Error.IsEmpty())
        UE_LOG(LogRedFactionGore, Warning, TEXT("Unable to restore %s: %s"), *GetName(), *Error);
}

void ARedFactionBrowserCharacter::PresentUnrealBodyPools()
{
    if (bUnrealBodyPoolsPresented || !CharacterMetadata.bFleshEntityClass || !UnrealRagdollRig.IsValid()) return;
    bUnrealBodyPoolsPresented = true;
    // Falls, fire and poison leave no wound.
    if (MultiplayerCorpsePresentationSnapshot.RagdollImpulseSequence == 0) return;
    URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(this);
    if (!Blood || UnrealRagdollBodies.IsEmpty() || !UnrealRagdollBodies[0]) return;
    Blood->AddPool(UnrealRagdollBodies[0]->GetComponentLocation(), UnrealRagdollSeveredBodies.IsEmpty() ? 52.0f : 78.0f, this);
    for (const int32 Severed : UnrealRagdollSeveredBodies)
        if (UnrealRagdollBodies.IsValidIndex(Severed) && UnrealRagdollBodies[Severed])
            Blood->AddPool(UnrealRagdollBodies[Severed]->GetComponentLocation(), 28.0f, this);
}
