#include "RedFactionOriginalSpring.h"

namespace RedFactionOriginalFacing
{
namespace SpringPrivate
{
float F32(double V) { return static_cast<float>(V); }
FVector3f Add(const FVector3f& A,const FVector3f& B)
{ return {F32(double(A.X)+B.X),F32(double(A.Y)+B.Y),F32(double(A.Z)+B.Z)}; }
FVector3f Sub(const FVector3f& A,const FVector3f& B)
{ return {F32(double(A.X)-B.X),F32(double(A.Y)-B.Y),F32(double(A.Z)-B.Z)}; }
FVector3f Scale(const FVector3f& A,float S)
{ return {F32(double(A.X)*S),F32(double(A.Y)*S),F32(double(A.Z)*S)}; }
FVector3f Cross(const FVector3f& A,const FVector3f& B)
{ return {F32(double(A.Y)*B.Z-double(A.Z)*B.Y),F32(double(A.Z)*B.X-double(A.X)*B.Z),F32(double(A.X)*B.Y-double(A.Y)*B.X)}; }
FVector3f Rotate(const FMatrixRF& M,const FVector3f& V)
{
 return {F32(double(M.Right.X)*V.X+double(M.Up.X)*V.Y+double(M.Forward.X)*V.Z),
 F32(double(M.Right.Y)*V.X+double(M.Up.Y)*V.Y+double(M.Forward.Y)*V.Z),
 F32(double(M.Right.Z)*V.X+double(M.Up.Z)*V.Y+double(M.Forward.Z)*V.Z)};
}
void CopyContact(FValues& V,const FContact& C)
{
 V.ContactPoint436=C.PointRF;V.ContactNormal448=C.NormalRF;V.Fraction460=C.Fraction;V.bFractionKnown=true;
 V.ContactMaterial464=C.Material;V.ContactReciprocal468=C.Reciprocal;V.OtherVelocity472=C.OtherVelocity;
 V.ContactHandle484=C.OtherHandle;V.ContactRawMaterial488=C.RawMaterial;V.Liquid492=C.Liquid;
 V.ContactFace496=C.Face;V.ContactExtra500=C.Extra;V.bContactMetadataKnown=true;
}
}
FEffectResult PrepareNativeSpringForces(const FBodySnapshot& Body,ISpringBackend& Backend,FMutation& Out)
{
 using namespace SpringPrivate;
 Out={};
 FMutation Pending;Pending.Identity=Body.Identity;Pending.ExpectedRevision=Body.Revision;Pending.Values=Body.Values;
 const auto Finish=[&](EStatus Status,const FString& Error,bool Completed=false)
 {
  FEffectResult R;
  if (!Backend.IsCurrent() || Status==EStatus::OwnerChanged)
  {Out={};R.Status=EStatus::OwnerChanged;R.Diagnostic=TEXT("The native spring body/phase was replaced.");return R;}
  R.Status=Pending.bWritten && !Completed && Status==EStatus::Unavailable ? EStatus::Unsupported : Status;
  R.bCompleted=Completed;R.Diagnostic=Error;Out=Pending;return R;
 };
 if (!Body.Identity || !Body.Revision || !Backend.IsCurrent())
 {FEffectResult R;R.Status=EStatus::OwnerChanged;R.Diagnostic=TEXT("The native spring snapshot has no current owner.");return R;}
 auto& V=Pending.Values;
 const float UpY=V.Current252.Up.Y;
 //TEST AH,5/JP admits unordered through BOTH orientation comparisons.
 if (UpY<0.0f)
 {V.Material4992=INDEX_NONE;Pending.bWritten=true;return Finish(EStatus::Ready,TEXT(""),true);}
 if (double(UpY)<0.85000002384185791015625)
  return Finish(EStatus::Ready,TEXT(""),true);
 if (V.Material4992==INDEX_NONE)
 {
  const uint32 KnownHistory=V.Physics.FlagsKnownMask&0x18000000u;
  if (!(V.Physics.Flags424&KnownHistory))
  {
   if (KnownHistory!=0x18000000u)return Finish(EStatus::Unavailable,TEXT("The native spring contact-history admission bits are unknown."));
   return Finish(EStatus::Ready,TEXT(""),true);
  }
 }
 V.Physics.Flags424&=~0x00400000u;V.Physics.FlagsKnownMask|=0x00400000u;
 V.SupportHandle2220=0;V.bSupportHandle2220Known=true;Pending.bWritten=true;
 TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> Spheres;
 FString Error;
 const auto Captured=Backend.CaptureSpheres(Spheres,Error);
 if (Captured!=EStatus::Ready)return Finish(Captured,Error);
 if (!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
 for (const auto& Sphere:Spheres)
 {
  if (!(Sphere.SpringConstant>0.0f))continue;
  if (!Sphere.SpringLengthRF.IsSet())return Finish(EStatus::Unavailable,TEXT("An active BODY24 spring length is unavailable."));
  const float Radius=F32(double(Sphere.RadiusRF)*0.5);
  auto Start=Add(Rotate(V.Current252,Sphere.OffsetRF),V.CurrentPosition228);Start.Y=F32(double(Start.Y)-Radius);
  const FVector3f Delta(0.0f,F32(-double(Sphere.SpringLengthRF.GetValue())),0.0f);
  FRedFactionNativeGeometryShapeSweepInput Query;
  Query.Start=Start;Query.End=Add(Start,Delta);Query.CurrentRows={V.Current252.Right,V.Current252.Up,V.Current252.Forward};
  Query.BroadphaseRadius=Radius;Query.QueryFlags=V.Flags428;Query.Spheres.Add({FVector3f::ZeroVector,Radius});
  FSpringContact Hit;Hit.Contact.Fraction=1.0f;
  const auto Status=Backend.Sweep(Query,Hit,Error);
  if (Status==EStatus::OwnerChanged || !Backend.IsCurrent())return Finish(EStatus::OwnerChanged,Error);
  if (!Hit.bGeometryKnown)return Finish(Status==EStatus::Ready ? EStatus::Unavailable : Status,
      Error.IsEmpty() ? FString(TEXT("The native spring query has no completed geometric result.")) : Error);
  if (!Hit.Contact.bHit)
  {if(Status!=EStatus::Ready)return Finish(Status,Error);continue;}
  if (!V.Physics.bKnown)return Finish(EStatus::Unavailable,TEXT("The spring hit has no native scalar152 mass operand."));
  const float Force=F32(double(Sphere.SpringConstant)*(1.0-double(Hit.Contact.Fraction))*V.Physics.Scalar152);
  //87BF48 is CRT-initialized native(0,1,0); this is not the surface normal.
  V.Force360=Add(V.Force360,Scale(FVector3f(0,1,0),Force));
  const auto Lever=Sub(Add(Start,Scale(Delta,Hit.Contact.Fraction)),V.CurrentPosition228);
  V.Torque372=Add(V.Torque372,Scale(Cross(Lever,V.Current252.Up),Force));
  if (!Hit.Contact.bKnown)return Finish(EStatus::Unsupported,TEXT("Native spring forces completed before unavailable68-byte contact payload ownership."));
  CopyContact(V,Hit.Contact);
  if (Status!=EStatus::Ready)return Finish(Status,Error);
  const uint32 Handle=static_cast<uint32>(Hit.Contact.OtherHandle);
  //40CE70 rejects these before touching the generation-tagged slot table.
  if (Handle!=0xffffffffu && (Handle&0xffffu)<0x400u)
  {
   bool Resolved=false;int32 ResolvedHandle=0;
   const auto Resolve=Backend.ResolveSupport(Hit.Contact.OtherHandle,Resolved,ResolvedHandle,Error);
   if (Resolve!=EStatus::Ready)return Finish(Resolve,Error);
   if (!Backend.IsCurrent())return Finish(EStatus::OwnerChanged,TEXT(""));
   if (Resolved)
   {
    if (ResolvedHandle!=Hit.Contact.OtherHandle)
        return Finish(EStatus::Unsupported,TEXT("The spring support resolver did not retain the requested generation handle."));
    V.Physics.Flags424|=0x00400000u;V.SupportHandle2220=ResolvedHandle;
   }
  }
  V.Material4992=Hit.Contact.Material;
 }
 return Finish(EStatus::Ready,TEXT(""),true);
}
}
