#include "RedFactionNativeGeometryShapeSweep.h"

namespace
{
namespace RedFactionNativeShapeSweepPrivate
{
    float F32(double V){return static_cast<float>(V);}
    FVector3f Add(const FVector3f&A,const FVector3f&B)
    {return {F32(double(A.X)+B.X),F32(double(A.Y)+B.Y),F32(double(A.Z)+B.Z)};}
    FVector3f Sub(const FVector3f&A,const FVector3f&B)
    {return {F32(double(A.X)-B.X),F32(double(A.Y)-B.Y),F32(double(A.Z)-B.Z)};}
    FVector3f Scale(const FVector3f&A,float S)
    {return {F32(double(A.X)*S),F32(double(A.Y)*S),F32(double(A.Z)*S)};}
    float Dot(const FVector3f&A,const FVector3f&B)
    {return F32(double(A.X)*B.X+double(A.Y)*B.Y+double(A.Z)*B.Z);}
    FVector3f Rotate(const FRedFactionNativeGeometrySweepRows&M,const FVector3f&V)
    {return {F32(double(M.Right.X)*V.X+double(M.Up.X)*V.Y+double(M.Forward.X)*V.Z),
        F32(double(M.Right.Y)*V.X+double(M.Up.Y)*V.Y+double(M.Forward.Y)*V.Z),
        F32(double(M.Right.Z)*V.X+double(M.Up.Z)*V.Y+double(M.Forward.Z)*V.Z)};}
    FVector3f InverseRotate(const FRedFactionNativeGeometrySweepRows&M,const FVector3f&V)
    {return {Dot(M.Right,V),Dot(M.Up,V),Dot(M.Forward,V)};}
    bool StrictOverlap(const FVector3f&A,const FVector3f&B,const FVector3f&C,const FVector3f&D)
    {return A.X<D.X&&B.X>C.X&&A.Y<D.Y&&B.Y>C.Y&&A.Z<D.Z&&B.Z>C.Z;}
    void Bounds(const FVector3f&Start,const FVector3f&End,float Radius,FVector3f&Minimum,FVector3f&Maximum)
    {
        Minimum=Sub(Start.ComponentMin(End),FVector3f(Radius));
        Maximum=Add(Start.ComponentMax(End),FVector3f(Radius));
    }
}
}

ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometryShape(
    const FRedFactionNativeGeometryShapeSweepInput& InputFrame,
    TConstArrayView<FRedFactionNativeGeometryMoverSweepFrame> InputMovers,
    const TSharedPtr<const FRedFactionNativeGeometryScene>& InputWorld,
    FRedFactionNativeGeometryFaceCache& Cache,FRedFactionNativeGeometryShapeSweepResult& Result,FString& Error,
    IRedFactionNativeGeometryAlphaSampler* Alpha)
{
    using namespace RedFactionNativeShapeSweepPrivate;
    using EStatus=ERedFactionNativeGeometrySweepStatus;
    //All caller-owned frames are copied before a possible alpha/source callback.
    const auto Inputs=InputFrame;const auto World=InputWorld;Result.bHit=false;
    TArray<FRedFactionNativeGeometryMoverSweepFrame> Movers;
    for(const auto& M:InputMovers)Movers.Add(M);
    uint32 Flags=Inputs.QueryFlags|4u;
    if(double(Inputs.BroadphaseRadius)<0.0500000007450580596923828125)Flags|=0x100u;
    FRedFactionNativeGeometrySphereContact Local;Local.Fraction=Result.Contact.Fraction;
    FVector3f Minimum,Maximum;Bounds(Inputs.Start,Inputs.End,Inputs.BroadphaseRadius,Minimum,Maximum);
    const auto Delta=Sub(Inputs.End,Inputs.Start);
    for(int32 Index=0;Index<Movers.Num();++Index)
    {
        const auto Mover=Movers[Index];
        if((Mover.CommonFlagsKnownMask&0x40000u)&&(Mover.CommonFlags&0x40000u))continue;
        if(!StrictOverlap(Minimum,Maximum,Mover.BoundsMinimum,Mover.BoundsMaximum))continue;
        if(!(Mover.CommonFlagsKnownMask&0x40000u))
        {Error=TEXT("The reached native mover common40000 admission flag is unavailable.");return EStatus::Unavailable;}
        for(const auto& Sphere:Inputs.Spheres)
        {
            if(!Mover.Scene){Error=TEXT("An admitted native type9 mover has no retained solid.");return EStatus::Unavailable;}
            const auto Offset=Rotate(Inputs.CurrentRows,Sphere.Offset);
            const auto A=InverseRotate(Mover.CommonRows,Add(Offset,Sub(Inputs.Start,Mover.CurrentPosition)));
            const auto B=InverseRotate(Mover.CommonRows,Add(Offset,Sub(Inputs.End,Mover.CurrentPosition)));
            FRedFactionNativeGeometrySphereQuery Query;Query.Start=A;Query.Delta=Sub(B,A);Query.Radius=Sphere.Radius;Query.Flags=Flags;
            const auto Status=TraceRedFactionNativeGeometrySphere(Mover.Scene,Query,false,Cache,Local,Error,Alpha);
            if(Status!=EStatus::Ready)return Status;
            if(Local.HitCount>0)
            {
                Result.bHit=true;Result.Contact=Local;Result.Contact.Normal=Rotate(Mover.CommonRows,Local.Normal);
                Result.Contact.Position=Add(Rotate(Mover.CommonRows,Local.Position),Mover.CurrentPosition);
                Result.HitScene=Local.FaceScene;Result.MoverIndex=Index;Result.OtherVelocity=Mover.LinearVelocity;
                Result.bOtherVelocityKnown=Mover.bLinearVelocityKnown;
                Result.bNativeHandleKnown=Mover.bNativeHandleKnown;Result.NativeHandle=Mover.NativeHandle;
                Bounds(Inputs.Start,Add(Inputs.Start,Scale(Delta,Local.Fraction)),Inputs.BroadphaseRadius,Minimum,Maximum);
            }
        }
    }
    if(Inputs.Spheres.Num()>1)
    {
        const auto Status=BuildRedFactionNativeGeometryFaceCache(World,Minimum,Maximum,Cache,Error);
        if(Status!=EStatus::Ready)return Status;
    }
    for(const auto& Sphere:Inputs.Spheres)
    {
        FRedFactionNativeGeometrySphereQuery Query;Query.Start=Add(Rotate(Inputs.CurrentRows,Sphere.Offset),Inputs.Start);
        Query.Delta=Delta;Query.Radius=Sphere.Radius;Query.Flags=Flags;
        const auto Status=TraceRedFactionNativeGeometrySphere(World,Query,false,Cache,Local,Error,Alpha);
        if(Status!=EStatus::Ready)return Status;
        if(Local.HitCount>0)
        {
            Result.bHit=true;Result.Contact=Local;Result.HitScene=Local.FaceScene;Result.MoverIndex=INDEX_NONE;
            Result.OtherVelocity=FVector3f::ZeroVector;Result.bOtherVelocityKnown=true;
            Result.bNativeHandleKnown=true;Result.NativeHandle=0xffffffffu;
        }
    }
    ClearRedFactionNativeGeometryFaceCache(Cache);
    if(Cache.bRetired){Error=TEXT("The native collision-cache lifetime was retired before cleanup.");return EStatus::OwnerChanged;}
    Error.Reset();return EStatus::Ready;
}
FVector3f RedFactionNativeGeometrySnapdownPosition(const FVector3f&Start,const FVector3f&End,float Fraction)
{
    using namespace RedFactionNativeShapeSweepPrivate;
    auto Point=Add(Start,Scale(Sub(End,Start),Fraction));Point.Y=F32(double(Point.Y)+0.0500000007450580596923828125);return Point;
}
