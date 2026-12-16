#include "RedFactionOriginalContactResponse.h"
#include <cmath>

namespace RedFactionOriginalFacing
{
namespace ResponsePrivate
{
float F32(double V){return static_cast<float>(V);}
FVector3f Add(const FVector3f&A,const FVector3f&B){return {F32(double(A.X)+B.X),F32(double(A.Y)+B.Y),F32(double(A.Z)+B.Z)};}
FVector3f Sub(const FVector3f&A,const FVector3f&B){return {F32(double(A.X)-B.X),F32(double(A.Y)-B.Y),F32(double(A.Z)-B.Z)};}
FVector3f Scale(const FVector3f&A,float S){return {F32(double(A.X)*S),F32(double(A.Y)*S),F32(double(A.Z)*S)};}
FVector3f Divide(const FVector3f&A,float S){return {F32(double(A.X)/S),F32(double(A.Y)/S),F32(double(A.Z)/S)};}
double Dot(const FVector3f&A,const FVector3f&B){return double(A.X)*B.X+double(A.Y)*B.Y+double(A.Z)*B.Z;}
FVector3f Cross(const FVector3f&A,const FVector3f&B){return {F32(double(A.Y)*B.Z-double(A.Z)*B.Y),F32(double(A.Z)*B.X-double(A.X)*B.Z),F32(double(A.X)*B.Y-double(A.Y)*B.X)};}
float Length(const FVector3f&A){return F32(std::sqrt(double(F32(Dot(A,A)))));}
FVector3f NormalizeOrUnitX(const FVector3f&A){const float L=Length(A);return L>0.0f?Scale(A,F32(1.0/double(L))):FVector3f(1,0,0);}
bool Zero(const FVector3f&A){return A.X==0.0f&&A.Y==0.0f&&A.Z==0.0f;}
//40D600 and40D660 select SECOND on equality or unordered.
float Maximum(float A,float B){return A>B?A:B;}
float Minimum(float A,float B){return A<B?A:B;}
FVector3f Rotate(const FMatrixRF&M,const FVector3f&V)
{return {F32(double(M.Right.X)*V.X+double(M.Up.X)*V.Y+double(M.Forward.X)*V.Z),F32(double(M.Right.Y)*V.X+double(M.Up.Y)*V.Y+double(M.Forward.Y)*V.Z),F32(double(M.Right.Z)*V.X+double(M.Up.Z)*V.Y+double(M.Forward.Z)*V.Z)};}
bool FallOrAirborne(const FValues&V,bool& Out)
{
 if(!V.Descriptor.bKnown)return false;
 if(V.Descriptor.Index==3||V.Descriptor.Index==8){Out=true;return true;}
 if(V.Material4992!=INDEX_NONE){Out=false;return true;}
 if(!V.Class.Use436.bKnown)return false;
 Out=V.Class.Use436.Value==1;return true;
}
}
FEffectResult ApplyNativeEntityContactResponse(const FBodySnapshot& Body,const FResponseInputs& Inputs,
    IContactResponseBackend& Backend,FMutation& Out)
{
 using namespace ResponsePrivate;
 Out={};FMutation Pending;Pending.Identity=Body.Identity;Pending.ExpectedRevision=Body.Revision;Pending.Values=Body.Values;
 bool ExternalPrefix=false;
 const auto Finish=[&](EStatus Status,const FString& Error,bool Completed=false)
 {
  FEffectResult R;
  if(!Backend.IsCurrent()||Status==EStatus::OwnerChanged){Out={};R.Status=EStatus::OwnerChanged;R.Diagnostic=TEXT("The native contact-response owner changed.");return R;}
  R.Status=!Completed&&(Pending.bWritten||ExternalPrefix)&&Status==EStatus::Unavailable?EStatus::Unsupported:Status;
  R.bCompleted=Completed;R.Diagnostic=Error;Out=Pending;return R;
 };
 const auto Missing=[&](const TCHAR* Error){return Finish(EStatus::Unavailable,FString(Error));};
 const auto Snapshot=[&](){FBodySnapshot S;S.Identity=Body.Identity;S.Revision=Body.Revision;S.Values=Pending.Values;return S;};
 const auto Resolve=[&](int32 Handle,FResponseObject& Object,FString& Error)
 {
  const uint32 Raw=static_cast<uint32>(Handle);
  if(Raw==0xffffffffu||(Raw&0xffffu)>=0x400u){Object={};return EStatus::Ready;}
  return Backend.ResolveObject(Handle,Object,Error);
 };
 if(!Body.Identity||!Body.Revision||!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
 auto& V=Pending.Values;
 if(!V.bContactMetadataKnown)return Missing(TEXT("The native contact response lacks its current68-byte hit record."));
 FResponseObject Other;FString Error;
 auto Status=Resolve(V.ContactHandle484,Other,Error);
 if(Status!=EStatus::Ready)return Finish(Status,Error);
 if(!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
 float Impact=0.0f;
 if(V.Liquid492!=0)
 {
  V.Flags428&=~0x1000u;V.Liquid492=0;
  V.Linear324=Scale(V.Linear324,0.85000002384185791015625f);Impact=V.Linear324.Y;Pending.bWritten=true;
 }
 else if(!(V.ContactReciprocal468<=0.0f))
 {
  if(Other.bPresent)
  {
   bool Admitted=false;
   if(Other.HasPlayerFlag.bKnown&&!Other.HasPlayerFlag.Value)Admitted=true;
   else if(Inputs.SelfHasPlayerFlag.bKnown&&Inputs.SelfHasPlayerFlag.Value)Admitted=true;
   else if(!Other.HasPlayerFlag.bKnown||!Inputs.SelfHasPlayerFlag.bKnown)return Missing(TEXT("The reciprocal contact player-flag predicate is unknown."));
   if(Admitted)
   {
    if(!V.Descriptor.bKnown)return Missing(TEXT("The contact-response movement descriptor is unavailable."));
    const float Y=V.ContactNormal448.Y;
    if(V.Descriptor.Index==1&&Y!=0.0f&&double(Y)<0.949999988079071044921875&&double(Y)>-0.949999988079071044921875)
    {V.ContactNormal448.Y=0;V.ContactNormal448=NormalizeOrUnitX(V.ContactNormal448);Pending.bWritten=true;}
    const float OldNormal=F32(Dot(V.Linear324,V.ContactNormal448));
    const float OtherNormal=F32(Dot(Sub(V.OtherVelocity472,V.ExtraVelocity2208),V.ContactNormal448));
    Impact=F32(double(Maximum(0,OtherNormal))-Minimum(0,OldNormal));
    V.Linear324=Add(V.Linear324,Scale(V.ContactNormal448,F32(double(Impact)*1.0499999523162841796875)));Pending.bWritten=true;
   }
  }
 }
 else
 {
  if(!V.Descriptor.bKnown)return Missing(TEXT("The ordinary contact descriptor is unavailable."));
  if(V.Descriptor.Index==1&&Other.bPresent&&V.ContactNormal448.Y<-.5f&&V.OtherVelocity472.Y<0&&
      F32(Dot(Sub(V.OtherVelocity472,V.ExtraVelocity2208),Sub(V.OtherVelocity472,V.ExtraVelocity2208)))>0.100000001490116119384765625)
  {
   if(!Other.Radius384.bKnown)return Missing(TEXT("The crushing contact object's native radius is unavailable."));
   if(Other.Radius384.Value>1.0f)
   {
    if(!Inputs.HasRecord2420Or2404.bKnown)return Missing(TEXT("The native crushing body-record slots are unavailable."));
    if(Inputs.HasRecord2420Or2404.Value&&!Inputs.IsCrouched810.bKnown)return Missing(TEXT("The native810 crouched-state bit is unavailable."));
    if(!Inputs.HasRecord2420Or2404.Value||Inputs.IsCrouched810.Value)
    {
     const auto Effect=Backend.DispatchCrushDamage(Snapshot());
     if(Effect.Status==EStatus::OwnerChanged||!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,Effect.Diagnostic);
     if(!Effect.bCompleted)return Finish(Effect.Status==EStatus::Ready?EStatus::Unavailable:Effect.Status,Effect.Diagnostic);
     ExternalPrefix=true;V.Linear324=FVector3f::ZeroVector;Pending.bWritten=true;
     return Finish(Effect.Status,Effect.Diagnostic,true); //No fall tail on this path.
    }
    const auto Effect=Backend.EnterCrushBodyState(Snapshot());
    if(Effect.Status==EStatus::OwnerChanged||!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,Effect.Diagnostic);
    if(!Effect.bCompleted)return Finish(Effect.Status==EStatus::Ready?EStatus::Unavailable:Effect.Status,Effect.Diagnostic);
    ExternalPrefix=true;
    if(Effect.Status!=EStatus::Ready)return Finish(Effect.Status,Effect.Diagnostic);
   }
  }
  if(!(V.Physics.FlagsKnownMask&0x80u))return Missing(TEXT("The native contact sliding-response bit80 is unavailable."));
  if(V.Physics.Flags424&0x80u)
  {
   const auto Old=V.Linear324;
   const auto Sum=Add(Old,V.ExtraVelocity2208);
   const float OldNormal=F32(Dot(Old,V.ContactNormal448));
   auto Tangent=Sub(Old,Scale(V.ContactNormal448,OldNormal));
   const float OtherNormal=F32(Dot(V.OtherVelocity472,V.ContactNormal448));
   Impact=F32(double(OtherNormal)-Dot(Sum,V.ContactNormal448));
   if(OtherNormal>0.0f&&Zero(V.ExtraVelocity2208))
       V.Linear324=Scale(V.ContactNormal448,F32(Dot(V.OtherVelocity472,V.ContactNormal448)*1.10000002384185791015625));
   else V.Linear324=OldNormal>0.0f?Scale(V.ContactNormal448,OldNormal):FVector3f::ZeroVector;
   Pending.bWritten=true;
   if(OldNormal<0.0f)
   {
    const float Alignment=F32(Dot(NormalizeOrUnitX(Old),V.ContactNormal448));
    const float Angle=F32((double(Alignment)+1.0)*1.5);
    V.Linear324=Sub(V.Linear324,Scale(V.ContactNormal448,F32(double(OldNormal)*Angle)));
   }
   if(!Zero(Tangent))
   {
    bool Airborne=false;
    if(!FallOrAirborne(V,Airborne))return Missing(TEXT("The native437F00 tangent admission operands are unavailable."));
    bool AddTangent=Airborne;
    if(!Airborne)
    {
     const auto Input=Rotate(V.Current252,V.TranslationInput1812);
     AddTangent=Dot(Divide(Tangent,Length(Tangent)),Input)>=0.0;
     if(AddTangent&&V.Descriptor.Index==1)Tangent.Y=Maximum(Tangent.Y,0.0f);
    }
    if(AddTangent)V.Linear324=Add(V.Linear324,Tangent);
   }
  }
  else
  {
   if(!V.Class.Use436.bKnown)return Missing(TEXT("The native use-vehicle contact classification is unavailable."));
   const bool Vehicle=V.Class.Use436.Value==1;
   FVector3f PointVelocity;
   if(Vehicle)
   {
    auto Angular=V.Angular336;Angular.X=F32(-double(Angular.X));Angular=Rotate(V.Current252,Angular);
    PointVelocity=Add(Add(Cross(Angular,Sub(V.ContactPoint436,V.CurrentPosition228)),V.Linear324),V.ExtraVelocity2208);
   }
   else PointVelocity=Add(V.Linear324,V.ExtraVelocity2208);
   const double OtherNormal=Dot(V.OtherVelocity472,V.ContactNormal448);
   Impact=F32(OtherNormal-Dot(PointVelocity,V.ContactNormal448));
   const auto Impulse=Scale(V.ContactNormal448,F32(double(Impact)*1.10000002384185791015625));
   if(Dot(Impulse,V.ContactNormal448)>0.0)
   {
    V.Linear324=Add(V.Linear324,Impulse);Pending.bWritten=true;
    if(Vehicle)
    {
     int32 Count=0;Status=Backend.CaptureSphereCount(Count,Error);
     if(Status!=EStatus::Ready)return Finish(Status,Error);
     if(!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
     if(Count>1)V.Angular336=Scale(V.Angular336,.5f);
    }
    else V.Angular336=FVector3f::ZeroVector;
   }
  }
 }
 if(!Inputs.MultiplayerRuntime.bKnown)return Missing(TEXT("The native contact-damage multiplayer byte is unavailable."));
 if(Inputs.MultiplayerRuntime.Value!=0)
 {
  FResponseObject Tail;Status=Resolve(V.ContactHandle484,Tail,Error);
  if(Status!=EStatus::Ready)return Finish(Status,Error);
  if(!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
  if(Tail.bPresent)
  {
   if(!Tail.Type36.bKnown)return Missing(TEXT("The native contact-damage object type is unavailable."));
   if(Tail.Type36.Value==0||Tail.Type36.Value==2)return Finish(EStatus::Ready,TEXT(""),true);
  }
 }
 //4D4BF0.40D600 selects second0 on unordered; zero excess cannot produce
 //damage under either pure vehicle/class predicate, so no unavailable predicate
 //is guessed when the native tail has no effects for every possible answer.
 float Excess=Maximum(F32(double(Impact)-7.0),0.0f);
 if(!(Excess>0.0f))return Finish(EStatus::Ready,TEXT(""),true);
 if(V.ContactMaterial464==3)
 {
  bool Airborne=false;if(!FallOrAirborne(V,Airborne))return Missing(TEXT("The native flesh-contact fall predicate is unavailable."));
  if(!Airborne)Excess=F32(double(Excess)*.5);
 }
 float Damage=F32(double(Excess)*Excess);
 if(!V.Class.Use436.bKnown)return Missing(TEXT("The fall-damage vehicle multiplier is unavailable."));
 if(V.Class.Use436.Value==1)Damage=F32(double(Damage)+Damage);
 if(Damage<10.0f)Damage=0;
 if(!(Damage>0.0f))return Finish(EStatus::Ready,TEXT(""),true);
 if(!(V.CommonFlags124KnownMask&4u))return Missing(TEXT("The native common124 fall-damage admission bit4 is unknown."));
 if(V.CommonFlags124&4u)return Finish(EStatus::Ready,TEXT(""),true);
 bool Protected=false;Status=Backend.IsInPushRegionFlag40(V.CommonPosition3C,Protected,Error);
 if(Status!=EStatus::Ready)return Finish(Status,Error);
 if(!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
 if(Protected)return Finish(EStatus::Ready,TEXT(""),true);
 const auto Effect=Backend.DispatchFallDamageAndPresentation(Snapshot(),Damage,Inputs.MultiplayerRuntime.Value);
 if(Effect.Status==EStatus::OwnerChanged||!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,Effect.Diagnostic);
 if(!Effect.bCompleted)return Finish(Effect.Status==EStatus::Ready?EStatus::Unavailable:Effect.Status,Effect.Diagnostic);
 return Finish(Effect.Status,Effect.Diagnostic,true);
}
}
