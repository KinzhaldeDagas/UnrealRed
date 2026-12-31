// Blood and dismemberment of the Unreal look. RF never cuts people apart, so
// none of this is a reconstruction; the Original look does not use it.
#include "RedFactionBrowserCharacter.h"

#include "RedFactionBlood.h"
#include "RedFactionBodyWound.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionLimbCut.h"
#include "RedFactionRagdollRig.h"
#include "RedFactionSeverPower.h"
#include "Components/CapsuleComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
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
        return static_cast<uint8>(Worn) | (Power.bBursts ? FRedFactionCorpsePresentationSnapshot::SeverBursts : 0);
    }
    const int32 Count = CountRedFactionSeveredLimbs(Power, Distance, FMath::FRand());
    return Count == 0 ? 0 : static_cast<uint8>(Count) |
        (Power.bTears ? FRedFactionCorpsePresentationSnapshot::SeverTears : 0) |
        (Power.bBursts && Distance < Power.FullReach * 1.5f ? FRedFactionCorpsePresentationSnapshot::SeverBursts : 0);
}

void ARedFactionBrowserCharacter::PresentUnrealBloodHit(
    const FVector& Point, const FVector& Direction, const float Damage, const bool bBlast)
{
    if (!CharacterMetadata.bFleshEntityClass) return;
    if (URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(this))
    {
        Blood->Hit(Point, Direction, Damage, bBlast, this);
        AddUnrealWounds(Point, Direction, Damage, bBlast);
    }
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
            // Arms and head still hang on the upper half of a body torn in two.
            [&](const int32 Known) { return Body == Known || (Parts[Known].Part != ERedFactionRagdollPart::Spine && IsBelow(*UnrealRagdollRig, Body, Known)); });
    };
    const float Speed = FMath::Clamp(Strength * 0.075f, 160.0f, 520.0f);
    const bool bTears = (Count & FRedFactionCorpsePresentationSnapshot::SeverTears) != 0;
    const bool bBursts = (Count & FRedFactionCorpsePresentationSnapshot::SeverBursts) != 0;
    const int32 Wanted = Count & ~(FRedFactionCorpsePresentationSnapshot::SeverTears | FRedFactionCorpsePresentationSnapshot::SeverBursts);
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
    // A full blast at the feet or belly tears the body in two at the waist.
    const int32 Waist = Parts.IndexOfByPredicate([&](const FRedFactionRagdollBody& Part)
        { return Part.Part == ERedFactionRagdollPart::Spine && Parts.IsValidIndex(Part.ParentBody) && Parts[Part.ParentBody].Part == ERedFactionRagdollPart::Core; });
    if (bBlast && bBursts && Wanted >= 4 && Waist != INDEX_NONE && Random.FRand() < 0.55f && !UnrealRagdollSeveredBodies.Contains(Waist) &&
        UnrealRagdollBodies.IsValidIndex(Waist) && UnrealRagdollBodies[Waist] &&
        FVector::Dist(UnrealRagdollBodies[Waist]->GetComponentLocation(), WorldPoint) < 170.0)
        Limbs.Add({Waist, (UnrealRagdollBodies[Waist]->GetComponentLocation() - WorldPoint).GetSafeNormal() + FVector(0.0, 0.0, 0.8), Speed * 0.7f});
    for (const TPair<double, int32>& Entry : Order)
    {
        if (Limbs.Num() >= Wanted || Entry.Key > Reach) break;
        if (!Attached(Entry.Value) || Limbs.ContainsByPredicate([&](const FUnrealSeveredLimb& Known)
            { return Known.Body != Waist && IsBelow(*UnrealRagdollRig, Entry.Value, Known.Body); })) continue;
        const FVector Away = (UnrealRagdollBodies[Entry.Value]->GetComponentLocation() - WorldPoint).GetSafeNormal();
        // What a shot tears off flies on with it, spreading a little.
        const FVector Way = bBlast ? Away + FVector(0.0, 0.0, 0.6) : WorldDirection.GetSafeNormal() + Away * 0.35 + FVector(0.0, 0.0, 0.2);
        const bool bHead = Parts[Entry.Value].Part == ERedFactionRagdollPart::Head;
        const bool bPieces = bBursts && Random.FRand() < (bHead ? 0.85f : (bBlast ? 0.35f : (bTears ? 0.20f : 0.0f)));
        Limbs.Add({Entry.Value, Way, Speed * Random.FRandRange(0.8f, 1.2f), bPieces});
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
        if (Limb.bBurst) UnrealRagdollBurstBodies.AddUnique(Limb.Body);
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
        UnrealRagdollBurstBodies.Remove(Limb.Body);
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
    const bool bBurst = UnrealRagdollBurstBodies.Contains(BodyIndex);
    // Wounds go with their side of the cut.
    TBitArray<> Bones(false, UnrealRagdollRig->BodyOfBone.Num());
    for (int32 Bone = 0; Bone < Bones.Num(); ++Bone) Bones[Bone] = IsBelow(*UnrealRagdollRig, UnrealRagdollRig->BodyOfBone[Bone], BodyIndex);
    for (FUnrealWound& Wound : UnrealWounds) SplitRedFactionWoundPatch(Wound.Patch, Bones, bBurst);
    const FVector Push = Speed > 0.0f
        ? PushDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector) * Speed + FVector(0.0, 0.0, 90.0) : FVector::ZeroVector;
    for (int32 Body = 0; Body < UnrealRagdollBodies.Num(); ++Body)
    {
        UCapsuleComponent* Part = UnrealRagdollBodies[Body];
        if (!Part || !IsBelow(*UnrealRagdollRig, Body, BodyIndex)) continue;
        if (bBurst)
        {
            // Nothing is left of it.
            Part->SetSimulatePhysics(false);
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            continue;
        }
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
            if (!From || (End == 1 && bBurst)) continue;
            const FTransform Frame = From->GetComponentTransform();
            Blood->Bleed(From, Frame.InverseTransformPositionNoScale(Bone.GetLocation()),
                Frame.InverseTransformVectorNoScale(End == 0 ? Outward : -Outward), End == 0 ? 6.0f : 2.5f);
        }
        const float Force = FMath::Clamp(Speed / 300.0f, 0.6f, 1.6f);
        if (bBurst)
        {
            const FRedFactionRagdollBody& Lost = UnrealRagdollRig->Bodies[BodyIndex];
            Blood->Gib(UnrealRagdollBodies[BodyIndex]->GetComponentLocation(), PushDirection, FMath::Max(Lost.Radius, 7.0f), Force,
                Lost.Part == ERedFactionRagdollPart::Head, this);
        }
        else
        {
            Blood->Burst(Bone.GetLocation(), PushDirection, Force, this);
        }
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
        if (UnrealRagdollBurstBodies.Contains(Severed))
        {
            // Each side follows only its own bones now, so one corner tells.
            for (FRedFactionMeshSection& Section : Sections)
            {
                if (!Section.bSkinned) continue;
                TArray<int32> Indices, Flags;
                for (int32 First = 0; First + 2 < Section.Indices.Num(); First += 3)
                {
                    FVector Position, Normal;
                    FRedFactionSkinWeights Weights;
                    if (ReadSkinInfluences(Section, Section.Indices[First], Position, Normal, Weights) && !Weights.IsEmpty() &&
                        Bones.IsValidIndex(Weights[0].Key) && Bones[Weights[0].Key]) continue;
                    Indices.Append({Section.Indices[First], Section.Indices[First + 1], Section.Indices[First + 2]});
                    if (Section.TriangleFlags.IsValidIndex(First / 3)) Flags.Add(Section.TriangleFlags[First / 3]);
                }
                Section.Indices = MoveTemp(Indices);
                Section.TriangleFlags = MoveTemp(Flags);
                if (!Section.Indices.IsEmpty()) continue;
                // A whole head can be one piece of the mesh. Nothing of it is drawn or moved any more.
                Section.Positions.Reset(); Section.Normals.Reset(); Section.UV0.Reset(); Section.UV1.Reset();
                Section.VertexColors.Reset(); Section.BoneIndices.Reset(); Section.BoneWeights.Reset();
            }
            continue;
        }
        UnrealRagdollCaps.Add(MoveTemp(LimbCap));
    }
    // Where two limbs meet, the end of one also followed the other, and would
    // stretch after it once that is gone too.
    for (const int32 Severed : UnrealRagdollSeveredBodies)
    {
        TBitArray<> Bones(false, UnrealRagdollRig->BodyOfBone.Num());
        for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
            Bones[Bone] = IsBelow(*UnrealRagdollRig, UnrealRagdollRig->BodyOfBone[Bone], Severed);
        for (FRedFactionLimbCap& Cap : UnrealRagdollCaps) KeepRedFactionCapOnOneSide(Cap, Bones);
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
    for (int32 Index = 0; Index < UnrealRagdollCaps.Num(); ++Index)
        PresentSkinnedPatch(*UnrealRagdollCapComponent, Index, UnrealRagdollCaps[Index], Flesh);
}

