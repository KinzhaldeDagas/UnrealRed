#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalPhysicalSpheres.h"
#include <cmath>
#include <limits>
#include <type_traits>

namespace RedFactionOriginalFacing
{
namespace Private
{
    constexpr double Pi = 3.1415927410125732421875;
    constexpr double Revolution = 6.283185482025146484375;
    constexpr double HalfPi = 1.57079637050628662109375;
    float F32(double Value) { return static_cast<float>(Value); }
    FVector3f Add(const FVector3f& A, const FVector3f& B)
    { return {F32(double(A.X)+B.X), F32(double(A.Y)+B.Y), F32(double(A.Z)+B.Z)}; }
    FVector3f Sub(const FVector3f& A, const FVector3f& B)
    { return {F32(double(A.X)-B.X), F32(double(A.Y)-B.Y), F32(double(A.Z)-B.Z)}; }
    FVector3f Scale(const FVector3f& A, float B)
    { return {F32(double(A.X)*B), F32(double(A.Y)*B), F32(double(A.Z)*B)}; }
    FVector3f Divide(const FVector3f& A, float B)
    { return {F32(double(A.X)/B), F32(double(A.Y)/B), F32(double(A.Z)/B)}; }
    float Dot(const FVector3f& A, const FVector3f& B)
    { return F32(double(A.X)*B.X+double(A.Y)*B.Y+double(A.Z)*B.Z); }
    FVector3f Cross(const FVector3f& A, const FVector3f& B)
    { return {F32(double(A.Y)*B.Z-double(A.Z)*B.Y), F32(double(A.Z)*B.X-double(A.X)*B.Z), F32(double(A.X)*B.Y-double(A.Y)*B.X)}; }
    float Length(const FVector3f& A) { return F32(std::sqrt(double(Dot(A,A)))); }
    FVector3f NormalizeReciprocal(const FVector3f& A)
    { return Scale(A, F32(1.0/double(Length(A)))); }
    FVector3f NormalizeOrUnitX(const FVector3f& A)
    { const float L=Length(A); return L>0.0f ? Scale(A,F32(1.0/double(L))) : FVector3f(1,0,0); }
    float Clamp(float V, float Low, float High)
    { if (V<Low) return Low; if (V>High) return High; return V; }
    float Sin(float V) { return F32(std::sin(double(V))); }
    float Cos(float V) { return F32(std::cos(double(V))); }
    float Acos(float V) { return F32(std::acos(double(V))); }
    float Exp(float V) { return F32(std::exp(double(V))); }
    FVector3f Rows(const FMatrixRF& M, const FVector3f& V)
    { return {Dot(M.Right,V),Dot(M.Up,V),Dot(M.Forward,V)}; }
    FVector3f Columns(const FMatrixRF& M, const FVector3f& V)
    {
        return {F32(double(M.Right.X)*V.X+double(M.Up.X)*V.Y+double(M.Forward.X)*V.Z),
            F32(double(M.Right.Y)*V.X+double(M.Up.Y)*V.Y+double(M.Forward.Y)*V.Z),
            F32(double(M.Right.Z)*V.X+double(M.Up.Z)*V.Y+double(M.Forward.Z)*V.Z)};
    }
    FMatrixRF Repair(const FMatrixRF& M)
    {
        FMatrixRF R; R.Forward=NormalizeReciprocal(M.Forward);
        if (!(Length(M.Up)<=0.0f)) R.Up=NormalizeReciprocal(M.Up);
        else if (!(Length(M.Right)<=0.0f)) R.Up=Cross(R.Forward,M.Right);
        else if (R.Forward.X==0.0f && R.Forward.Z==0.0f && R.Forward.Y!=0.0f) R.Up={0,0,1};
        else R.Up={0,1,0};
        R.Right=Cross(R.Up,R.Forward); R.Up=Cross(R.Forward,R.Right); return R;
    }
    FMatrixRF PitchHeading(const FVector3f& Euler)
    {
        FMatrixRF M; M.Right={Cos(Euler.Y),0,F32(-double(Sin(Euler.Y)))};
        M.Forward.Y=Sin(Euler.X); const float Horizontal=F32(1.0-std::fabs(double(M.Forward.Y)));
        if (Horizontal>0.0f)
        { M.Forward.X=F32(-double(M.Right.Z)*Horizontal); M.Forward.Z=F32(double(M.Right.X)*Horizontal); }
        else { M.Forward.X=0; M.Forward.Z=0; }
        M.Up=Cross(M.Forward,M.Right); return Repair(M);
    }
    float WrapOnce(float V)
    { if (double(V)>Revolution) return F32(double(V)-Revolution); if (double(V)<-Revolution) return F32(double(V)+Revolution); return V; }
    FVector3f EulerAdd(const FVector3f& A, const FVector3f& B, bool WrapPitch)
    {
        auto V=Add(A,B); V.X=WrapPitch ? WrapOnce(V.X) : Clamp(V.X,F32(-HalfPi),F32(HalfPi));
        V.Y=WrapOnce(V.Y); V.Z=WrapOnce(V.Z); return V;
    }
    FVector3f Filter(const FVector3f& V, const FDescriptor& D, bool View)
    {
        FVector3f R; const float A[3]={V.X,V.Y,V.Z}; float* Out[3]={&R.X,&R.Y,&R.Z};
        for (int32 I=0;I<3;++I) if (View ? D.RotationReferences[I]==1 : D.RotationReferences[I]!=0&&D.RotationReferences[I]!=1) *Out[I]=A[I];
        return R;
    }
    float AtanRatio(float Y, float X)
    {
        if (X==0.0f) {if(Y==0.0f)return 0.0f;return Y>0.0f?F32(HalfPi):F32(-HalfPi);}
        const float Ratio=F32(double(Y)/X),Angle=F32(std::atan(double(Ratio)));
        return X<0.0f?F32(double(Angle)+Pi):Angle;
    }
    FVector3f ExtractEuler(const FMatrixRF& M)
    {
        const float Heading=M.Forward.X==0.0f&&M.Forward.Z==0.0f ? 0.0f : AtanRatio(M.Forward.X,M.Forward.Z);
        const float S=Sin(Heading),C=Cos(Heading);
        const float D=!(std::fabs(double(C))<std::fabs(double(S))) ? F32(double(M.Forward.Z)*C) : F32(double(M.Forward.X)*S);
        const float Pitch=D==0.0f&&M.Forward.Y==0.0f ? 0.0f : AtanRatio(F32(-double(M.Forward.Y)),D);
        float Bank=0;
        if (D!=0.0f)
        { const float A=F32(double(M.Right.Y)/D),B=F32(double(M.Up.Y)/D); if (A!=0.0f||B!=0.0f) Bank=AtanRatio(A,B); }
        return {Pitch,Heading,Bank};
    }
    bool EqualLiteral(const FString& Text, const TCHAR* Literal)
    {
        int32 I=0;
        for (;Literal[I];++I)
        {
            if (I>=Text.Len()) return false;
            uint32 A=static_cast<uint32>(static_cast<std::make_unsigned_t<TCHAR>>(Text[I]));
            uint32 B=static_cast<uint32>(Literal[I]);
            if (A>='A'&&A<='Z') A+='a'-'A'; if (B>='A'&&B<='Z') B+='a'-'A';
            if (A!=B) return false;
        }
        return I==Text.Len();
    }
    FResult Result(EStatus Status, const TCHAR* Error, bool Completed=false, bool Changed=false)
    { FResult R;R.Status=Status;R.Diagnostic=Error;R.bCompleted=Completed;R.bChanged=Changed;return R; }
    FResult Ready(bool Changed=false) { return Result(EStatus::Ready,TEXT(""),true,Changed); }
    bool Touch(FState& S)
    { if (S.bRetired||S.Revision==MAX_uint64) { S.bRetired=true;return false; } ++S.Revision;return true; }
    bool Live(const FState& S) { return !S.bRetired&&S.Identity&&S.bConstructed; }
    void Tensor(FValues& V);
    void ConstructorPhysicsTail(FValues& V)
    {
        //42DF49..42DF61 follows the initial4D7A00(a3=0) query-word reset.
        V.Flags428|=0x3000u;
        V.bConstructorDragKnown=false;
        if(!V.Physics.bKnown||!V.Class.MaximumVelocity80.bKnown)return;
        const float Maximum=V.Class.MaximumVelocity80.Value;
        if(Maximum==0.0f){V.Physics.Drag140=100.0f;V.bConstructorDragKnown=true;return;}
        if(!V.Class.Flags724.bKnown||!V.Class.Acceleration92.bKnown)return;
        const double Denominator=double(Maximum)*((V.Class.Flags724.Value&0x40u)?2.0:1.0);
        V.Physics.Drag140=F32(double(V.Class.Acceleration92.Value)*V.Physics.Scalar152/Denominator);
        V.bConstructorDragKnown=true;
    }
    void Bounds(FValues& V)
    {
        const float R=V.Physics.Radius384;
        V.BoundsMinimum400={F32(double(V.CurrentPosition228.X)-R),F32(double(V.CurrentPosition228.Y)-R),F32(double(V.CurrentPosition228.Z)-R)};
        V.BoundsMaximum412={F32(double(V.CurrentPosition228.X)+R),F32(double(V.CurrentPosition228.Y)+R),F32(double(V.CurrentPosition228.Z)+R)};
    }
}

void FState::Revoke()
{ if (!bRetired) { bRetired=true; if (Revision!=MAX_uint64) ++Revision; } }

FResult Construct(const FConstructInputs& Inputs, FState& State)
{
    if (State.bRetired||State.bConstructed) return Private::Result(EStatus::OwnerChanged,TEXT("This body cell cannot adopt another native constructor."));
    if (!Inputs.Identity||!Inputs.Class.NativeName.bKnown||!Inputs.PositionRF.bKnown||!Inputs.Descriptor.bKnown||Inputs.NativeRawBasisRF.Num()!=9)
        return Private::Result(EStatus::Unavailable,TEXT("The native constructor has no complete raw source matrix/class/descriptor inputs."));
    FMatrixRF M; M.Right={Inputs.NativeRawBasisRF[0],Inputs.NativeRawBasisRF[1],Inputs.NativeRawBasisRF[2]};
    M.Up={Inputs.NativeRawBasisRF[3],Inputs.NativeRawBasisRF[4],Inputs.NativeRawBasisRF[5]};
    M.Forward={Inputs.NativeRawBasisRF[6],Inputs.NativeRawBasisRF[7],Inputs.NativeRawBasisRF[8]};
    if (!Private::EqualLiteral(Inputs.Class.NativeName.Value,TEXT("fighter"))&&!Private::EqualLiteral(Inputs.Class.NativeName.Value,TEXT("robot fly")))
    {
        M.Up={0,1,0};
        if (std::fabs(double(Private::Dot(M.Up,M.Forward)))>0.9900000095367431640625) M.Forward.X=Private::F32(double(M.Forward.X)+0.100000001490116119384765625);
        M.Right=Private::Cross(M.Up,M.Forward);
        if (std::fabs(double(Private::Dot(M.Up,M.Right)))>0.9900000095367431640625) M.Right.X=Private::F32(double(M.Right.X)+0.100000001490116119384765625);
        M.Forward=Private::Cross(M.Right,M.Up); M=Private::Repair(M);
    }
    auto& V=State.Values;V.Class=Inputs.Class;V.Descriptor=Inputs.Descriptor;V.Physics=Inputs.Physics;
    V.CommonPosition3C=V.CurrentPosition228=V.PredictedPosition240=Inputs.PositionRF.Value;
    V.Common72=V.Current252=V.Predicted288=M;
    if(V.Physics.bKnown)Private::Tensor(V);
    const auto Euler=Private::ExtractEuler(M);V.BodyEuler2148={0,Euler.Y,0};
    V.ViewOffset2172=Private::Filter(Private::Rows(M,Euler),V.Descriptor,true);
    V.DecayOffset2196=FVector3f::ZeroVector;
    if (Inputs.NativePlayerOption.bKnown&&Inputs.NativePlayerOption.Value==0)
    {V.PitchInputMode1824=0;V.bPitchInputModeKnown=true;}
    else if(Inputs.NativePlayerOption.bKnown&&Inputs.Class.Flags724.bKnown)
    {V.PitchInputMode1824=(Inputs.Class.Flags724.Value&0x4000u)&&Inputs.NativePlayerOption.Value==1 ? 1:0;V.bPitchInputModeKnown=true;}
    if (Inputs.Class.FieldOfView764.bKnown) {V.FieldOfView840=Inputs.Class.FieldOfView764.Value;V.bFieldOfViewKnown=true;}
    V.Flags428=0; //4D7A00's literal a3=0 initialization, before the late OR.
    Private::ConstructorPhysicsTail(V);
    //42ECBB writes Default ground material, independently of hit material464.
    V.Material4992=0;
    //4B7E00 receives entity flags that exclude4.42DB43..85 then sets4
    //only for ordered class Life68<0; NaN follows the ordinary copy path.
    V.CommonFlags124&=~4u;
    V.CommonFlags124KnownMask&=~4u;
    if (Inputs.Class.MaximumLife68.bKnown)
    {
        V.CommonFlags124KnownMask|=4u;
        if (Inputs.Class.MaximumLife68.Value<0.0f)V.CommonFlags124|=4u;
    }
    if (Inputs.CommonDamageProtectionOverride.bKnown)
    {
        V.CommonFlags124KnownMask|=4u;
        V.CommonFlags124=Inputs.CommonDamageProtectionOverride.Value ? V.CommonFlags124|4u : V.CommonFlags124&~4u;
    }
    State.Identity=Inputs.Identity;State.bConstructed=true;
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));
    return Private::Ready(true);
}
FResult InvalidateCommonDamageProtection(FState& State)
{
    if (!Private::Live(State))return Private::Result(EStatus::OwnerChanged,TEXT("The COMMON protection receipt owner was retired."));
    if (!(State.Values.CommonFlags124KnownMask&4u))return Private::Ready();
    if (!Private::Touch(State))return Private::Result(EStatus::OwnerChanged,TEXT("The COMMON protection revision domain is exhausted."));
    State.Values.CommonFlags124KnownMask&=~4u;
    return Private::Ready(true);
}
FResult WriteCommonDamageProtection(FState& State, const bool Protected)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The COMMON protection writer has no live constructed body."));
    const uint32 Before=State.Values.CommonFlags124;
    const uint32 After=Protected ? Before|4u : Before&~4u;
    if ((State.Values.CommonFlags124KnownMask&4u) && Before==After)return Private::Ready();
    if (!Private::Touch(State))return Private::Result(EStatus::OwnerChanged,TEXT("The COMMON protection revision domain is exhausted."));
    State.Values.CommonFlags124=After;State.Values.CommonFlags124KnownMask|=4u;
    return Private::Ready(true);
}
FResult SeedViewAfterNativePose(FState& State)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body constructor was retired."));
    if (State.Values.bViewKnown) return Private::Ready();
    State.Values.View2016=State.Values.Common72;State.Values.bViewKnown=true;
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));
    return Private::Ready(true);
}
FResult CaptureView(const FState& State, FViewSnapshot& Out)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native view body lifetime was retired."));
    if (State.bBatchPending||!State.bPhysicalContinuityKnown||!State.Values.bViewKnown||!State.Values.bFieldOfViewKnown)
        return Private::Result(EStatus::Unavailable,TEXT("The native retained view/FOV or physical frame is incomplete."));
    FViewSnapshot V;V.Identity=State.Identity;V.Revision=State.Revision;V.Matrix=State.Values.View2016;
    V.CommonPositionRF=State.Values.CommonPosition3C;V.Threshold840=State.Values.FieldOfView840;Out=V;return Private::Ready();
}
FResult PublishCommonPositionRF(FState& State, const FVector3f& Position)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native common position owner was retired."));
    if (!State.Values.Physics.bKnown) return Private::Result(EStatus::Unavailable,TEXT("The native position publisher has no known physical radius."));
    FValues Pending=State.Values;
    Pending.CommonPosition3C=Pending.CurrentPosition228=Pending.PredictedPosition240=Position;
    const float Radius=Pending.Physics.Radius384;
    //4BC3ED TEST AH,41h/JNZ selects point bounds for <=0 OR UNORDERED.
    if (!(Radius>0.0f)) Pending.BoundsMinimum400=Pending.BoundsMaximum412=Position;
    else
    {
        Pending.BoundsMinimum400={Private::F32(double(Position.X)-Radius),Private::F32(double(Position.Y)-Radius),Private::F32(double(Position.Z)-Radius)};
        Pending.BoundsMaximum412={Private::F32(double(Position.X)+Radius),Private::F32(double(Position.Y)+Radius),Private::F32(double(Position.Z)+Radius)};
    }
    Pending.CommonFlags124|=0x04000000u;Pending.CommonFlags124KnownMask|=0x04000000u;
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native position revision domain is exhausted."));
    State.Values=MoveTemp(Pending);
    return Private::Ready(true);
}

