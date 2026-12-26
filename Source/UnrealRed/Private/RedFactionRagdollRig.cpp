#include "RedFactionRagdollRig.h"

namespace RedFactionRagdollRigPrivate
{
    const FVector ModelFront(0.0, -1.0, 0.0);
    const FVector Down(0.0, 0.0, -1.0);

    double Percentile(TArray<double>& Values, const double Share)
    {
        Values.Sort();
        return Values[FMath::Clamp(FMath::RoundToInt((Values.Num() - 1) * Share), 0, Values.Num() - 1)];
    }

    FVector PrincipalAxis(const TArray<FVector>& Points, const FVector& Center, const FVector& Guess)
    {
        double XX = 0, YY = 0, ZZ = 0, XY = 0, XZ = 0, YZ = 0;
        for (const FVector& Point : Points)
        {
            const FVector D = Point - Center;
            XX += D.X * D.X; YY += D.Y * D.Y; ZZ += D.Z * D.Z;
            XY += D.X * D.Y; XZ += D.X * D.Z; YZ += D.Y * D.Z;
        }
        FVector Axis = (Guess + FVector(0.13, 0.07, 0.11)).GetSafeNormal();
        for (int32 Step = 0; Step < 32; ++Step)
        {
            const FVector Next(
                XX * Axis.X + XY * Axis.Y + XZ * Axis.Z,
                XY * Axis.X + YY * Axis.Y + YZ * Axis.Z,
                XZ * Axis.X + YZ * Axis.Y + ZZ * Axis.Z);
            if (Next.IsNearlyZero()) break;
            Axis = Next.GetSafeNormal();
        }
        return Axis;
    }

    float MassOf(const ERedFactionRagdollPart Part, const float Radius)
    {
        switch (Part)
        {
        case ERedFactionRagdollPart::Core: return 12.0f;
        case ERedFactionRagdollPart::Spine: return 11.0f;
        case ERedFactionRagdollPart::Head: return 5.0f;
        case ERedFactionRagdollPart::UpperArm: return 3.5f;
        case ERedFactionRagdollPart::LowerArm: return 2.5f;
        case ERedFactionRagdollPart::Hand: return 1.5f;
        case ERedFactionRagdollPart::UpperLeg: return 8.0f;
        case ERedFactionRagdollPart::LowerLeg: return 5.0f;
        case ERedFactionRagdollPart::Foot: return 2.0f;
        default: return FMath::Clamp(Radius * 0.35f, 2.0f, 8.0f);
        }
    }

    FQuat Frame(const FVector& X, const FVector& Z)
    {
        return FRotationMatrix::MakeFromXZ(X, Z).ToQuat();
    }
}

ERedFactionRagdollPart FRedFactionRagdollRig::ClassifyBone(const FString& BoneName)
{
    const FString Name = BoneName.ToLower();
    const auto Has = [&Name](std::initializer_list<const TCHAR*> Words)
    {
        for (const TCHAR* Word : Words) if (Name.Contains(Word)) return true;
        return false;
    };
    if (Has({TEXT("finger"), TEXT("thumb"), TEXT("toe"), TEXT("eye"), TEXT("jaw"), TEXT("ear-"), TEXT("cape"),
            TEXT("mand-"), TEXT("pincher"), TEXT("teeth"), TEXT("shoulderp")}))
        return ERedFactionRagdollPart::Detail;
    // Technicians and medics are named arm-l-hand, leg-r-lower and foot-l.
    if (Has({TEXT("hand"), TEXT("wrist")})) return ERedFactionRagdollPart::Hand;
    if (Has({TEXT("foot")})) return ERedFactionRagdollPart::Foot;
    const bool bLower = Has({TEXT("lower")});
    if (Has({TEXT("forearm"), TEXT("elbow")}) || (bLower && Has({TEXT("arm")}))) return ERedFactionRagdollPart::LowerArm;
    if (Has({TEXT("calf"), TEXT("shin"), TEXT("knee")}) || (bLower && Has({TEXT("leg")}))) return ERedFactionRagdollPart::LowerLeg;
    if (Has({TEXT("thigh"), TEXT("upleg")}) || (Has({TEXT("upper")}) && Has({TEXT("leg")}))) return ERedFactionRagdollPart::UpperLeg;
    if (Has({TEXT("pelvis"), TEXT("hips")})) return ERedFactionRagdollPart::Core;
    if (Has({TEXT("spine"), TEXT("chest"), TEXT("torso")})) return ERedFactionRagdollPart::Spine;
    if (Has({TEXT("head"), TEXT("neck")})) return ERedFactionRagdollPart::Head;
    if (Has({TEXT("upperarm"), TEXT("uparm")}) || (Has({TEXT("upper")}) && Has({TEXT("arm")}))) return ERedFactionRagdollPart::UpperArm;
    return ERedFactionRagdollPart::Other;
}