void ARedFactionBrowserCharacter::PresentSkinnedPatch(UProceduralMeshComponent& Component, const int32 Index,
    const FRedFactionLimbCap& Patch, UMaterialInterface* Material) const
{
    TArray<FVector> Positions, Normals;
    Positions.SetNumZeroed(Patch.Positions.Num());
    Normals.SetNumZeroed(Patch.Positions.Num());
    for (int32 Vertex = 0; Vertex < Patch.Positions.Num(); ++Vertex)
    {
        for (const TPair<int32, double>& Weight : Patch.Weights[Vertex])
        {
            if (!CurrentBoneTransforms.IsValidIndex(Weight.Key)) continue;
            const FTransform& Bone = CurrentBoneTransforms[Weight.Key];
            const FTransform& Bind = InverseBindBoneTransforms[Weight.Key];
            Positions[Vertex] += Weight.Value *
                URedFactionImportLibrary::TransformFaithfulSkinnedPosition(Patch.Positions[Vertex], Bone, Bind);
            Normals[Vertex] += Weight.Value * Bone.TransformVectorNoScale(Bind.TransformVectorNoScale(Patch.Normals[Vertex]));
        }
        Normals[Vertex] = Normals[Vertex].GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    }
    const TArray<FLinearColor> NoColors;
    const TArray<FProcMeshTangent> NoTangents;
    const FProcMeshSection* Drawn = Component.GetProcMeshSection(Index);
    if (Drawn && Drawn->ProcVertexBuffer.Num() == Positions.Num() && Drawn->ProcIndexBuffer.Num() == Patch.Indices.Num())
    {
        Component.UpdateMeshSection_LinearColor(Index, Positions, Normals, Patch.UVs, NoColors, NoTangents);
        return;
    }
    Component.CreateMeshSection_LinearColor(Index, Positions, Patch.Indices, Normals, Patch.UVs, NoColors, NoTangents, false);
    if (Material) Component.SetMaterial(Index, Material);
}

