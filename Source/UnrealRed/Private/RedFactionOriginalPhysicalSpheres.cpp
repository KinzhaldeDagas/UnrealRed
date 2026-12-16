#include "RedFactionOriginalPhysicalSpheres.h"

#include "RedFactionOriginalWeaponDropNodes.h"

namespace RedFactionOriginalPhysicalSpheres
{
namespace Private
{
    bool Finite(const FVector3f& V)
    {
        return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
    }

    float Store(const double Value)
    {
        return static_cast<float>(Value);
    }

    FVector3f Add(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(Store(static_cast<double>(A.X)+B.X),
            Store(static_cast<double>(A.Y)+B.Y), Store(static_cast<double>(A.Z)+B.Z));
    }

    FVector3f Subtract(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(Store(static_cast<double>(A.X)-B.X),
            Store(static_cast<double>(A.Y)-B.Y), Store(static_cast<double>(A.Z)-B.Z));
    }

    FVector3f Multiply(const FVector3f& A, const float Scalar)
    {
        return FVector3f(Store(static_cast<double>(A.X)*Scalar),
            Store(static_cast<double>(A.Y)*Scalar), Store(static_cast<double>(A.Z)*Scalar));
    }

    float Dot(const FVector3f& A, const FVector3f& B)
    {
        return Store(static_cast<double>(A.X)*B.X + static_cast<double>(A.Y)*B.Y + static_cast<double>(A.Z)*B.Z);
    }

    bool Length(const FVector3f& A, float& Out)
    {
        const float Squared = Dot(A,A); //40CFA0 stores sum before40D010.
        if (!FMath::IsFinite(Squared) || Squared < 0.0f) return false;
        Out = Store(FMath::Sqrt(static_cast<double>(Squared))); //40D010 float result.
        return FMath::IsFinite(Out);
    }

    bool ModelDomain(const FRedFactionMeshAsset& Mesh, const int32 Kind, FString& Error)
    {
        if (Mesh.HeaderCollisionSphereCount != Mesh.CollisionSpheres.Num())
        { Error = TEXT("The native model sphere source count is incomplete."); return false; }
        if ((Kind == 1 && !Mesh.bAnimatedSource && static_cast<uint32>(Mesh.ContainerSignature) == 0x52463344u) ||
            (Kind == 2 && Mesh.bAnimatedSource && static_cast<uint32>(Mesh.ContainerSignature) == 0x5246434Du))
            return true;
        Error = TEXT("The native physical sphere model kind/resource is unavailable.");
        return false;
    }

    bool ModelSphere(const FRedFactionMeshAsset& Mesh, const int32 Kind, const int32 Index,
        const TConstArrayView<FRedFactionSelectedWeaponDropFrame> Frames,
        FVector3f& OutCenter, float* OutRadius, FString& Error)
    {
        if (!Mesh.CollisionSpheres.IsValidIndex(Index))
        { Error = TEXT("The native model sphere ordinal is unavailable."); return false; }
        const FRedFactionMeshCollisionSphere& Sphere = Mesh.CollisionSpheres[Index];
        if (!Sphere.bHasRawPositionRF)
        { Error = TEXT("The native model sphere has no retained raw RF center."); return false; }
        const FVector3f Local(Sphere.RawPositionRF);
        if (!Finite(Local))
        { Error = TEXT("The native model sphere center is outside the finite RF domain."); return false; }
        FVector3f Center = Local;
        if (Kind == 2)
        {
            FRedFactionSelectedWeaponDropFrame Frame;
            if (RedFactionOriginalWeaponDropNodes::ResolveCharacterNodeFrame(
                    Mesh, Sphere.BoneIndex, Frames, Frame, Error) != ERedFactionSelectedWeaponDropAccess::Ready)
                return false;
            //562310/55EAC0: transform center by raw node affine, never scale radius.
            //55EAC0 adds translation BEFORE the one float store per axis.
            Center = FVector3f(
                Store(static_cast<double>(Local.X)*Frame.Rows[0].X + static_cast<double>(Local.Y)*Frame.Rows[1].X + static_cast<double>(Local.Z)*Frame.Rows[2].X + Frame.Position.X),
                Store(static_cast<double>(Local.X)*Frame.Rows[0].Y + static_cast<double>(Local.Y)*Frame.Rows[1].Y + static_cast<double>(Local.Z)*Frame.Rows[2].Y + Frame.Position.Y),
                Store(static_cast<double>(Local.X)*Frame.Rows[0].Z + static_cast<double>(Local.Y)*Frame.Rows[1].Z + static_cast<double>(Local.Z)*Frame.Rows[2].Z + Frame.Position.Z));
        }
        if (!Finite(Center))
        { Error = TEXT("The composed native model sphere center is non-finite."); return false; }
        if (OutRadius)
        {
            if (!Sphere.bHasRawRadiusRF || !FMath::IsFinite(Sphere.RawRadiusRF))
            { Error = TEXT("The native model sphere has no finite raw RF radius."); return false; }
            *OutRadius = Sphere.RawRadiusRF;
        }
        OutCenter = Center;
        return true;
    }