FResult WriteFieldOfView840(FState& State, float Threshold)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native FOV body lifetime was retired."));
    State.Values.FieldOfView840=Threshold;State.Values.bFieldOfViewKnown=true;
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));return Private::Ready(true);
}
FResult TestFacing(const FState& State,const FVector3f& CandidateCommonRF,bool& OutFacing)
{
    FViewSnapshot V;const auto Ready=CaptureView(State,V);if(Ready.Status!=EStatus::Ready)return Ready;
    const auto Direction=Private::NormalizeReciprocal(Private::Sub(CandidateCommonRF,V.CommonPositionRF));
    const float D=Private::Dot(V.Matrix.Forward,Direction);
    OutFacing=!(V.Threshold840>D); //Native AH41 branch also admits unordered.
    return Private::Ready();
}

FResult BindPhysicsInitialization(FState& State,const FPhysicsInitialization& Physics)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The physical body lifetime was retired."));
    if (State.Values.Physics.bKnown) return Private::Ready();
    if (!Physics.bKnown) return Private::Result(EStatus::Unavailable,TEXT("The native physical setup resource values are unavailable."));
    State.Values.Physics=Physics;Private::ConstructorPhysicsTail(State.Values);Private::Tensor(State.Values);Private::Bounds(State.Values);
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));
    return Private::Ready(true);
}
struct FSteeringRequest
{
    FState* Cell = nullptr;
    uint64 Identity = 0, ExpectedRevision = 0;
    int32 Step = 0;
    bool bBusy = false, bComplete = false;
    FVector3f Direction = FVector3f::ZeroVector;
    FMatrixRF View;
    float Maximum = 0, Delta = 0, HeadingError = 0, PitchError = 0, NativeError = 0;
    bool bDirectionKnown = false, bDeltaKnown = false, bViewCaptured = false;
};
FResult BeginSteering(FState& State,const FSteeringInputs& Inputs,TSharedPtr<FSteeringRequest>& InOutRequest,float& OutNativeError)
{
    auto Request=MakeShared<FSteeringRequest>();Request->Cell=&State;Request->Identity=State.Identity;Request->ExpectedRevision=State.Revision;
    InOutRequest=Request;return ContinueSteering(State,Inputs,Request,OutNativeError);
}
FResult ContinueSteering(FState& State,const FSteeringInputs& Inputs,const TSharedPtr<FSteeringRequest>& Request,float& OutNativeError)
{
    if (!Request||Request->Cell!=&State||Request->Identity!=State.Identity||!Private::Live(State)||Request->ExpectedRevision!=State.Revision)
        return Private::Result(EStatus::OwnerChanged,TEXT("The native steering request/body values were replaced."));
    auto& Q=*Request;
    const auto Yield=[&](const TCHAR* Error) {auto R=Private::Result(EStatus::Unavailable,Error,false,Q.Step>=3);R.bRequestRetained=true;return R;};
    if (Q.bBusy) return Yield(TEXT("The same steering request is already executing."));
    TGuardValue<bool> Guard(Q.bBusy,true);
    if (Q.bComplete) {OutNativeError=Q.NativeError;return Private::Ready();}
    if (State.bBatchPending) return Yield(TEXT("The prior physical batch has not completed."));
    auto& V=State.Values;
    const auto Store=[&]() {const bool Ok=Private::Touch(State);Q.ExpectedRevision=State.Revision;return Ok;};
    if (Q.Step==0)
    {
        if (!V.Class.MaxRotVel96.bKnown) return Yield(TEXT("The native class maximum rotation operand is unavailable."));
        Q.Maximum=V.Class.MaxRotVel96.Value;
        if (Q.Maximum<=0.0f) {Q.bComplete=true;Q.NativeError=0;OutNativeError=0;return Private::Ready();}
        Q.Step=1;
    }
    if (Q.Step==1)
    {
        if (!V.Descriptor.bKnown||!Inputs.DestinationRF.bKnown)
            return Yield(TEXT("The steering descriptor/destination is unavailable."));
        FVector3f Origin=V.CurrentPosition228;
        if (V.Descriptor.RotationReferences[0]==1||V.Descriptor.RotationReferences[1]==1)
        {
            if (!Inputs.ReferencePoint7D4RF.bKnown) return Yield(TEXT("The retained native7D4 steering origin is unavailable."));
            Origin=Inputs.ReferencePoint7D4RF.Value;
        }
        const auto Difference=Private::Sub(Inputs.DestinationRF.Value,Origin);const float L=Private::Length(Difference);
        if (L==0.0f) {Q.bComplete=true;Q.NativeError=0;OutNativeError=0;return Private::Ready();}
        //410A53 calls411140: store one reciprocal before component products.
        Q.Direction=Private::Scale(Difference,Private::F32(1.0/double(L)));Q.bDirectionKnown=true;Q.Step=2;
    }
    if (Q.Step==2)
    {
        if (!V.bViewKnown||!Inputs.GlobalFrameDelta.bKnown)
            return Yield(TEXT("The native steering view/frame delta is unavailable."));
        Q.View=V.View2016;Q.bViewCaptured=true;Q.Delta=Inputs.GlobalFrameDelta.Value;Q.bDeltaKnown=true;
        const auto DesiredRight=Private::NormalizeOrUnitX({Q.Direction.Z,0,Private::F32(-double(Q.Direction.X))});
        Q.HeadingError=Private::Acos(Private::Clamp(Private::Dot(DesiredRight,Q.View.Right),-1,1));
        const auto Sign=Private::Cross(Q.View.Right,DesiredRight);
        V.Angular336.Y=Private::F32((Sign.Y<0.0f?-double(Q.HeadingError):double(Q.HeadingError))/Q.Delta);
        if (!Store()) return Private::Result(EStatus::OwnerChanged,TEXT("The native steering revision domain is exhausted."));
        const FVector3f Down(0,-1,0);
        const float TargetDot=Private::Clamp(Private::Dot(Q.Direction,Down),-1,1);
        const float ViewDot=Private::Clamp(Private::Dot(Q.View.Forward,Down),-1,1);
        Q.PitchError=Private::F32(double(Private::Acos(TargetDot))-Private::Acos(ViewDot));
        V.Angular336.X=Private::F32(double(Q.PitchError)/Q.Delta);
        if (!Store()) return Private::Result(EStatus::OwnerChanged,TEXT("The native steering revision domain is exhausted."));
        const float L=Private::Length(V.Angular336);
        if (Q.Maximum<L) V.Angular336=Private::Scale(V.Angular336,Private::F32(double(Q.Maximum)/L));
        if (!Store()) return Private::Result(EStatus::OwnerChanged,TEXT("The native steering revision domain is exhausted."));
        const float Heading=Private::F32(std::fabs(double(Q.HeadingError))),Pitch=Private::F32(std::fabs(double(Q.PitchError)));
        Q.NativeError=Private::F32(double(Heading)+Pitch);Q.Step=3;
    }
    if (Q.Step==3)
    {
        if (double(Q.NativeError)>0.01)
        {
            if (!Inputs.SharedSeconds6FC428.bKnown) return Yield(TEXT("The native steering activity timestamp source is unavailable."));
            V.Activity1968=Inputs.SharedSeconds6FC428.Value;V.bActivityKnown=true;
            if (!Store()) return Private::Result(EStatus::OwnerChanged,TEXT("The native steering revision domain is exhausted."));
        }
        Q.Step=4;
    }
    if (Q.Step==4)
    {
        if (!Inputs.JeepOrContactGeomod.bKnown) return Yield(TEXT("The late native steering class predicate is unavailable."));
        if (Inputs.JeepOrContactGeomod.Value)
        {
            V.RotationInput1800=Private::Divide(V.Angular336,Q.Maximum);
            if (!Store()) return Private::Result(EStatus::OwnerChanged,TEXT("The native steering revision domain is exhausted."));
        }
        Q.Step=5;Q.bComplete=true;
    }
    OutNativeError=Q.NativeError;return Private::Ready(true);
}
FResult FrameReset(FState& State,float GlobalFrameDelta)
{
    if (!Private::Live(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native physics body was retired."));
    if (!State.Values.Physics.bKnown) return Private::Result(EStatus::Unavailable,TEXT("The native physical flags/setup are unavailable."));
    if ((State.Values.Physics.FlagsKnownMask&0x10000000u)==0) return Private::Result(EStatus::Unavailable,TEXT("The old native current-contact bit is unknown."));
    auto& V=State.Values;const uint32 Old=V.Physics.Flags424;
    V.Physics.Flags424=((Old&~0x08000000u)|((Old&0x10000000u)?0x08000000u:0u))&0xAAFFFFFFu;
    V.Physics.FlagsKnownMask|=~0xAAFFFFFFu|0x08000000u;
    V.Remaining432=GlobalFrameDelta;V.Fraction460=1.0f;V.bFractionKnown=true;V.ContactFace496=0;
    if (!Private::Touch(State)) return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));return Private::Ready(true);
}