void ARedFactionBrowserCharacter::AddUnrealWounds(
    const FVector& Point, const FVector& Direction, const float Damage, const bool bBlast)
{
    if (!CharacterVisualMeshComponent || VisualMeshSections.IsEmpty() || Damage < 1.0f || CurrentBoneTransforms.IsEmpty() ||
        CurrentBoneTransforms.Num() != InverseBindBoneTransforms.Num()) return;
    // Many pellets land at once; the first few show the pattern.
    if (UnrealWoundFrame != GFrameCounter) UnrealWoundsThisFrame = 0;
    UnrealWoundFrame = GFrameCounter;
    const FTransform Frame = CharacterVisualMeshComponent->GetComponentTransform();
    const auto Pose = [this](FVector& Position, FVector& Normal, const FRedFactionSkinWeights& Weights)
    {
        FVector At = FVector::ZeroVector, Way = FVector::ZeroVector;
        for (const TPair<int32, double>& Weight : Weights)
        {
            if (!CurrentBoneTransforms.IsValidIndex(Weight.Key)) continue;
            const FTransform& Bone = CurrentBoneTransforms[Weight.Key];
            const FTransform& Bind = InverseBindBoneTransforms[Weight.Key];
            At += Weight.Value * URedFactionImportLibrary::TransformFaithfulSkinnedPosition(Position, Bone, Bind);
            Way += Weight.Value * Bone.TransformVectorNoScale(Bind.TransformVectorNoScale(Normal));
        }
        Position = At;
        Normal = Way.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    };
    const FVector Down = Frame.InverseTransformVectorNoScale(FVector::DownVector);
    const float Force = FMath::Clamp(Damage / 120.0f, 0.1f, 1.0f);
    URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(this);
    const int32 Count = bBlast ? 4 : (Damage >= 28.0f ? 2 : 1);
    for (int32 Index = 0; Index < Count && UnrealWoundsThisFrame < 5; ++Index)
    {
        FRedFactionWoundRay Ray;
        Ray.bExit = !bBlast && Index == 1;
        // Splinters strike all over the side that faces the blast.
        const FVector Target = bBlast ? (UnrealRagdollBodies.IsEmpty() || !UnrealRagdollBodies[0] ? GetActorLocation() : UnrealRagdollBodies[0]->GetComponentLocation()) +
            FVector(FMath::FRandRange(-14.0, 14.0), FMath::FRandRange(-14.0, 14.0), FMath::FRandRange(-45.0, 45.0)) : Point;
        Ray.Point = Frame.InverseTransformPositionNoScale(Target);
        Ray.Direction = Frame.InverseTransformVectorNoScale(Direction);
        Ray.Radius = (bBlast ? 11.0f : FMath::Lerp(7.0f, 13.0f, Force)) * (Ray.bExit ? 1.35f : 1.0f) * FMath::FRandRange(0.85f, 1.15f);
        FUnrealWound Wound;
        FVector At;
        if (!BuildRedFactionWoundPatch(VisualMeshSections, &ARedFactionBrowserCharacter::ReadSkinInfluences, Pose, Ray, Down, Wound.Patch, At)) continue;
        Wound.Birth = GetWorld()->GetTimeSeconds();
        Wound.Variant = FMath::RandRange(0, 2);
        const float HoleCentimeters = FMath::Lerp(0.7f, 1.8f, Force) * (Ray.bExit ? 2.0f : 1.0f);
        Wound.Hole = HoleCentimeters / (2.0f * Ray.Radius);
        ++UnrealWoundsThisFrame;
        const int32 Slot = NextUnrealWound++ % MaximumUnrealWounds;
        if (UnrealWounds.IsValidIndex(Slot)) UnrealWounds[Slot] = MoveTemp(Wound);
        else UnrealWounds.Add(MoveTemp(Wound));
        if (UnrealWoundComponent) UnrealWoundComponent->ClearMeshSection(FMath::Min(Slot, UnrealWounds.Num() - 1));
        if (!Blood || Index > 0) continue;
        // The wound drips on: a badly hurt character leaves a trail, a dead one a smear.
        const FVector World = Frame.TransformPositionNoScale(At), Out = Frame.TransformVectorNoScale(UnrealWounds[FMath::Min(Slot, UnrealWounds.Num() - 1)].Patch.Normal);
        USceneComponent* From = CharacterVisualMeshComponent;
        double Best = 1.e9;
        if (bUnrealRagdollActive)
            for (UCapsuleComponent* Body : UnrealRagdollBodies)
                if (Body && Body->IsSimulatingPhysics() && FVector::DistSquared(Body->GetComponentLocation(), World) < Best)
                {
                    Best = FVector::DistSquared(Body->GetComponentLocation(), World);
                    From = Body;
                }
        const FTransform Place = From->GetComponentTransform();
        const bool bGrave = bCombatDead || CurrentLife < MaximumLife * 0.35f;
        Blood->Bleed(From, Place.InverseTransformPositionNoScale(World), Place.InverseTransformVectorNoScale(Out),
            bCombatDead ? 4.0f : (bGrave ? 9.0f : 2.0f), bCombatDead ? 0.35f : 0.14f);
    }
    UpdateUnrealWounds();
}