double FRedFactionRagdollRig::CapsuleOverlap(
    const FTransform& First, const float FirstRadius, const float FirstHalfHeight,
    const FTransform& Second, const float SecondRadius, const float SecondHalfHeight)
{
    const FVector FirstReach = First.GetUnitAxis(EAxis::Z) * FMath::Max(FirstHalfHeight - FirstRadius, 0.01f);
    const FVector SecondReach = Second.GetUnitAxis(EAxis::Z) * FMath::Max(SecondHalfHeight - SecondRadius, 0.01f);
    FVector OnFirst, OnSecond;
    FMath::SegmentDistToSegmentSafe(
        First.GetLocation() - FirstReach, First.GetLocation() + FirstReach,
        Second.GetLocation() - SecondReach, Second.GetLocation() + SecondReach, OnFirst, OnSecond);
    return FirstRadius + SecondRadius - FVector::Dist(OnFirst, OnSecond);
}

bool FRedFactionRagdollRig::Build(
    const TArray<FRedFactionMeshBone>& Bones,
    const TArray<FTransform>& BindTransforms,
    const TArray<TArray<FVector>>& VerticesByBone,
    const int32 RootBoneIndex,
    FRedFactionRagdollRig& OutRig)
{
    using namespace RedFactionRagdollRigPrivate;
    OutRig = FRedFactionRagdollRig();
    const int32 BoneCount = Bones.Num();
    if (BoneCount == 0 || BindTransforms.Num() != BoneCount || VerticesByBone.Num() != BoneCount) return false;

    // Which bones get a body.
    TArray<ERedFactionRagdollPart> Parts;
    bool bHasCore = false;
    for (const FRedFactionMeshBone& Bone : Bones)
    {
        Parts.Add(ClassifyBone(Bone.Name));
        bHasCore |= Parts.Last() == ERedFactionRagdollPart::Core;
    }
    TArray<int32> Chosen;
    for (int32 Bone = 0; Bone < BoneCount; ++Bone)
    {
        const bool bRoot = Bone == RootBoneIndex || !Bones.IsValidIndex(Bones[Bone].ParentIndex);
        // The hips carry what little hangs on the root.
        if (bRoot ? !bHasCore : Parts[Bone] != ERedFactionRagdollPart::Detail && VerticesByBone[Bone].Num() >= 4) Chosen.Add(Bone);
    }
    if (Chosen.IsEmpty()) Chosen.Add(BindTransforms.IsValidIndex(RootBoneIndex) ? RootBoneIndex : 0);
    if (Chosen.Num() > MaximumBodies)
    {
        // Strange creatures keep the parts that make up most of them.
        Chosen.StableSort([&](const int32 A, const int32 B)
        {
            const bool bRootA = A == RootBoneIndex, bRootB = B == RootBoneIndex;
            return bRootA != bRootB ? bRootA : VerticesByBone[A].Num() > VerticesByBone[B].Num();
        });
        Chosen.SetNum(MaximumBodies);
    }

    // Parents first.
    const auto Depth = [&](int32 Bone)
    {
        int32 Steps = 0;
        while (Bones.IsValidIndex(Bone) && Steps <= BoneCount) { Bone = Bones[Bone].ParentIndex; ++Steps; }
        return Steps;
    };
    Chosen.StableSort([&](const int32 A, const int32 B) { return Depth(A) < Depth(B); });
    const auto Carrier = [&](int32 Bone)
    {
        for (int32 Steps = 0; Bones.IsValidIndex(Bone) && Steps <= BoneCount; ++Steps, Bone = Bones[Bone].ParentIndex)
            if (const int32 Body = Chosen.Find(Bone); Body != INDEX_NONE) return Body;
        return 0;
    };
    OutRig.BodyOfBone.SetNum(BoneCount);
    TArray<TArray<FVector>> Points;
    Points.SetNum(Chosen.Num());
    for (int32 Bone = 0; Bone < BoneCount; ++Bone)
    {
        OutRig.BodyOfBone[Bone] = Carrier(Bone);
        // Loose clothing hangs out too far to count as flesh.
        if (!Bones[Bone].Name.Contains(TEXT("cape"))) Points[OutRig.BodyOfBone[Bone]].Append(VerticesByBone[Bone]);
    }

    // Limb directions: towards the next joint, or the middle of what hangs there.
    TArray<FVector> Directions, Joints;
    TArray<double> Reach;
    for (int32 Body = 0; Body < Chosen.Num(); ++Body)
    {
        FRedFactionRagdollBody& Added = OutRig.Bodies.AddDefaulted_GetRef();
        Added.BoneIndex = Chosen[Body];
        Added.Part = Parts[Added.BoneIndex];
        if (Added.BoneIndex == RootBoneIndex && !bHasCore) Added.Part = ERedFactionRagdollPart::Core;
        const int32 Parent = Bones[Added.BoneIndex].ParentIndex;
        Added.ParentBody = Body > 0 ? (Bones.IsValidIndex(Parent) ? Carrier(Parent) : 0) : INDEX_NONE;
        Joints.Add(BindTransforms[Added.BoneIndex].GetLocation());
    }
    for (int32 Body = 0; Body < Chosen.Num(); ++Body)
    {
        FVector Direction = FVector::ZeroVector;
        double Length = 0.0;
        const ERedFactionRagdollPart Part = OutRig.Bodies[Body].Part;
        if (Part == ERedFactionRagdollPart::UpperArm || Part == ERedFactionRagdollPart::LowerArm ||
            Part == ERedFactionRagdollPart::UpperLeg || Part == ERedFactionRagdollPart::LowerLeg)
        {
            for (int32 Child = Body + 1; Child < Chosen.Num(); ++Child)
                if (OutRig.Bodies[Child].ParentBody == Body) { Direction = Joints[Child] - Joints[Body]; break; }
            Length = Direction.Size();
        }
        Reach.Add(Length);
        if (Direction.SizeSquared() < 9.0 && !Points[Body].IsEmpty())
        {
            FVector Middle = FVector::ZeroVector;
            for (const FVector& Point : Points[Body]) Middle += Point / Points[Body].Num();
            Direction = Middle - Joints[Body];
        }
        Directions.Add(Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector));
    }

    // Capsules around the flesh.
    TArray<FTransform> Capsules;
    for (int32 Body = 0; Body < Chosen.Num(); ++Body)
    {
        FRedFactionRagdollBody& Entry = OutRig.Bodies[Body];
        const bool bLimb = Entry.Part >= ERedFactionRagdollPart::UpperArm &&
            Entry.Part != ERedFactionRagdollPart::Hand && Entry.Part != ERedFactionRagdollPart::Foot;
        FVector Center = Joints[Body];
        FVector Axis = Directions[Body];
        if (Points[Body].Num() >= 4)
        {
            Center = FVector::ZeroVector;
            for (const FVector& Point : Points[Body]) Center += Point / Points[Body].Num();
            if (!bLimb) Axis = PrincipalAxis(Points[Body], Center, Axis);
            TArray<double> Along, Across;
            for (const FVector& Point : Points[Body])
            {
                const double Offset = (Point - Center) | Axis;
                Along.Add(Offset);
                Across.Add((Point - Center - Axis * Offset).Size());
            }
            double Low = Percentile(Along, 0.03), High = Percentile(Along, 0.97);
            if (Reach[Body] > 3.0)
            {
                // A limb reaches from its joint to the next one.
                const double Start = (Joints[Body] - Center) | Axis;
                Low = FMath::Min(Low, Start);
                High = FMath::Max(High, Start + Reach[Body]);
            }
            Entry.Radius = static_cast<float>(FMath::Clamp(Percentile(Across, 0.65), 3.0, 22.0));
            Entry.HalfHeight = static_cast<float>(FMath::Max((High - Low) * 0.5, double(Entry.Radius)));
            Center += Axis * ((Low + High) * 0.5);
        }
        Entry.MassKg = MassOf(Entry.Part, Entry.Radius);
        Capsules.Emplace(FQuat::FindBetweenNormals(FVector::UpVector, Axis), Center);
    }
    // Thighs and shins lie side by side; they must fit next to each other.
    for (int32 A = 0; A < Chosen.Num(); ++A)
        for (int32 B = A + 1; B < Chosen.Num(); ++B)
        {
            FRedFactionRagdollBody& First = OutRig.Bodies[A];
            FRedFactionRagdollBody& Second = OutRig.Bodies[B];
            if (First.Part != Second.Part ||
                (First.Part != ERedFactionRagdollPart::UpperLeg && First.Part != ERedFactionRagdollPart::LowerLeg)) continue;
            const double Overlap = CapsuleOverlap(Capsules[A], First.Radius, First.HalfHeight, Capsules[B], Second.Radius, Second.HalfHeight);
            if (Overlap <= -0.5) continue;
            const float Less = static_cast<float>(Overlap * 0.5 + 0.25);
            First.Radius = FMath::Max(First.Radius - Less, 3.0f);
            Second.Radius = FMath::Max(Second.Radius - Less, 3.0f);
        }
    for (int32 A = 0; A < Chosen.Num(); ++A)
        for (int32 B = A + 1; B < Chosen.Num(); ++B)
        {
            const FRedFactionRagdollBody& First = OutRig.Bodies[A];
            const FRedFactionRagdollBody& Second = OutRig.Bodies[B];
            // A joint already keeps its own two parts from colliding.
            if (Second.ParentBody == A || First.ParentBody == B) continue;
            if (CapsuleOverlap(Capsules[A], First.Radius, First.HalfHeight, Capsules[B], Second.Radius, Second.HalfHeight) >
                0.2 * FMath::Min(First.Radius, Second.Radius)) OutRig.IgnoredPairs.Emplace(A, B);
        }

    // Joints.
    for (int32 Body = 0; Body < Chosen.Num(); ++Body)
    {
        FRedFactionRagdollBody& Entry = OutRig.Bodies[Body];
        const FTransform& Bone = BindTransforms[Entry.BoneIndex];
        Entry.Capsule = Capsules[Body].GetRelativeTransform(Bone);
        if (Entry.ParentBody == INDEX_NONE) continue;
        const FVector Own = Directions[Body];
        const FVector ParentDirection = Directions[Entry.ParentBody];
        const double Side = Joints[Body].X >= Joints[0].X ? 1.0 : -1.0;
        // Rotates the bind pose into the middle of the joint's range.
        FQuat Rest = FQuat::Identity;
        FVector Hinge = FVector::CrossProduct(Own, ModelFront);
        if (Hinge.SizeSquared() < 0.05) Hinge = FVector::CrossProduct(Own, FVector::UpVector);
        Hinge.Normalize();
        const auto Bend = [&](const FVector& Towards, const double Least, const double Most)
        {
            FVector Axis = FVector::CrossProduct(ParentDirection, Towards);
            if (Axis.SizeSquared() < 0.05) return false;
            Axis.Normalize();
            Hinge = Axis;
            const FVector Flat = FVector::VectorPlaneProject(Own, Axis).GetSafeNormal();
            const FVector Middle = FQuat(Axis, FMath::DegreesToRadians((Least + Most) * 0.5)).RotateVector(ParentDirection);
            Rest = FQuat::FindBetweenNormals(Flat, Middle);
            Entry.Swing1Degrees = static_cast<float>((Most - Least) * 0.5);
            return true;
        };
        const auto Limits = [&Entry](const float Swing1, const float Swing2, const float Twist)
        {
            Entry.Swing1Degrees = Swing1; Entry.Swing2Degrees = Swing2; Entry.TwistDegrees = Twist;
        };
        switch (Entry.Part)
        {
        case ERedFactionRagdollPart::LowerLeg:
            Limits(60.0f, 6.0f, 8.0f);
            Bend(-ModelFront, 0.0, 115.0);
            break;
        case ERedFactionRagdollPart::LowerArm:
            Limits(65.0f, 8.0f, 30.0f);
            Bend(ModelFront, 0.0, 135.0);
            break;
        case ERedFactionRagdollPart::UpperLeg:
            Limits(38.0f, 20.0f, 18.0f);
            Rest = FQuat::FindBetweenNormals(Own, (Down + ModelFront * 0.27 + FVector(Side * 0.12, 0.0, 0.0)).GetSafeNormal());
            Hinge = FVector(1.0, 0.0, 0.0);
            break;
        case ERedFactionRagdollPart::UpperArm:
            Limits(70.0f, 65.0f, 40.0f);
            Rest = FQuat::FindBetweenNormals(Own, (Down * 0.8 + ModelFront * 0.35 + FVector(Side * 0.6, 0.0, 0.0)).GetSafeNormal());
            break;
        case ERedFactionRagdollPart::Core: case ERedFactionRagdollPart::Spine: Limits(12.0f, 11.0f, 9.0f); break;
        case ERedFactionRagdollPart::Head: Limits(38.0f, 30.0f, 40.0f); break;
        case ERedFactionRagdollPart::Hand: Limits(50.0f, 30.0f, 25.0f); break;
        case ERedFactionRagdollPart::Foot: Limits(28.0f, 14.0f, 12.0f); break;
        default: Limits(35.0f, 35.0f, 25.0f); break;
        }
        const FQuat Own3 = Frame(Own, Hinge);
        Entry.JointInBone = FTransform(Own3, Joints[Body]).GetRelativeTransform(Bone);
        Entry.JointInParentBone = FTransform(Rest * Own3, Joints[Body]).GetRelativeTransform(
            BindTransforms[OutRig.Bodies[Entry.ParentBody].BoneIndex]);
    }
    return true;
}
