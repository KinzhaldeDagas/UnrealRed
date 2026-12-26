#include "RedFactionPushRegion.h"

bool ContainsRedFactionPushRegionPoint(
    const FRedFactionLevelPushRegion& Region, const FVector& Point)
{
    if (!Region.bEnabled || Point.ContainsNaN()) return false;
    const FVector Offset = Point - Region.Position;
    if (Region.Shape == 1)
    {
        // RF 0x477D30 uses a strict sphere boundary.
        return Offset.SizeSquared() < FMath::Square(Region.Radius);
    }
    FVector Local = Offset;
    if (Region.Shape == 3)
    {
        // Native inverse rotation dots the raw matrix axes with the offset.
        Local = FVector(
            FVector::DotProduct(Offset, Region.Orientation.Right),
            -FVector::DotProduct(Offset, Region.Orientation.Forward),
            FVector::DotProduct(Offset, Region.Orientation.Up));
    }
    else if (Region.Shape != 2)
    {
        return false;
    }
    const FVector Half = Region.FullDimensions * 0.5;
    return Local.X >= -Half.X && Local.X <= Half.X &&
        Local.Y >= -Half.Y && Local.Y <= Half.Y &&
        Local.Z >= -Half.Z && Local.Z <= Half.Z;
}

const FRedFactionLevelPushRegion* FindRedFactionPushRegionAtPoint(
    const TArray<FRedFactionLevelPushRegion>& Regions, const FVector& Point)
{
    for (const FRedFactionLevelPushRegion& Region : Regions)
    {
        if (ContainsRedFactionPushRegionPoint(Region, Point)) return &Region;
    }
    return nullptr;
}

const FRedFactionLevelPushRegion* FindRedFactionJumpPadAtPoint(
    const TArray<FRedFactionLevelPushRegion>& Regions, const FVector& Point)
{
    for (const FRedFactionLevelPushRegion& Region : Regions)
    {
        if ((Region.RawFlags & 0x40) && ContainsRedFactionPushRegionPoint(Region, Point)) return &Region;
    }
    return nullptr;
}

FVector ResolveRedFactionJumpPadVelocity(const FRedFactionLevelPushRegion& Region,
    const FVector& Point, const bool bPlayer, const bool bGrounded)
{
    if ((bPlayer && (Region.RawFlags & 0x20)) || (!bGrounded && (Region.RawFlags & 0x2)))
    {
        return FVector::ZeroVector;
    }
    const FVector Direction = (Region.RawFlags & 0x10)
        ? (Point - Region.Position).GetSafeNormal()
        : Region.Orientation.Forward.GetSafeNormal();
    // RF strengths are metres per second.
    return Direction * Region.StrengthSourceUnits * 100.0f;
}

namespace NativePushRegionPrivate
{
    float F32(double V) { return static_cast<float>(V); }
    FVector3f Add(const FVector3f& A,const FVector3f& B)
    { return {F32(double(A.X)+B.X),F32(double(A.Y)+B.Y),F32(double(A.Z)+B.Z)}; }
    FVector3f Sub(const FVector3f& A,const FVector3f& B)
    { return {F32(double(A.X)-B.X),F32(double(A.Y)-B.Y),F32(double(A.Z)-B.Z)}; }
    FVector3f Scale(const FVector3f& A,float S)
    { return {F32(double(A.X)*S),F32(double(A.Y)*S),F32(double(A.Z)*S)}; }
    float Dot(const FVector3f& A,const FVector3f& B)
    { return F32(double(A.X)*B.X+double(A.Y)*B.Y+double(A.Z)*B.Z); }
    bool BoxContains(const FVector3f& P,const FVector3f& Min,const FVector3f& Max)
    {
        //56AD40 rejects only ordered out-of-range comparisons. Unordered
        //components pass individually; other ordered components still apply.
        return !(Min.X>P.X || Max.X<P.X || Min.Y>P.Y || Max.Y<P.Y || Min.Z>P.Z || Max.Z<P.Z);
    }
    FVector3f PositionRF(const FVector& P)
    { return {F32(P.X/100.0),F32(P.Z/100.0),F32(-P.Y/100.0)}; }
    FVector3f DimensionsRF(const FVector& D)
    { return {F32(D.X/100.0),F32(D.Z/100.0),F32(D.Y/100.0)}; }
    FVector3f AxisRF(const FVector& A) { return {F32(A.X),F32(A.Z),F32(-A.Y)}; }
}
ERedFactionNativePushRegionStatus QueryRedFactionPushRegionFlag40RF(
    TConstArrayView<FRedFactionLevelPushRegion> Regions,const FVector3f& PointRF,
    bool& OutContains,FString& OutError)
{
    using namespace NativePushRegionPrivate;
    for (const auto& R : Regions)
    {
        //47FC70 creates byte1 and native state setters produce canonical0/1;
        //the validated imported runtime bool owns precisely that state.
        if (!R.bEnabled || !(static_cast<uint32>(R.RawFlags)&0x40u)) continue;
        const auto Center=PositionRF(R.Position);
        bool Contains=false;
        if (R.Shape==1)
        {
            if (!R.bNativeRadiusRFKnown)
            { OutError=TEXT("Native push sphere lacks its source radius; the centimeter float is not an exact replacement.");return ERedFactionNativePushRegionStatus::Unavailable; }
            const auto Delta=Sub(PointRF,Center);
            Contains=Dot(Delta,Delta)<F32(double(R.NativeRadiusRF)*R.NativeRadiusRF);
        }
        else if (R.Shape==2)
        {
            //47FC70 constructs WORLD bounds with float stores, before queries.
            const auto Half=Scale(DimensionsRF(R.FullDimensions),.5f);
            Contains=BoxContains(PointRF,Sub(Center,Half),Add(Center,Half));
        }
        else if (R.Shape==3)
        {
            const auto Delta=Sub(PointRF,Center);
            const FVector3f Local(Dot(Delta,AxisRF(R.Orientation.Right)),
                Dot(Delta,AxisRF(R.Orientation.Up)),Dot(Delta,AxisRF(R.Orientation.Forward)));
            const auto Dimensions=DimensionsRF(R.FullDimensions);
            Contains=BoxContains(Local,Scale(Dimensions,-.5f),Scale(Dimensions,.5f));
        }
        if (Contains) {OutContains=true;OutError.Reset();return ERedFactionNativePushRegionStatus::Ready;}
    }
    OutContains=false;OutError.Reset();return ERedFactionNativePushRegionStatus::Ready;
}
