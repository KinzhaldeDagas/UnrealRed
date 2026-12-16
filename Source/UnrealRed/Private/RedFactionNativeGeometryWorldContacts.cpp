#include "RedFactionNativeGeometryWorldContacts.h"
#include <cmath>

namespace
{
namespace RedFactionNativeWorldContactsPrivate
{
    using FWorldContactRows = FRedFactionNativeGeometrySweepRows;
    using FWorldContactResult = FRedFactionNativeGeometryWorldContactResult;
    using FWorldContactSolid = FRedFactionNativeGeometryWorldContactSolid;
    using FWorldContactMover = FRedFactionNativeGeometryWorldContactMover;
    using EStatus = ERedFactionNativeGeometrySweepStatus;

    float F32(double Value) { return static_cast<float>(Value); }
    FVector3f Add(const FVector3f& A, const FVector3f& B)
    { return {F32(double(A.X)+B.X), F32(double(A.Y)+B.Y), F32(double(A.Z)+B.Z)}; }
    FVector3f Subtract(const FVector3f& A, const FVector3f& B)
    { return {F32(double(A.X)-B.X), F32(double(A.Y)-B.Y), F32(double(A.Z)-B.Z)}; }
    FVector3f Scale(const FVector3f& A, float Value)
    { return {F32(double(A.X)*Value), F32(double(A.Y)*Value), F32(double(A.Z)*Value)}; }
    float Dot(const FVector3f& A, const FVector3f& B)
    { return F32(double(A.X)*B.X+double(A.Y)*B.Y+double(A.Z)*B.Z); }
    FVector3f Rotate(const FWorldContactRows& Rows, const FVector3f& Vector)
    {
        return {F32(double(Rows.Right.X)*Vector.X+double(Rows.Up.X)*Vector.Y+double(Rows.Forward.X)*Vector.Z),
            F32(double(Rows.Right.Y)*Vector.X+double(Rows.Up.Y)*Vector.Y+double(Rows.Forward.Y)*Vector.Z),
            F32(double(Rows.Right.Z)*Vector.X+double(Rows.Up.Z)*Vector.Y+double(Rows.Forward.Z)*Vector.Z)};
    }
    FVector3f InverseRotate(const FWorldContactRows& Rows, const FVector3f& Vector)
    { return {Dot(Rows.Right,Vector),Dot(Rows.Up,Vector),Dot(Rows.Forward,Vector)}; }
    float Length(const FVector3f& Vector) { return F32(std::sqrt(double(Dot(Vector,Vector)))); }
    FVector3f NormalizeReciprocal(const FVector3f& Vector)
    { return Scale(Vector,F32(1.0/double(Length(Vector)))); }
    FVector3f NormalizeOrUnitX(const FVector3f& Vector)
    {
        const float Size = Length(Vector);
        return Size > 0.0f ? Scale(Vector,F32(1.0/double(Size))) : FVector3f(1,0,0);
    }
    bool Overlap(const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
    { return A.X<D.X && B.X>C.X && A.Y<D.Y && B.Y>C.Y && A.Z<D.Z && B.Z>C.Z; }
    void ShortenBounds(const FVector3f& Start, const FVector3f& Predicted, float Fraction,
        float Radius, FWorldContactResult& Result)
    {
        const auto End = Add(Start,Scale(Subtract(Predicted,Start),Fraction));
        Result.BoundsMinimum400 = Subtract(Start.ComponentMin(End),FVector3f(Radius));
        Result.BoundsMaximum412 = Add(Start.ComponentMax(End),FVector3f(Radius));
        Result.bBoundsChanged = true;
    }
    void ReadMetadata(const FRedFactionNativeGeometrySphereContact& Contact,
        const FWorldContactSolid& World, const TArray<FWorldContactMover>& Movers, FWorldContactResult& Result)
    {
        Result.FaceScene = Contact.FaceScene;
        Result.FaceIndex = Contact.FaceIndex;
        if (!Contact.FaceScene || !Contact.FaceScene->Faces.IsValidIndex(Contact.FaceIndex)) return;
        Result.bLiquidKnown = true;
        Result.Liquid492 = (Contact.FaceScene->Faces[Contact.FaceIndex].Flags & 4u) != 0 ? 1u : 0u;
        const FWorldContactSolid* Solid = nullptr;
        if (World.Scene.Get() == Contact.FaceScene.Get()) Solid = &World;
        else for (const auto& Mover : Movers)
            if (Mover.Solid.Scene.Get() == Contact.FaceScene.Get()) { Solid = &Mover.Solid; break; }
        if (!Solid || !Solid->FaceMetadata.IsValidIndex(Contact.FaceIndex)) return;
        const auto Metadata = Solid->FaceMetadata[Contact.FaceIndex];
        Result.bMaterialKnown = Metadata.bMaterialKnown;
        Result.Material464 = Metadata.Material464;
        Result.bRawMaterialKnown = Metadata.bRawMaterialKnown;
        Result.RawMaterial488 = Metadata.RawMaterial488;
        Result.bNativeFaceKnown = Metadata.bNativeFaceKnown;
        Result.NativeFace496 = Metadata.NativeFace496;
    }
}
}

ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometryWorldContacts(
    const FRedFactionNativeGeometryWorldContactInput& InputFrame,
    TConstArrayView<FRedFactionNativeGeometryWorldContactMover> InputMovers,
    const FRedFactionNativeGeometryWorldContactSolid& WorldFrame,
    FRedFactionNativeGeometryFaceCache& Cache,
    FRedFactionNativeGeometryWorldContactResult& Result, FString& Error,
    IRedFactionNativeGeometryAlphaSampler* Alpha)
{
    using namespace RedFactionNativeWorldContactsPrivate;
    //A source publication or alpha callback cannot invalidate a borrowed
    //caller array. Scenes are immutable, strongly retained value snapshots.
    const auto Input = InputFrame;
    const auto World = WorldFrame;
    TArray<FWorldContactMover> Movers;
    for (const auto& Mover : InputMovers) Movers.Add(Mover);
    Result.bGeometryComplete = false;
    Result.bHit = false;
    Result.CandidateCount = 0;
    Result.bBoundsChanged = false;
    if (!Input.bSourceKnown)
    { Error=TEXT("The continuous native source physics value frame is unavailable."); return EStatus::Unavailable; }
    if ((Input.PhysicsFlagsKnownMask & 0x10u) == 0)
    { Error=TEXT("The native continuous world-collision bit10 is unavailable."); return EStatus::Unavailable; }
    if ((Input.PhysicsFlags424 & 0x10u) == 0)
    { Result.bGeometryComplete=true; Error.Reset(); return EStatus::Ready; }
    Result.BoundsMinimum400 = Input.BoundsMinimum400;
    Result.BoundsMaximum412 = Input.BoundsMaximum412;

    const float Tolerance = Input.CommonType36 == 2 ? 0.0f : 0.00999999977648258209228515625f;
    uint32 Flags = Input.QueryFlags428 | 4u;
    if (double(Input.EnclosingRadius384) < 0.0500000007450580596923828125) Flags |= 0x100u;
    FWorldContactResult Bucket[16];
    int32 Count = 0;
    //The native no-op record constructor does not clear metadata. Only this
    //bound is initialized until an actual candidate replaces slot0.
    float SlotZeroFraction = Input.MaximumFraction460;
    FRedFactionNativeGeometrySphereContact Local;
    Local.Fraction = Input.MaximumFraction460;
    const auto StoreCandidate = [&](const FWorldContactResult& Candidate)
    {
        const float Difference = F32(double(Candidate.Contact.Fraction)-SlotZeroFraction);
        if (double(Difference) < -double(Tolerance))
        {
            Bucket[0] = Candidate;
            SlotZeroFraction = Candidate.Contact.Fraction;
            Count = 1;
        }
        else if (Count > 0 && Count < 16)
            Bucket[Count++] = Candidate;
        Result.CandidateCount = Count;
    };
    for (const auto& Mover : Movers)
    {
        const bool FlagKnown = (Mover.CommonFlagsKnownMask & 0x40000u) != 0;
        if (Input.CommonType36 != 2 && FlagKnown && (Mover.CommonFlags124 & 0x40000u)) continue;
        if (!Mover.bBoundsKnown)
        { Error=TEXT("The reached native mover physical bounds are unavailable."); return EStatus::Unavailable; }
        if (!Overlap(Result.BoundsMinimum400,Result.BoundsMaximum412,
            Mover.BoundsMinimum400,Mover.BoundsMaximum412)) continue;
        if (Input.CommonType36 != 2 && !FlagKnown)
        { Error=TEXT("The reached native mover common40000 flag is unavailable."); return EStatus::Unavailable; }
        if (Input.Spheres.IsEmpty()) continue;
        if (!Mover.bCurrentPoseKnown || !Mover.bPredictedPositionKnown || !Mover.bRemainingKnown)
        { Error=TEXT("The admitted continuous mover current/predicted pose or residual time is unavailable."); return EStatus::Unavailable; }
        //4D36F0 stores the completed subtraction/division expression once;
        //it neither clamps the ratio nor assumes the mover is stationary.
        const float Ratio = F32(1.0-double(Input.Remaining432)/Mover.Remaining432);
        const auto TargetStart = Add(Mover.CurrentPosition228,
            Scale(Subtract(Mover.PredictedPosition240,Mover.CurrentPosition228),Ratio));
        for (const auto& Sphere : Input.Spheres)
        {
            FRedFactionNativeGeometrySphereQuery Query;
            Query.Start = InverseRotate(Mover.Common72,Add(Rotate(Input.Current252,Sphere.Offset),
                Subtract(Input.CurrentPosition228,TargetStart)));
            const auto End = InverseRotate(Mover.Common72,Add(Rotate(Input.Predicted288,Sphere.Offset),
                Subtract(Input.PredictedPosition240,Mover.PredictedPosition240)));
            Query.Delta = Subtract(End,Query.Start);
            Query.Radius = Sphere.Radius;
            Query.Flags = Flags;
            const auto Status = TraceRedFactionNativeGeometrySphere(Mover.Solid.Scene,Query,false,Cache,Local,Error,Alpha);
            if (Status != EStatus::Ready) return Status;
            if (Local.HitCount <= 0) continue;
            FWorldContactResult Candidate;
            Candidate.Contact = Local;
            Candidate.Contact.Normal = Rotate(Mover.Common72,Local.Normal);
            Candidate.Contact.Position = Add(Rotate(Mover.Common72,Local.Position),TargetStart);
            Candidate.bOtherVelocityKnown = Mover.bLinearVelocityKnown;
            Candidate.OtherVelocity472 = Mover.LinearVelocity324;
            Candidate.bOtherHandleKnown = Mover.bNativeHandleKnown;
            Candidate.OtherHandle484 = Mover.NativeHandle44;
            ReadMetadata(Local,World,Movers,Candidate);
            StoreCandidate(Candidate);
            //This write occurs for EVERY mover hit, including one discarded
            //with count0 or because the sixteen-entry bucket is already full.
            ShortenBounds(Input.CurrentPosition228,Input.PredictedPosition240,
                Local.Fraction,Input.EnclosingRadius384,Result);
        }
    }
    if (Input.Spheres.Num() > 1)
    {
        const auto Status = BuildRedFactionNativeGeometryFaceCache(World.Scene,
            Result.BoundsMinimum400,Result.BoundsMaximum412,Cache,Error);
        if (Status != EStatus::Ready) return Status;
    }
    for (const auto& Sphere : Input.Spheres)
    {
        FRedFactionNativeGeometrySphereQuery Query;
        Query.Start = Add(Rotate(Input.Current252,Sphere.Offset),Input.CurrentPosition228);
        const auto End = Add(Rotate(Input.Predicted288,Sphere.Offset),Input.PredictedPosition240);
        Query.Delta = Subtract(End,Query.Start);
        Query.Radius = Sphere.Radius;
        Query.Flags = Flags;
        const float NearBound = F32(double(SlotZeroFraction)+Tolerance);
        //40D660 selects its SECOND argument on equality or unordered.
        Local.Fraction = 1.0f < NearBound ? 1.0f : NearBound;
        const auto Status = TraceRedFactionNativeGeometrySphere(World.Scene,Query,false,Cache,Local,Error,Alpha);
        if (Status != EStatus::Ready) return Status;
        if (Local.HitCount <= 0) continue;
        FWorldContactResult Candidate;
        Candidate.Contact = Local;
        Candidate.bOtherVelocityKnown = true;
        Candidate.OtherVelocity472 = FVector3f::ZeroVector;
        Candidate.bOtherHandleKnown = true;
        Candidate.OtherHandle484 = 0xffffffffu;
        ReadMetadata(Local,World,Movers,Candidate);
        StoreCandidate(Candidate);
    }
    if (Count > 0)
    {
        FVector3f Point = FVector3f::ZeroVector, Normal = FVector3f::ZeroVector;
        float Fraction = 1.0f;
        for (int32 Index=0; Index<Count; ++Index)
        {
            if (Fraction > Bucket[Index].Contact.Fraction) Fraction = Bucket[Index].Contact.Fraction;
            Point = Add(Point,Bucket[Index].Contact.Position);
            Normal = Add(Normal,Bucket[Index].Contact.Normal);
        }
        if (Count > 1)
        {
            Normal = NormalizeOrUnitX(Normal);
            Point = Scale(Point,F32(1.0/double(Count)));
        }
        const auto BoundsMinimum = Result.BoundsMinimum400;
        const auto BoundsMaximum = Result.BoundsMaximum412;
        const bool BoundsChanged = Result.bBoundsChanged;
        //Native metadata is SLOT0's, which need not have minimum fraction.
        Result = Bucket[0];
        Result.BoundsMinimum400 = BoundsMinimum;
        Result.BoundsMaximum412 = BoundsMaximum;
        Result.bBoundsChanged = BoundsChanged;
        Result.Contact.Position = Point;
        Result.Contact.Normal = NormalizeReciprocal(Normal);
        Result.Contact.Fraction = Fraction;
        Result.Contact.HitCount = Count;
        Result.CandidateCount = Count;
        Result.Reciprocal468 = 0.0f;
        Result.Extra500 = 0;
        Result.bHit = true;
    }
    ClearRedFactionNativeGeometryFaceCache(Cache);
    if (Cache.bRetired)
    { Error=TEXT("The native continuous-sweep cache was retired during cleanup."); return EStatus::OwnerChanged; }
    Result.bGeometryComplete = true;
    Error.Reset();
    return EStatus::Ready;
}