    bool PrefixMatch(const FString& Query, const FString& Name, bool& OutMatch, FString& Error)
    {
        OutMatch = false;
        if (Name.Len() < Query.Len()) return true;
        for (int32 Index=0; Index<Query.Len(); ++Index)
        {
            uint32 A = static_cast<uint32>(Name[Index]);
            uint32 B = static_cast<uint32>(Query[Index]);
            if (A > 127 || B == 0 || B > 127)
            { Error = TEXT("Native physical sphere name comparison requires the represented ASCII domain."); return false; }
            if (A >= 'A' && A <= 'Z') A += 'a'-'A';
            if (B >= 'A' && B <= 'Z') B += 'a'-'A';
            if (A != B) return true;
        }
        OutMatch = true;
        return true;
    }

    bool ApplyOverrides(const FClassInputs& Inputs, const FRedFactionMeshAsset& Mesh,
        TArray<FClassSphere>& Standing, FString& Error)
    {
        const int32 Count = FMath::Min(Inputs.Overrides.Num(),8);
        for (int32 Row=0; Row<Count; ++Row)
        {
            const FOverride& Override = Inputs.Overrides[Row];
            if (Override.Name.Len() >= 24)
            { Error = TEXT("A retained native physical sphere name exceeds terminated 24-byte storage."); return false; }
            for (const TCHAR Character : Override.Name)
                if (Character == 0 || Character > 127)
                { Error = TEXT("Retained native physical sphere names require ASCII."); return false; }
            if (!FMath::IsFinite(Override.RadiusRF) || !FMath::IsFinite(Override.SPFactor) ||
                !FMath::IsFinite(Override.MPFactor) || !FMath::IsFinite(Override.SpringConstant))
            { Error = TEXT("A native physical sphere override is outside the finite domain."); return false; }
            int32 Match = INDEX_NONE;
            for (int32 Index=0; Index<Mesh.CollisionSpheres.Num(); ++Index)
            {
                bool bMatches = false;
                if (!PrefixMatch(Override.Name,Mesh.CollisionSpheres[Index].Name,bMatches,Error)) return false;
                if (bMatches) { Match=Index; break; }
            }
            if (Match == INDEX_NONE) continue;
            if (!Standing.IsValidIndex(Match))
            { Error = TEXT("A native physical sphere override reaches beyond eight class records."); return false; }
            FClassSphere& Sphere = Standing[Match];
            Sphere.SPFactor = Override.SPFactor;
            Sphere.MPFactor = Override.MPFactor;
            if (Override.RadiusRF > 0.0f) Sphere.RadiusRF = Override.RadiusRF;
            if (Override.SpringConstant > 0.0f)
            {
                if (!Override.SpringLengthRF.IsSet() || !FMath::IsFinite(Override.SpringLengthRF.GetValue()))
                { Error = TEXT("An active native physical spring has no finite authored length."); return false; }
                Sphere.SpringConstant = Override.SpringConstant;
                Sphere.SpringLengthRF = Override.SpringLengthRF;
            }
            Sphere.ActiveFactor = Inputs.NativeMultiplayerMode ? Override.MPFactor : Override.SPFactor;
        }
        return true;
    }