void ARedFactionBrowserCharacter::TakeOverUnrealWounds(const ARedFactionBrowserCharacter& Source)
{
    if (Source.UnrealWounds.IsEmpty() || !UnrealWounds.IsEmpty() ||
        Source.CurrentBoneTransforms.Num() != CurrentBoneTransforms.Num() ||
        !Source.LoadedCharacterMeshFileName.Equals(LoadedCharacterMeshFileName, ESearchCase::IgnoreCase)) return;
    UnrealWounds = Source.UnrealWounds;
    NextUnrealWound = Source.NextUnrealWound;
    URedFactionBloodSubsystem* Blood = URedFactionBloodSubsystem::Find(this);
    if (Blood && !UnrealRagdollBodies.IsEmpty() && UnrealRagdollBodies[0])
        Blood->Bleed(UnrealRagdollBodies[0], FVector::ZeroVector, FVector::UpVector, 4.5f, 0.35f);
    UpdateUnrealWounds();
}

void ARedFactionBrowserCharacter::UpdateUnrealWounds()
{
    if (UnrealWounds.IsEmpty() || !CharacterVisualMeshComponent || CurrentBoneTransforms.Num() != InverseBindBoneTransforms.Num()) return;
    const bool bUnreal = URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) == ERedFactionGraphicsPipeline::Unreal;
    // Someone who is well again is clean again.
    if (!bUnreal || (!bCombatDead && !bMultiplayerCorpsePresentation && CurrentLife >= MaximumLife &&
        GetWorld()->GetTimeSeconds() - UnrealWounds[(NextUnrealWound + MaximumUnrealWounds - 1) % MaximumUnrealWounds % UnrealWounds.Num()].Birth > 5.0))
    {
        ClearUnrealWounds();
        return;
    }
    if (!UnrealWoundComponent)
    {
        UnrealWoundComponent = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        UnrealWoundComponent->SetupAttachment(CharacterVisualMeshComponent);
        UnrealWoundComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        UnrealWoundComponent->SetCanEverAffectNavigation(false);
        UnrealWoundComponent->SetReceivesDecals(false);
        UnrealWoundComponent->SetCastShadow(false);
        UnrealWoundComponent->SetVisibleInRayTracing(false);
        UnrealWoundComponent->SetOwnerNoSee(CharacterVisualMeshComponent->bOwnerNoSee);
        UnrealWoundComponent->RegisterComponent();
    }
    UMaterialInterface* Material = nullptr;
    for (int32 Index = 0; Index < UnrealWounds.Num(); ++Index)
    {
        const FUnrealWound& Wound = UnrealWounds[Index];
        if (Wound.Patch.Indices.IsEmpty())
        {
            if (UnrealWoundComponent->GetProcMeshSection(Index)) UnrealWoundComponent->ClearMeshSection(Index);
            continue;
        }
        const FProcMeshSection* Drawn = UnrealWoundComponent->GetProcMeshSection(Index);
        UMaterialInstanceDynamic* Instance = nullptr;
        if (!Drawn || Drawn->ProcVertexBuffer.IsEmpty())
        {
            if (!Material) Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/RedFaction/Materials/M_RFUnrealWound.M_RFUnrealWound"));
            Instance = Material ? UMaterialInstanceDynamic::Create(Material, UnrealWoundComponent) : nullptr;
            if (Instance)
            {
                Instance->SetTextureParameterValue(TEXT("BloodShape"), URedFactionBloodSubsystem::GetSoakTexture(Wound.Variant));
                Instance->SetScalarParameterValue(TEXT("BloodBirth"), Wound.Birth);
                Instance->SetScalarParameterValue(TEXT("WoundHole"), Wound.Hole);
            }
        }
        PresentSkinnedPatch(*UnrealWoundComponent, Index, Wound.Patch, Instance);
    }
}

void ARedFactionBrowserCharacter::ClearUnrealWounds()
{
    UnrealWounds.Reset();
    NextUnrealWound = 0;
    if (UnrealWoundComponent) UnrealWoundComponent->ClearAllMeshSections();
}

void ARedFactionBrowserCharacter::ClearUnrealRagdollCuts(const bool bRestoreMesh)
{
    bUnrealBodyPoolsPresented = false;
    if (bRestoreMesh) ClearUnrealWounds();
    if (UnrealRagdollSeveredBodies.IsEmpty()) return;
    if (!bRestoreMesh) return;
    UnrealRagdollSeveredBodies.Reset();
    UnrealRagdollBurstBodies.Reset();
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
    Blood->AddPool(UnrealRagdollBodies[0]->GetComponentLocation(), UnrealRagdollSeveredBodies.IsEmpty() ? 66.0f : 100.0f, this);
    for (const int32 Severed : UnrealRagdollSeveredBodies)
        if (UnrealRagdollBodies.IsValidIndex(Severed) && UnrealRagdollBodies[Severed] && !UnrealRagdollBurstBodies.Contains(Severed))
            Blood->AddPool(UnrealRagdollBodies[Severed]->GetComponentLocation(), 34.0f, this);
}
