#include "RedFactionOriginalWeaponDropNodes.h"

namespace RedFactionOriginalWeaponDropNodes
{
namespace Private
{
    bool Finite(const FVector3f& V)
    {
        return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
    }

    bool Finite(const FRedFactionSelectedWeaponDropFrame& Frame)
    {
        return Finite(Frame.Position) && Finite(Frame.Rows[0]) && Finite(Frame.Rows[1]) && Finite(Frame.Rows[2]);
    }

    FVector3f Rotate(const FVector3f& V, const FRedFactionSelectedWeaponDropFrame& Frame)
    {
        return FVector3f(
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].X + static_cast<double>(V.Y)*Frame.Rows[1].X + static_cast<double>(V.Z)*Frame.Rows[2].X),
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].Y + static_cast<double>(V.Y)*Frame.Rows[1].Y + static_cast<double>(V.Z)*Frame.Rows[2].Y),
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].Z + static_cast<double>(V.Y)*Frame.Rows[1].Z + static_cast<double>(V.Z)*Frame.Rows[2].Z));
    }

    bool ReadRawPropFrame(const FRedFactionMeshPropPoint& Prop, FRedFactionSelectedWeaponDropFrame& Out)
    {
        if (Prop.RawTransformValues.Num() != 7) return false;
        const auto& V = Prop.RawTransformValues;
        for (const float Value : V) if (!FMath::IsFinite(Value)) return false;
        const double X=V[0], Y=V[1], Z=V[2], W=V[3];
        // 582E90: no quaternion normalization; each coefficient stores float.
        Out.Rows[0] = FVector3f(static_cast<float>(1.0-Y*2.0*Y-Z*2.0*Z),
            static_cast<float>(X*2.0*Y-Z*2.0*W), static_cast<float>(Z*2.0*X+Y*2.0*W));
        Out.Rows[1] = FVector3f(static_cast<float>(X*2.0*Y+Z*2.0*W),
            static_cast<float>(1.0-X*2.0*X-Z*2.0*Z), static_cast<float>(Z*2.0*Y-X*2.0*W));
        Out.Rows[2] = FVector3f(static_cast<float>(X*2.0*Z-Y*2.0*W),
            static_cast<float>(Z*2.0*Y+X*2.0*W), static_cast<float>(1.0-X*2.0*X-Y*2.0*Y));
        Out.Position = FVector3f(V[4],V[5],V[6]);
        return Finite(Out);
    }

    struct FCharacterNodeResolver
    {
        const FRedFactionMeshAsset& Mesh;
        TConstArrayView<FRedFactionSelectedWeaponDropFrame> Bones;
        const TArray<FRedFactionMeshPropPoint>& Props;
        TArray<uint8> Visiting;
        FString& Error;

        bool Resolve(const int32 NativeIndex, FRedFactionSelectedWeaponDropFrame& Out)
        {
            Out = FRedFactionSelectedWeaponDropFrame();
            if (NativeIndex < 0) return true; // 585C50's negative identity node.
            const int32 BoneCount = Mesh.Bones.Num();
            if (NativeIndex < BoneCount)
            {
                if (!Bones.IsValidIndex(NativeIndex) || !Finite(Bones[NativeIndex]))
                {
                    Error = TEXT("Original selected-drop primary bone has no current evaluated pose.");
                    return false;
                }
                Out = Bones[NativeIndex];
                return true;
            }
            const int32 GeometryStart = BoneCount + Mesh.CollisionSpheres.Num();
            if (NativeIndex < GeometryStart)
            {
                Error = TEXT("Original selected-drop auxiliary sphere parent ownership is not decoded.");
                return false;
            }
            const int32 PropIndex = NativeIndex - GeometryStart;
            // The decoded native resolver returns identity outside its final
            // geometry tier; this is a proved native branch, not a bind pose.
            if (!Props.IsValidIndex(PropIndex)) return true;
            if (Visiting[PropIndex] != 0)
            {
                Error = TEXT("Original selected-drop geometry parents contain a cycle.");
                return false;
            }
            Visiting[PropIndex] = 1;
            FRedFactionSelectedWeaponDropFrame Local, Parent;
            if (!ReadRawPropFrame(Props[PropIndex],Local))
            {
                Error = TEXT("Original selected-drop geometry prop has no finite raw source transform.");
                return false;
            }
            if (!Resolve(Props[PropIndex].ParentBoneIndex,Parent)) return false;
            Out = Compose(Local,Parent);
            Visiting[PropIndex] = 0;
            if (!Finite(Out))
            {
                Error = TEXT("Original selected-drop composed geometry transform is non-finite.");
                return false;
            }
            return true;
        }
    };
}