namespace Private
{
    FMatrixRF Invert(FMatrixRF M)
    {
        const float A[9]={M.Right.X,M.Right.Y,M.Right.Z,M.Up.X,M.Up.Y,M.Up.Z,M.Forward.X,M.Forward.Y,M.Forward.Z};
        const float P0=F32(double(A[0])*A[4]*A[8]),P1=F32(double(A[1])*A[5]*A[6]),P2=F32(double(A[2])*A[3]*A[7]);
        const float N0=F32(double(A[2])*A[4]*A[6]),N1=F32(double(A[0])*A[5]*A[7]),N2=F32(double(A[1])*A[3]*A[8]);
        const float D=F32(double(P0)+P1+P2-N0-N1-N2);if(D==0.0f)return M;
        const auto Det=[](float A0,float A1,float A2,float A3){return F32(double(A0)*A3-double(A2)*A1);};
        const float C[9]={Det(A[4],A[5],A[7],A[8]),F32(-double(Det(A[1],A[2],A[7],A[8]))),Det(A[1],A[2],A[4],A[5]),
            F32(-double(Det(A[3],A[5],A[6],A[8]))),Det(A[0],A[2],A[6],A[8]),F32(-double(Det(A[0],A[2],A[3],A[5]))),
            Det(A[3],A[4],A[6],A[7]),F32(-double(Det(A[0],A[1],A[6],A[7]))),Det(A[0],A[1],A[3],A[4])};
        M.Right={F32(double(C[0])/D),F32(double(C[1])/D),F32(double(C[2])/D)};
        M.Up={F32(double(C[3])/D),F32(double(C[4])/D),F32(double(C[5])/D)};
        M.Forward={F32(double(C[6])/D),F32(double(C[7])/D),F32(double(C[8])/D)};return M;
    }
    bool FlagsKnown(const FValues& V,uint32 Mask) {return (V.Physics.FlagsKnownMask&Mask)==Mask;}
}
FResult InitializePhysics(const FClassInputs& Class,const TKnown<uint8>& Player,const TKnown<uint8>& Multiplayer,
    const FPhysicsMaterialInputs& Material,bool bStandingBodyKnown,
    TConstArrayView<RedFactionOriginalPhysicalSpheres::FBodySphere> StandingBody,FPhysicsInitialization& Out)
{
    if (!Class.Mass104.bKnown||!Material.Friction.bKnown||!Material.Restitution.bKnown)
        return Private::Result(EStatus::Unavailable,TEXT("Native physics mass/material constructor operands are unavailable."));
    uint32 Flags=0x80000000u,Known=MAX_uint32;
    bool CollisionKnown=false,Collision=false;
    if(Class.Flags724.bKnown&&(Class.Flags724.Value&0x40000u)==0){CollisionKnown=true;Collision=true;}
    else if(Class.Flags728.bKnown&&(Class.Flags728.Value&2u)){CollisionKnown=true;Collision=true;}
    else if(Class.Flags724.bKnown&&Class.Flags728.bKnown){CollisionKnown=true;Collision=false;}
    if(!CollisionKnown)return Private::Result(EStatus::Unavailable,TEXT("Native setup collision70 admission is unavailable."));
    if(Collision)Flags|=0x70u;
    if(Class.Use436.bKnown){if(Class.Use436.Value==4)Flags|=0x1000u;}else Known&=~0x1000u;
    if(Class.Flags724.bKnown){if(Class.Flags724.Value&(0x200u|0x1000u|0x400000u))Flags|=0x4000u;else Flags|=8u;}
    else Known&=~(0x4000u|8u);
    if(Player.bKnown&&Player.Value==0){/*Native player-only additions are known absent.*/}
    else
    {
        if(Player.bKnown&&Class.Flags724.bKnown){if(Player.Value==1&&(Class.Flags724.Value&0x4000u))Flags|=0x80u;}
        else Known&=~0x80u;
        if(Player.bKnown&&Multiplayer.bKnown){if(Player.Value!=0&&Multiplayer.Value!=0)Flags|=0x8000u;}
        else Known&=~0x8000u;
    }
    FPhysicsInitialization P;P.Drag140=10.0f;P.Scalar152=Class.Mass104.Value;
    P.Friction144=Material.Friction.Value;P.Restitution136=Material.Restitution.Value;
    if(Collision)
    {
        if(!bStandingBodyKnown)return Private::Result(EStatus::Unavailable,TEXT("The constructor standing body24 snapshot is unavailable."));
        if(StandingBody.Num()==0)return Private::Result(EStatus::Unsupported,TEXT("Empty body24 setup radius/backing-solid mass derivation is not represented."));
        float Tensor[9]={0,0,0,0,0,0,0,0,0};
        if(P.Scalar152<=0.0f)
        {
            if(!Material.Density.bKnown)return Private::Result(EStatus::Unavailable,TEXT("The native density operand is unavailable."));
            for(const auto& Sphere:StandingBody)
            {
                const float Cube=Private::F32(double(Sphere.RadiusRF)*Sphere.RadiusRF*Sphere.RadiusRF);
                const float Volume=Private::F32(double(Cube)*4.18879032135009765625);
                const float Mass=Private::F32(double(Material.Density.Value)*Volume);
                const double X=Sphere.OffsetRF.X,Y=Sphere.OffsetRF.Y,Z=Sphere.OffsetRF.Z;
                Tensor[0]=Private::F32((Y*Y+Z*Z)*Mass+Tensor[0]);Tensor[1]=Private::F32(double(Tensor[1])-double(Mass)*X*Y);
                Tensor[2]=Private::F32(double(Tensor[2])-double(Mass)*X*Z);Tensor[3]=Private::F32(double(Tensor[3])-double(Mass)*Y*X);
                Tensor[4]=Private::F32((X*X+Z*Z)*Mass+Tensor[4]);Tensor[5]=Private::F32(double(Tensor[5])-double(Mass)*Y*Z);
                Tensor[6]=Private::F32(double(Tensor[6])-double(Mass)*Z*X);Tensor[7]=Private::F32(double(Tensor[7])-double(Mass)*Z*Y);
                Tensor[8]=Private::F32((X*X+Y*Y)*Mass+Tensor[8]);P.Scalar152=Private::F32(double(P.Scalar152)+Mass);
            }
            P.InverseInertia.Right={Tensor[0],Tensor[1],Tensor[2]};P.InverseInertia.Up={Tensor[3],Tensor[4],Tensor[5]};
            P.InverseInertia.Forward={Tensor[6],Tensor[7],Tensor[8]};P.InverseInertia=Private::Invert(P.InverseInertia);
        }
        //Positive mass preserves the zero setup tensor, not an identity guess.
        for(const auto& Sphere:StandingBody)
        {
            const float Extent=Private::F32(double(Private::Length(Sphere.OffsetRF))+Sphere.RadiusRF);
            if(!(Extent<P.Radius384))P.Radius384=Extent;
            if(Sphere.SpringConstant>0.0f)Flags|=0x2000u;
        }
    }
    P.Flags424=Flags;P.FlagsKnownMask=Known;P.bKnown=true;Out=P;return Private::Ready();
}
namespace Private
{
    FMatrixRF Transpose(const FMatrixRF& M)
    { FMatrixRF R;R.Right={M.Right.X,M.Up.X,M.Forward.X};R.Up={M.Right.Y,M.Up.Y,M.Forward.Y};R.Forward={M.Right.Z,M.Up.Z,M.Forward.Z};return R; }
    FMatrixRF Multiply(const FMatrixRF& A,const FMatrixRF& B)
    { const auto BT=Transpose(B);FMatrixRF R;R.Right=Rows(BT,A.Right);R.Up=Rows(BT,A.Up);R.Forward=Rows(BT,A.Forward);return R; }
    void Tensor(FValues& V)
    {V.Physics.RotatedInverseInertia=Multiply(Transpose(V.Current252),Multiply(V.Physics.InverseInertia,V.Current252));}
    FVector3f SelectMotion(const FValues& V,const FFrameInputs& Inputs,const FVector3f& Input)
    {
        //4457E0:1=view,2=current body,3=external2140,all other rowsZERO.
        FMatrixRF Selected;
        const FVector3f Body[3]={V.Current252.Right,V.Current252.Up,V.Current252.Forward};
        const FVector3f View[3]={V.View2016.Right,V.View2016.Up,V.View2016.Forward};
        const FVector3f External[3]={Inputs.ExternalRows2140.Value.Right,Inputs.ExternalRows2140.Value.Up,Inputs.ExternalRows2140.Value.Forward};
        FVector3f* Out[3]={&Selected.Right,&Selected.Up,&Selected.Forward};
        for(int32 I=0;I<3;++I)
        {const int32 R=V.Descriptor.MoveReferences[I];if(R==1)*Out[I]=View[I];else if(R==2)*Out[I]=Body[I];else if(R==3)*Out[I]=External[I];}
        return Columns(Selected,Input);
    }
    FResult Missing(const TCHAR* Text){return Result(EStatus::Unavailable,Text);}
}
FResult Predict(FState& State,const FFrameInputs& Inputs)
{
    if(!Private::Live(State))return Private::Result(EStatus::OwnerChanged,TEXT("The native predictor body was retired."));
    const auto& Old=State.Values;
    if(!Old.Physics.bKnown||!Old.Descriptor.bKnown||!Inputs.GlobalFrameDelta.bKnown)
        return Private::Missing(TEXT("Native prediction setup/descriptor/global delta is unavailable."));
    if(!Private::FlagsKnown(Old,0x8000u|0x4000u|0x80u|0x01000000u))
        return Private::Missing(TEXT("The consumed native rotation flag bits are unavailable."));
    const uint32 Flags=Old.Physics.Flags424;const bool Integrate=(Flags&0x01000000u)==0;
    if(Flags&0x8000u)
    {
        if(!Inputs.IsGlobalPlayer.bKnown)return Private::Missing(TEXT("The buffered-pose global-player identity is unavailable."));
        if(!Inputs.IsGlobalPlayer.Value)return Private::Result(EStatus::Unsupported,TEXT("Native buffered pose632/4B4210/4B4360 is not represented."));
    }
    if(Flags&0x4000u)return Private::Result(EStatus::Unsupported,TEXT("The axis-angle/angular348 vehicle predictor requires its actual control/inertia producers."));
    if(Old.Descriptor.Index==15)return Private::Result(EStatus::Unsupported,TEXT("The free-Euler15 control producer is not admitted by this body frame."));
    if(!Old.bPitchInputModeKnown&&(Flags&0x80u)==0)return Private::Missing(TEXT("The native1824 pitch-input admission byte is unavailable."));
    if(Old.PitchInputMode1824||(Flags&0x80u))
        return Private::Result(EStatus::Unsupported,TEXT("The pitch-input6250 path requires its actual input/body Euler matrix producer."));
    bool PlayerControl=false;
    if(Integrate)
    {
        if(!Inputs.MultiplayerMode.bKnown)return Private::Missing(TEXT("The native multiplayer rotation selector is unavailable."));
        if(Inputs.MultiplayerMode.Value==0)
        {if(!Inputs.IsLocalPlayerOrRelated.bKnown)return Private::Missing(TEXT("The native local/related predicate is unavailable."));PlayerControl=Inputs.IsLocalPlayerOrRelated.Value;}
        else {if(!Inputs.HasPlayerFlag.bKnown)return Private::Missing(TEXT("The native common player flag is unavailable."));PlayerControl=Inputs.HasPlayerFlag.Value;}
        if(PlayerControl&&(!Old.Class.MaxRotVel96.bKnown||!Old.Class.RotAcceleration100.bKnown))
            return Private::Missing(TEXT("The player angular response class operands are unavailable."));
    }
    const int32 Mode=Old.Descriptor.Index;
    const bool Exponential=Mode==1||Mode==2||Mode==11;
    if(!Exponential)
    {
        if(Mode==3||Mode==8)return Private::Result(EStatus::Unsupported,TEXT("The horizontal/gravity predictor requires its class80/5256/gravity inputs."));
        if(!Old.Class.Use436.bKnown&&Old.Material4992==INDEX_NONE)return Private::Missing(TEXT("The native fall/vehicle translation predicate is unavailable."));
        if(Old.Class.Use436.bKnown&&Old.Class.Use436.Value==1&&Old.Material4992==INDEX_NONE)
            return Private::Result(EStatus::Unsupported,TEXT("The airborne-vehicle horizontal predictor is not admitted."));
        if(!Private::FlagsKnown(Old,0x1000u))return Private::Missing(TEXT("The native translation1000 admission bit is unavailable."));
    }
    if(Exponential)
    {
        if(Integrate&&(!Old.Class.Acceleration92.bKnown||!Inputs.Speed2240.bKnown))return Private::Missing(TEXT("The native2240 speed/class92 acceleration are unavailable."));
        if(Integrate&&(Mode==1||Mode==5)&&(!Inputs.CurrentMaterialTraction.bKnown||!Inputs.ReferenceDirection87BF48.bKnown||!Inputs.MultiplayerMode.bKnown))
            return Private::Missing(TEXT("The native traction/reference-direction operands are unavailable."));
        if(Integrate&&(Mode==1||Mode==5)&&Inputs.MultiplayerMode.Value!=0&&!Inputs.MultiplayerAcceleration87BF44.bKnown)
            return Private::Missing(TEXT("The native multiplayer acceleration operand is unavailable."));
    }
    else if((Flags&0x1000u)==0)
    {
        if(!Old.bConstructorDragKnown)return Private::Missing(TEXT("The native late-constructor drag140 operand is unavailable."));
        if(Integrate&&!Old.Class.Acceleration92.bKnown)return Private::Missing(TEXT("The native acceleration operand is unavailable."));
        if(Mode!=4&&Mode!=7&&!Inputs.MinimumDrag662E20.bKnown)return Private::Missing(TEXT("The native minimum drag operand is unavailable."));
        if(Mode==4||Mode==7) {if(!Inputs.HasPlayerFlag.bKnown)return Private::Missing(TEXT("The native drag player flag is unavailable."));}
    }
    if(Integrate)
    {
        for(int32 Axis=0;Axis<3;++Axis)
        {if(Old.Descriptor.MoveReferences[Axis]==3&&!Inputs.ExternalRows2140.bKnown)return Private::Missing(TEXT("The native external2140 movement row source is unavailable."));
         if(Old.Descriptor.MoveReferences[Axis]==1&&!Old.bViewKnown)return Private::Missing(TEXT("The native selected movement view is unavailable."));}
    }
    FValues V=Old;const float DT=V.Remaining432;
    if(Integrate)
    {
        if(PlayerControl)
        {
            const float Tau=Private::F32((double(V.Class.MaxRotVel96.Value)/V.Class.RotAcceleration100.Value)/std::log(0.05));
            const float Gain=Private::F32(1.0-double(Private::Exp(Private::F32(double(DT)/Tau))));
            const auto Desired=Private::Scale(V.RotationInput1800,V.Class.MaxRotVel96.Value);
            V.Angular336=Private::Add(V.Angular336,Private::Scale(Private::Sub(Desired,V.Angular336),Gain));
        }
        else V.Angular336=Private::Scale(V.Angular336,Private::F32(1.0-double(DT)*0.89999997615814208984375));
        //431140 forms/stores reciprocal before component products.
        V.Torque372=Private::Scale(V.Torque372,Private::F32(1.0/double(V.Physics.Scalar152)));
        V.Angular336=Private::Add(V.Angular336,V.Torque372);
    }
    const auto AngularDelta=Private::Scale(V.Angular336,DT);
    V.BodyDelta2160=Private::Filter(AngularDelta,V.Descriptor,false);
    const auto PredictedEuler=Private::EulerAdd(V.BodyEuler2148,V.BodyDelta2160,false);
    V.Current252=Private::PitchHeading(V.BodyEuler2148);V.Predicted288=Private::PitchHeading(PredictedEuler);
    V.ViewDelta2184=Private::Filter(AngularDelta,V.Descriptor,true);
    if(Exponential)
    {
        FVector3f DeltaV=FVector3f::ZeroVector;
        if(Integrate)
        {
            double Tau=double(Inputs.Speed2240.Value)/V.Class.Acceleration92.Value;
            if(Mode==1||Mode==5)
            {if(Inputs.MultiplayerMode.Value!=0)Tau=double(Inputs.Speed2240.Value)/Inputs.MultiplayerAcceleration87BF44.Value;Tau/=Inputs.CurrentMaterialTraction.Value;}
            const float Denom=Private::F32(Tau/std::log(0.05));
            const float Gain=Private::F32(1.0-double(Private::Exp(Private::F32(double(DT)/Denom))));
            const auto DesiredInput=Private::SelectMotion(V,Inputs,V.TranslationInput1812);
            FVector3f Desired=DesiredInput;
            if(Mode==1||Mode==5)
            {
                const float D=Private::Dot(V.ContactNormal448,Inputs.ReferenceDirection87BF48.Value);
                if(D!=0.0f)
                {
                    const auto Tangent=Private::Sub(DesiredInput,Private::Scale(V.ContactNormal448,Private::Dot(V.ContactNormal448,DesiredInput)));
                    const float H=Private::Dot(Private::Divide(Tangent,D),Inputs.ReferenceDirection87BF48.Value);
                    if(!(H<0.0f)&&!std::isnan(H))Desired=Private::Scale(Tangent,Private::F32(1.0-double(H)*H));
                }
            }
            const float L=Private::Length(Desired);if(L>1.0f)Desired=Private::Scale(Desired,Private::F32(1.0/double(L)));
            Desired=Private::Scale(Desired,Inputs.Speed2240.Value);
            DeltaV=Private::Add(Private::Scale(Private::Sub(Desired,V.Linear324),Gain),Private::Scale(Private::Divide(V.Force360,V.Physics.Scalar152),DT));
            V.Linear324=Private::Add(V.Linear324,DeltaV);
        }
        const float Half=Private::F32(double(DT)*0.5*DT);
        V.PredictedPosition240=Private::Sub(Private::Add(V.CurrentPosition228,Private::Scale(Private::Add(V.Linear324,V.ExtraVelocity2208),DT)),Private::Scale(DeltaV,Half));
    }
    else if((Flags&0x1000u)==0)
    {
        FVector3f A=FVector3f::ZeroVector;
        if(Integrate)
        {A=Private::SelectMotion(V,Inputs,Private::Scale(V.TranslationInput1812,V.Class.Acceleration92.Value));const float L=Private::Length(A);if(V.Class.Acceleration92.Value<L)A=Private::Scale(A,Private::F32(double(V.Class.Acceleration92.Value)/L));}
        float Drag;
        if(Mode==4||Mode==7)
        {Drag=Private::F32(2.0*V.Physics.Drag140/V.Physics.Scalar152);if(Inputs.HasPlayerFlag.Value){const float Limit=Private::F32(1.0/double(DT));Drag=Drag<Limit?Drag:Limit;}}
        else {const float Ratio=Private::F32(double(V.Physics.Drag140)/V.Physics.Scalar152);Drag=Ratio<Inputs.MinimumDrag662E20.Value?Inputs.MinimumDrag662E20.Value:Ratio;}
        A=Private::Add(Private::Sub(A,Private::Scale(V.Linear324,Drag)),Private::Divide(V.Force360,V.Physics.Scalar152));
        V.Linear324=Private::Add(V.Linear324,Private::Scale(A,DT));
        const float Half=Private::F32(0.5*double(DT)*DT);
        V.PredictedPosition240=Private::Add(Private::Add(V.CurrentPosition228,Private::Scale(Private::Add(V.Linear324,V.ExtraVelocity2208),DT)),Private::Scale(A,Half));
    }
    const float Radius=V.Physics.Radius384;
    V.BoundsMinimum400={Private::F32(double(V.CurrentPosition228.X<V.PredictedPosition240.X?V.CurrentPosition228.X:V.PredictedPosition240.X)-Radius),Private::F32(double(V.CurrentPosition228.Y<V.PredictedPosition240.Y?V.CurrentPosition228.Y:V.PredictedPosition240.Y)-Radius),Private::F32(double(V.CurrentPosition228.Z<V.PredictedPosition240.Z?V.CurrentPosition228.Z:V.PredictedPosition240.Z)-Radius)};
    V.BoundsMaximum412={Private::F32(double(V.CurrentPosition228.X>V.PredictedPosition240.X?V.CurrentPosition228.X:V.PredictedPosition240.X)+Radius),Private::F32(double(V.CurrentPosition228.Y>V.PredictedPosition240.Y?V.CurrentPosition228.Y:V.PredictedPosition240.Y)+Radius),Private::F32(double(V.CurrentPosition228.Z>V.PredictedPosition240.Z?V.CurrentPosition228.Z:V.PredictedPosition240.Z)+Radius)};
    V.Fraction460=1;V.bFractionKnown=true;V.ContactHandle484=INDEX_NONE;V.Force360=V.Torque372=FVector3f::ZeroVector;
    V.Physics.Flags424|=0x01000000u;V.Physics.FlagsKnownMask|=0x01000000u;
    State.Values=V;if(!Private::Touch(State))return Private::Result(EStatus::OwnerChanged,TEXT("The native body revision domain is exhausted."));return Private::Ready(true);
}
namespace Private
{
    bool CommitCurrent(const FState& S,const TSharedPtr<FCommitRequest>& Q)
    {return Q&&Q->Cell==&S&&Q->Identity==S.Identity&&Q->ExpectedRevision==S.Revision&&Live(S);}
    FResult FinishCommit(FState& S,FCommitRequest& Q,bool Contact)
    {
        if(Contact){S.Values.Physics.Flags424|=0x10000000u;S.Values.Physics.FlagsKnownMask|=0x10000000u;}
        S.Values.Remaining432=Q.NewRemaining;
        if(!Touch(S))return Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
        Q.ExpectedRevision=S.Revision;Q.Phase=ECommitPhase::Complete;return Ready(true);
    }
    FResult NeedCommitLeaf()
    {FResult R=Ready(true);R.bCompleted=false;R.bRequestRetained=true;return R;}
}
FResult BeginCommit(FState& State,const FFrameInputs& Inputs,TSharedPtr<FCommitRequest>& OutRequest)
{
    if(!Private::Live(State))return Private::Result(EStatus::OwnerChanged,TEXT("The native commit body was retired."));
    if(!State.Values.bFractionKnown)return Private::Missing(TEXT("The actual collision fraction is unavailable."));
    if(!Private::FlagsKnown(State.Values,0x4000u))return Private::Missing(TEXT("The native commit4000 admission bit is unavailable."));
    if(State.Values.Physics.Flags424&0x4000u)return Private::Result(EStatus::Unsupported,TEXT("The native axis-angle contact finalizer is not admitted."));
    auto Q=MakeShared<FCommitRequest>();Q->Cell=&State;Q->Identity=State.Identity;Q->ExpectedRevision=State.Revision;
    Q->OldRemaining=State.Values.Remaining432;Q->OldFraction=State.Values.Fraction460;
    const float Consumed=Private::F32(double(Q->OldRemaining)*Q->OldFraction);
    Q->NewRemaining=Private::F32(double(Q->OldRemaining)-Consumed);
    Q->Phase=Q->OldFraction<1.0f?ECommitPhase::PartialPose:ECommitPhase::UnobstructedPosition;
    OutRequest=Q;return ContinueCommit(State,Inputs,Q);
}
FResult ContinueCommit(FState& State,const FFrameInputs& Inputs,const TSharedPtr<FCommitRequest>& Request)
{
    if(!Private::CommitCurrent(State,Request))return Private::Result(EStatus::OwnerChanged,TEXT("The native contact commit receipt was replaced."));
    auto& Q=*Request;if(Q.bBusy){auto R=Private::Missing(TEXT("The same native commit is already executing."));R.bRequestRetained=true;return R;}
    TGuardValue<bool> Guard(Q.bBusy,true);auto& V=State.Values;
    const auto Yield=[&](const TCHAR* Error){auto R=Private::Missing(Error);R.bRequestRetained=true;R.bChanged=Q.Phase!=ECommitPhase::UnobstructedPosition;return R;};
    const auto Store=[&](){const bool Ok=Private::Touch(State);Q.ExpectedRevision=State.Revision;return Ok;};
    if(Q.Phase==ECommitPhase::Complete)return Private::Ready();
    if(Q.Phase==ECommitPhase::UnobstructedPosition)
    {
        V.CurrentPosition228=V.PredictedPosition240;
        if(!Store())return Private::Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
        Q.Phase=ECommitPhase::UnobstructedOffsets;
    }
    if(Q.Phase==ECommitPhase::UnobstructedOffsets)
    {
        if(!V.Class.Flags724.bKnown||!V.Class.MinimumEye108.bKnown||!V.Class.MaximumEye120.bKnown)
            return Yield(TEXT("The native angular-decay/eye-limit operands are unavailable after position commit."));
        if(V.Class.Flags724.Value&0x401200u)
        {
            if(!Inputs.GlobalFrameDelta.bKnown)return Yield(TEXT("The original global frame delta for offset decay is unavailable."));
            const float Gain=Private::Exp(Private::F32(double(Inputs.GlobalFrameDelta.Value)*-3.0));
            V.DecayOffset2196=Private::Add(Private::Scale(V.DecayOffset2196,Gain),V.BodyDelta2160);V.DecayOffset2196.Y=0;
        }
        V.ViewOffset2172=Private::Add(V.ViewOffset2172,V.ViewDelta2184);
        const auto& Low=V.Class.MinimumEye108.Value;const auto& High=V.Class.MaximumEye120.Value;
        V.ViewOffset2172.X=Private::WrapOnce(Private::Clamp(V.ViewOffset2172.X,Low.X,High.X));
        V.ViewOffset2172.Y=Private::WrapOnce(Private::Clamp(V.ViewOffset2172.Y,Low.Y,High.Y));
        V.ViewOffset2172.Z=Private::WrapOnce(Private::Clamp(V.ViewOffset2172.Z,Low.Z,High.Z));
        if(!Store())return Private::Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
        Q.Phase=ECommitPhase::UnobstructedMatrices;
    }
    if(Q.Phase==ECommitPhase::UnobstructedMatrices)
    {
        V.BodyEuler2148=Private::EulerAdd(V.BodyEuler2148,V.BodyDelta2160,false);
        V.Current252=Private::PitchHeading(V.BodyEuler2148);V.View2016=Private::PitchHeading(Private::Add(V.BodyEuler2148,V.ViewOffset2172));
        V.bViewKnown=true;V.Common72=V.Current252;V.Predicted288=V.Current252;Private::Tensor(V);
        V.Fraction460=1;V.bFractionKnown=true;Private::Bounds(V);
        if(!Store())return Private::Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
        return Private::FinishCommit(State,Q,false);
    }
    if(Q.Phase==ECommitPhase::PartialPose)
    {
        if(!Private::FlagsKnown(V,0x400000u|0x20000000u))return Yield(TEXT("The native partial-contact branch flags are unavailable."));
        if(!V.Descriptor.bKnown)return Yield(TEXT("The native partial-contact descriptor is unavailable."));
        const auto Displacement=Private::Sub(V.PredictedPosition240,V.CurrentPosition228);const float L=Private::Length(Displacement);
        if((V.Physics.Flags424&0x400000u)==0)
        {
            float F=Private::F32((double(L)*Q.OldFraction-0.0500000007450580596923828125)/L);
            if(F<0.0f)F=0.0f;V.Fraction460=F;
        }
        V.CurrentPosition228=Private::Add(V.CurrentPosition228,Private::Scale(Displacement,V.Fraction460));
        const float DT=Private::F32(double(Q.OldRemaining)*V.Fraction460);
        const auto D=Private::Filter(Private::Scale(V.Angular336,DT),V.Descriptor,false);
        V.BodyEuler2148=Private::EulerAdd(V.BodyEuler2148,D,false);V.Current252=Private::PitchHeading(V.BodyEuler2148);Private::Tensor(V);
        if(V.Physics.Flags424&0x20000000u)
        {
            V.Physics.Flags424&=~0x20000000u;
            if(!Store())return Private::Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
            return Private::FinishCommit(State,Q,false);
        }
        if(!Store())return Private::Result(EStatus::OwnerChanged,TEXT("The native commit revision domain is exhausted."));
        Q.Phase=ECommitPhase::Dispatch;
    }
    if(Q.Phase==ECommitPhase::Dispatch||Q.Phase==ECommitPhase::Response)return Private::NeedCommitLeaf();
    if(Q.Phase==ECommitPhase::Finish)return Private::FinishCommit(State,Q,true);
    return Private::Result(EStatus::Unsupported,TEXT("An unrepresented native contact commit phase was requested."));
}
FResult CompleteContactDispatch(FState& State,const TSharedPtr<FCommitRequest>& Request,int32 NativeCode)
{
    if(!Private::CommitCurrent(State,Request))return Private::Result(EStatus::OwnerChanged,TEXT("The native contact dispatch receipt was replaced."));
    auto& Q=*Request;if(Q.Phase!=ECommitPhase::Dispatch)return Private::Result(EStatus::OwnerChanged,TEXT("The native dispatch frontier was already consumed."));
    if(NativeCode==2){Q.Phase=ECommitPhase::Response;return Private::NeedCommitLeaf();}
    if(NativeCode==0)Q.NewRemaining=0;
    Q.Phase=ECommitPhase::Finish;return Private::FinishCommit(State,Q,true);
}
FResult CompleteContactResponse(FState& State,const TSharedPtr<FCommitRequest>& Request,const FMutation& Mutation)
{
    if(!Private::CommitCurrent(State,Request))return Private::Result(EStatus::OwnerChanged,TEXT("The native contact response receipt was replaced."));
    auto& Q=*Request;if(Q.Phase!=ECommitPhase::Response)return Private::Result(EStatus::OwnerChanged,TEXT("The native response frontier was already consumed."));
    if(Mutation.bWritten)
    {
        if(Mutation.Identity!=State.Identity||Mutation.ExpectedRevision!=State.Revision)
            return Private::Result(EStatus::OwnerChanged,TEXT("The native response mutation no longer owns this body."));
        State.Values=Mutation.Values;
        if(!Private::Touch(State))return Private::Result(EStatus::OwnerChanged,TEXT("The native response revision domain is exhausted."));
        Q.ExpectedRevision=State.Revision;
    }
    Q.Phase=ECommitPhase::Finish;return Private::FinishCommit(State,Q,true);
}
}