    bool ChosenCenters(const FClassCache& Cache, const bool bUseCrouch,
        const TArray<FClassSphere>*& Out, FString& Error)
    {
        if (!Cache.bStandingReady || Cache.Standing.Num() < 1 || Cache.Standing.Num() > 8)
        { Error = TEXT("The native standing physical class cache is unavailable."); return false; }
        if (bUseCrouch && (!Cache.bHasCrouch || !Cache.bCrouchReady || Cache.Crouch.Num()!=Cache.Standing.Num()))
        { Error = TEXT("The native crouch physical class cache is unavailable."); return false; }
        Out = bUseCrouch ? &Cache.Crouch : &Cache.Standing;
        for (const FClassSphere& Sphere : *Out)
            if (!Finite(Sphere.OffsetRF))
            { Error = TEXT("A cached native physical center is non-finite."); return false; }
        return true;
    }
}

bool PrepareStanding(const FClassInputs& Inputs, const FRedFactionMeshAsset& Mesh,
    const int32 NativeModelKind,
    const TConstArrayView<FRedFactionSelectedWeaponDropFrame> StandingPrimaryFrames,
    FClassCache& OutCache, FString& OutError)
{
    if (!Private::ModelDomain(Mesh,NativeModelKind,OutError)) return false;
    FClassCache Candidate;
    Candidate.bHasCrouch=Inputs.bHasCrouch;
    Candidate.NativeModelKind=NativeModelKind;
    Candidate.NativeModelSphereCount=Mesh.CollisionSpheres.Num();
    const int32 Count=FMath::Min(Mesh.CollisionSpheres.Num(),8);
    if (Count==0)
    {
        if (!Inputs.bHasFallbackModelRadiusRF || !FMath::IsFinite(Inputs.FallbackModelRadiusRF))
        { OutError=TEXT("A model without named spheres has no finite native class fallback radius."); return false; }
        FClassSphere& Sphere=Candidate.Standing.AddDefaulted_GetRef();
        Sphere.RadiusRF=Inputs.FallbackModelRadiusRF;
    }
    else
    {
        for (int32 Index=0;Index<Count;++Index)
        {
            FClassSphere& Sphere=Candidate.Standing.AddDefaulted_GetRef();
            Sphere.ModelSphereIndex=Index;
            if (!Private::ModelSphere(Mesh,NativeModelKind,Index,StandingPrimaryFrames,Sphere.OffsetRF,&Sphere.RadiusRF,OutError)) return false;
            if ((Inputs.GameplayProjectionMask&0x24000u)!=0)
            { Sphere.OffsetRF.X=0.0f; Sphere.OffsetRF.Z=0.0f; }
        }
    }
    //Native appends both base records before the standing override pass.
    if (Inputs.bHasCrouch) Candidate.Crouch=Candidate.Standing;
    if (!Private::ApplyOverrides(Inputs,Mesh,Candidate.Standing,OutError)) return false;
    Candidate.bStandingReady=true;
    Candidate.bCrouchReady=!Inputs.bHasCrouch;
    OutCache=MoveTemp(Candidate);
    OutError.Reset();
    return true;
}

bool PrepareCrouch(const FClassInputs& Inputs, const FRedFactionMeshAsset& Mesh,
    const int32 NativeModelKind,
    const TConstArrayView<FRedFactionSelectedWeaponDropFrame> CrouchPrimaryFrames,
    FClassCache& InOutCache, FString& OutError)
{
    if (!InOutCache.bStandingReady || InOutCache.bHasCrouch!=Inputs.bHasCrouch ||
        InOutCache.NativeModelKind!=NativeModelKind ||
        InOutCache.NativeModelSphereCount!=Mesh.CollisionSpheres.Num() ||
        !Private::ModelDomain(Mesh,NativeModelKind,OutError))
    { OutError=TEXT("The native physical crouch preparation does not match its standing prefix."); return false; }
    if (!Inputs.bHasCrouch)
    {
        InOutCache.bCrouchReady=true;
        OutError.Reset();
        return true;
    }
    if (InOutCache.Crouch.Num()!=InOutCache.Standing.Num())
    { OutError=TEXT("The native pre-override crouch record count is unavailable."); return false; }
    TArray<FClassSphere> Candidate=InOutCache.Crouch;
    float Clearance=0.0f;
    for (int32 Index=0;Index<Candidate.Num();++Index)
    {
        //The zero-model-sphere fallback getter fails and leaves cachedXYZ
        //untouched in native42F6C0; its dummy output radius is never consumed.
        if (InOutCache.NativeModelSphereCount>0 &&
            !Private::ModelSphere(Mesh,NativeModelKind,Index,CrouchPrimaryFrames,Candidate[Index].OffsetRF,nullptr,OutError)) return false;
        if ((Inputs.ModelProjectionMask&0x24000u)!=0)
        { Candidate[Index].OffsetRF.X=0.0f; Candidate[Index].OffsetRF.Z=0.0f; }
        const float Difference=Private::Store(static_cast<double>(InOutCache.Standing[Index].OffsetRF.Y)-Candidate[Index].OffsetRF.Y);
        if (!FMath::IsFinite(Difference))
        { OutError=TEXT("The native stance clearance difference is outside the finite domain."); return false; }
        if (Difference>=Clearance) Clearance=Difference;
    }
    InOutCache.Crouch=MoveTemp(Candidate);
    InOutCache.StandClearanceRF=Clearance;
    InOutCache.bStandClearanceKnown=true;
    InOutCache.bCrouchReady=true;
    OutError.Reset();
    return true;
}

bool CopyBody(const FClassCache& Cache, const bool bUseCrouch,
    TArray<FBodySphere>& OutBody, bool& OutActiveSprings, FString& OutError)
{
    const TArray<FClassSphere>* Centers=nullptr;
    if (!Private::ChosenCenters(Cache,bUseCrouch,Centers,OutError)) return false;
    TArray<FBodySphere> Candidate;
    bool bSprings=false;
    for (int32 Index=0;Index<Cache.Standing.Num();++Index)
    {
        const FClassSphere& Source=Cache.Standing[Index];
        if (!FMath::IsFinite(Source.RadiusRF) || !FMath::IsFinite(Source.SpringConstant) ||
            (Source.SpringConstant>0.0f && (!Source.SpringLengthRF.IsSet() || !FMath::IsFinite(Source.SpringLengthRF.GetValue()))))
        { OutError=TEXT("A native physical body record is outside the finite domain."); return false; }
        FBodySphere& Sphere=Candidate.AddDefaulted_GetRef();
        Sphere.OffsetRF=(*Centers)[Index].OffsetRF;
        Sphere.RadiusRF=Source.RadiusRF;
        Sphere.SpringConstant=Source.SpringConstant;
        Sphere.SpringLengthRF=Source.SpringLengthRF;
        if (Source.SpringConstant>0.0f) bSprings=true;
    }
    OutBody=MoveTemp(Candidate);
    OutActiveSprings=bSprings;
    OutError.Reset();
    return true;
}

bool UpdateBodyCenters(const FClassCache& Cache, const bool bUseCrouch,
    TArray<FBodySphere>& InOutBody, FString& OutError)
{
    const TArray<FClassSphere>* Centers=nullptr;
    if (!Private::ChosenCenters(Cache,bUseCrouch,Centers,OutError)) return false;
    if (InOutBody.Num()!=Centers->Num())
    { OutError=TEXT("The native physical instance and class center counts differ."); return false; }
    for (int32 Index=0;Index<InOutBody.Num();++Index) InOutBody[Index].OffsetRF=(*Centers)[Index].OffsetRF;
    OutError.Reset();
    return true;
}

bool SegmentSphere(const FVector3f& StartRF, const FVector3f& EndRF,
    const FVector3f& CenterRF, const float RadiusRF,
    FSegmentResult& OutResult, FString& OutError)
{
    if (!Private::Finite(StartRF) || !Private::Finite(EndRF) ||
        !Private::Finite(CenterRF) || !FMath::IsFinite(RadiusRF))
    { OutError=TEXT("The native segment-sphere input is outside the finite RF domain."); return false; }
    const FVector3f Delta=Private::Subtract(EndRF,StartRF);
    const FVector3f ToCenter=Private::Subtract(CenterRF,StartRF);
    float Distance=0.0f;
    if (!Private::Finite(Delta) || !Private::Finite(ToCenter) || !Private::Length(Delta,Distance))
    { OutError=TEXT("The native segment-sphere length is outside the finite domain."); return false; }
    FSegmentResult Result;
    if (Distance<=0.0f)
    {
        float CenterDistance=0.0f;
        if (!Private::Length(ToCenter,CenterDistance))
        { OutError=TEXT("The native point-sphere distance is outside the finite domain."); return false; }
        Result.bHit=RadiusRF>CenterDistance;
        Result.bPointWritten=true;
        Result.PointRF=StartRF;
    }
    else
    {
        const FVector3f Unit(Private::Store(static_cast<double>(Delta.X)/Distance),
            Private::Store(static_cast<double>(Delta.Y)/Distance),Private::Store(static_cast<double>(Delta.Z)/Distance));
        const float Projection=Private::Dot(Unit,ToCenter);
        if (!Private::Finite(Unit) || !FMath::IsFinite(Projection))
        { OutError=TEXT("The native segment-sphere projection is outside the finite domain."); return false; }
        if (Projection>=-RadiusRF && static_cast<double>(Projection)<=static_cast<double>(Distance)+RadiusRF)
        {
            const FVector3f Closest=Private::Add(StartRF,Private::Multiply(Unit,Projection));
            const FVector3f Perpendicular=Private::Subtract(Closest,CenterRF);
            float Separation=0.0f;
            if (!Private::Finite(Closest) || !Private::Finite(Perpendicular) || !Private::Length(Perpendicular,Separation))
            { OutError=TEXT("The native segment-sphere separation is outside the finite domain."); return false; }
            if (RadiusRF>Separation) //Strict tangent rejection569E62.
            {
                const float RadiusSquared=Private::Store(static_cast<double>(RadiusRF)*RadiusRF);
                const float SeparationSquared=Private::Store(static_cast<double>(Separation)*Separation);
                const float Radicand=Private::Store(static_cast<double>(RadiusSquared)-SeparationSquared);
                if (!FMath::IsFinite(RadiusSquared) || !FMath::IsFinite(SeparationSquared) || !FMath::IsFinite(Radicand) || Radicand<0.0f)
                { OutError=TEXT("The native segment-sphere root is outside the finite domain."); return false; }
                const float Root=Private::Store(FMath::Sqrt(static_cast<double>(Radicand)));
                const float Entry=Private::Store(static_cast<double>(Projection)-Root);
                Result.bHit=true;
                Result.bPointWritten=true;
                //569ECA: out-of-segment entry STILL returns1 and copiesstart.
                Result.PointRF=Entry>=0.0f && Entry<=Distance
                    ? Private::Add(StartRF,Private::Multiply(Unit,Entry)) : StartRF;
                if (!FMath::IsFinite(Root) || !FMath::IsFinite(Entry) || !Private::Finite(Result.PointRF))
                { OutError=TEXT("The native segment-sphere result is outside the finite domain."); return false; }
            }
        }
    }
    OutResult=Result;
    OutError.Reset();
    return true;
}
}