FRedFactionSelectedWeaponDropFrame Compose(const FRedFactionSelectedWeaponDropFrame& Local,
    const FRedFactionSelectedWeaponDropFrame& Parent)
{
    FRedFactionSelectedWeaponDropFrame Out;
    for (int32 Index=0;Index<3;++Index) Out.Rows[Index]=Private::Rotate(Local.Rows[Index],Parent);
    const FVector3f Rotated = Private::Rotate(Local.Position,Parent);
    Out.Position = FVector3f(Rotated.X+Parent.Position.X, Rotated.Y+Parent.Position.Y, Rotated.Z+Parent.Position.Z);
    return Out;
}

ERedFactionSelectedWeaponDropAccess FindCharacterNodeByName(
    const FRedFactionMeshAsset& Mesh, const FString& NodeName,
    int32& OutNativeNodeIndex, FString& OutError)
{
    OutNativeNodeIndex = INDEX_NONE;
    if (!Mesh.bAnimatedSource || static_cast<uint32>(Mesh.ContainerSignature) != 0x5246434Du)
    {
        OutError = TEXT("Original character character node lookup requires a decoded V3C resource.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    // 589730 searches primary names before every other tier.
    for (int32 Index=0;Index<Mesh.Bones.Num();++Index)
    {
        if (!Mesh.Bones[Index].Name.Equals(NodeName,ESearchCase::IgnoreCase)) continue;
        OutNativeNodeIndex = Index;
        OutError.Reset();
        return ERedFactionSelectedWeaponDropAccess::Ready;
    }
    if (Mesh.HeaderPreCcrunchDumbSectionCount != 0)
    {
        OutError = TEXT("Original character auxiliary100 source nodes are not decoded.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    if (Mesh.HeaderCollisionSphereCount != Mesh.CollisionSpheres.Num())
    {
        OutError = TEXT("Original character collision-sphere node tier is incomplete.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    for (int32 Index=0;Index<Mesh.CollisionSpheres.Num();++Index)
    {
        if (Mesh.CollisionSpheres[Index].Name.Equals(NodeName,ESearchCase::IgnoreCase))
        {
            OutNativeNodeIndex = Mesh.Bones.Num()+Index;
            OutError.Reset();
            return ERedFactionSelectedWeaponDropAccess::Ready;
        }
    }
    if (Mesh.Submeshes.IsEmpty() || Mesh.Submeshes.Last().Lods.IsEmpty())
    {
        OutError = TEXT("Original character character has no reference-mesh LOD0 node tier.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    const auto& Props = Mesh.Submeshes.Last().Lods[0].PropPoints;
    for (int32 Index=0;Index<Props.Num();++Index)
    {
        if (!Props[Index].Name.Equals(NodeName,ESearchCase::IgnoreCase)) continue;
        OutNativeNodeIndex = Mesh.Bones.Num()+Mesh.CollisionSpheres.Num()+Index;
        OutError.Reset();
        return ERedFactionSelectedWeaponDropAccess::Ready;
    }
    OutError.Reset();
    return ERedFactionSelectedWeaponDropAccess::NativeRejected;
}

ERedFactionSelectedWeaponDropAccess FindCharacterPrimaryAnchorNode(
    const FRedFactionMeshAsset& Mesh, int32& OutNativeNodeIndex, FString& OutError)
{
    return FindCharacterNodeByName(Mesh,TEXT("primary_weapon_1"),OutNativeNodeIndex,OutError);
}

ERedFactionSelectedWeaponDropAccess ResolveCharacterNodeFrame(const FRedFactionMeshAsset& Mesh,
    const int32 NativeNodeIndex,
    const TConstArrayView<FRedFactionSelectedWeaponDropFrame> CurrentPrimaryBoneFrames,
    FRedFactionSelectedWeaponDropFrame& OutModelFrame, FString& OutError)
{
    OutModelFrame = FRedFactionSelectedWeaponDropFrame();
    if (NativeNodeIndex >= Mesh.Bones.Num() &&
        (Mesh.HeaderPreCcrunchDumbSectionCount != 0 || Mesh.HeaderCollisionSphereCount != Mesh.CollisionSpheres.Num()))
    {
        OutError = TEXT("Original selected-drop auxiliary node layout is not fully available.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    const TArray<FRedFactionMeshPropPoint> EmptyProps;
    const auto& Props = !Mesh.Submeshes.IsEmpty() && !Mesh.Submeshes.Last().Lods.IsEmpty()
        ? Mesh.Submeshes.Last().Lods[0].PropPoints : EmptyProps;
    Private::FCharacterNodeResolver Resolver{Mesh,CurrentPrimaryBoneFrames,Props,{},OutError};
    Resolver.Visiting.SetNumZeroed(Props.Num());
    if (!Resolver.Resolve(NativeNodeIndex,OutModelFrame)) return ERedFactionSelectedWeaponDropAccess::Unavailable;
    OutError.Reset();
    return ERedFactionSelectedWeaponDropAccess::Ready;
}

ERedFactionSelectedWeaponDropAccess ResolveCharacterPrimaryAnchor(const FRedFactionMeshAsset& Mesh,
    const TConstArrayView<FRedFactionSelectedWeaponDropFrame> CurrentPrimaryBoneFrames,
    FRedFactionSelectedWeaponDropFrame& OutModelFrame, FString& OutError)
{
    int32 NativeNodeIndex = INDEX_NONE;
    const auto Access = FindCharacterPrimaryAnchorNode(Mesh,NativeNodeIndex,OutError);
    if (Access != ERedFactionSelectedWeaponDropAccess::Ready) return Access;
    return ResolveCharacterNodeFrame(Mesh,NativeNodeIndex,CurrentPrimaryBoneFrames,OutModelFrame,OutError);
}

ERedFactionSelectedWeaponDropAccess ResolveStaticWeaponGripOffset(const FRedFactionMeshAsset& Mesh,
    bool& OutHasGrip, FVector3f& OutOffsetRF, FString& OutError)
{
    OutHasGrip = false;
    OutOffsetRF = FVector3f::ZeroVector;
    if (Mesh.bAnimatedSource || static_cast<uint32>(Mesh.ContainerSignature) != 0x52463344u)
    {
        OutError = TEXT("Original selected-drop world weapon is not a static V3M resource.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    if (Mesh.Submeshes.IsEmpty())
    {
        OutError.Reset();
        return ERedFactionSelectedWeaponDropAccess::Ready;
    }
    if (Mesh.Submeshes[0].Lods.IsEmpty())
    {
        OutError = TEXT("Original selected-drop static weapon has no first-LOD node descriptor.");
        return ERedFactionSelectedWeaponDropAccess::Unavailable;
    }
    // 5B98C0: FIRST prefix match in FIRST mesh's FIRST LOD. The static
    // 5B9840 path does not follow the record's parent field.
    for (const auto& Prop : Mesh.Submeshes[0].Lods[0].PropPoints)
    {
        if (!Prop.Name.StartsWith(TEXT("grip_1"),ESearchCase::IgnoreCase)) continue;
        if (Prop.RawTransformValues.Num()!=7)
        {
            OutError = TEXT("Original selected-drop static grip has no raw source position.");
            return ERedFactionSelectedWeaponDropAccess::Unavailable;
        }
        OutOffsetRF=FVector3f(Prop.RawTransformValues[4],Prop.RawTransformValues[5],Prop.RawTransformValues[6]);
        if (!Private::Finite(OutOffsetRF))
        {
            OutError = TEXT("Original selected-drop static grip position is non-finite.");
            return ERedFactionSelectedWeaponDropAccess::Unavailable;
        }
        OutHasGrip=true;
        break;
    }
    OutError.Reset();
    return ERedFactionSelectedWeaponDropAccess::Ready;
}
}
