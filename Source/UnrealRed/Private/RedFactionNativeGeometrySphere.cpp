#include "RedFactionNativeGeometryScene.h"

#include "RedFactionNativePolygonMath.h"

namespace
{
namespace RedFactionNativeGeometrySpherePrivate
{
    enum class EQuery { AISphere, Pickup, Sight };
    double ExtendedDot(const FVector3f& A, const FVector3f& B)
    {
        return static_cast<double>(A.X) * B.X + static_cast<double>(A.Y) * B.Y +
            static_cast<double>(A.Z) * B.Z;
    }

    float PlaneDistance(const FRedFactionNativeGeometryFace& Face, const FVector3f& Point)
    {
        return static_cast<float>(ExtendedDot(Face.Normal, Point) + Face.Distance);
    }

    bool BoundsOverlap(const FVector3f& AMin, const FVector3f& AMax,
        const FVector3f& BMin, const FVector3f& BMax)
    {
        return AMin.X <= BMax.X && AMax.X >= BMin.X &&
            AMin.Y <= BMax.Y && AMax.Y >= BMin.Y &&
            AMin.Z <= BMax.Z && AMax.Z >= BMin.Z;
    }

    bool SegmentTouchesBounds(const FVector3f& Minimum, const FVector3f& Maximum,
        const FVector3f& Start, const FVector3f& End)
    {
        // 56C450: start-point outcode planes, inclusive bounds, X/Y/Z order.
        const auto Outcode = [&](const FVector3f& Point)
        {
            return (Point.X > Maximum.X ? 1 : Point.X < Minimum.X ? 2 : 0) |
                (Point.Y > Maximum.Y ? 4 : Point.Y < Minimum.Y ? 8 : 0) |
                (Point.Z > Maximum.Z ? 32 : Point.Z < Minimum.Z ? 16 : 0);
        };
        const int32 A = Outcode(Start), B = Outcode(End);
        if (A == 0 || B == 0) return true;
        if ((A & B) != 0) return false;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            const int32 High = Axis == 2 ? 32 : 1 << (Axis * 2);
            const int32 Low = Axis == 2 ? 16 : 2 << (Axis * 2);
            if ((A & (High | Low)) == 0) continue;
            const float Plane = (A & High) != 0 ? Maximum[Axis] : Minimum[Axis];
            const float Numerator = Plane - Start[Axis], Denominator = End[Axis] - Start[Axis];
            if (Denominator == 0.0f) continue;
            bool bInside = true;
            for (int32 Other = 0; Other < 3; ++Other)
            {
                if (Other == Axis) continue;
                const float Point = static_cast<float>(
                    (static_cast<double>(End[Other]) - Start[Other]) * Numerator / Denominator + Start[Other]);
                bInside &= Point >= Minimum[Other] && Point <= Maximum[Other];
            }
            if (bInside) return true;
        }
        return false;
    }

    bool FrontPlaneContact(const FRedFactionNativeGeometryFace& Face,
        const FVector3f& Start, const FVector3f& Delta, float Radius,
        float& OutFraction, FVector3f& OutContact)
    {
        // 56A420 keeps the supplied plane magnitude. Behind-plane starts and
        // non-approaching motion fail even when already within the radius.
        const float NegativeDot = static_cast<float>(-ExtendedDot(Delta, Face.Normal));
        if (NegativeDot <= 0.0f) return false;
        float Distance = PlaneDistance(Face, Start);
        if (Distance < 0.0f) return false;
        if (Distance >= Radius)
        {
            Distance = static_cast<float>(static_cast<double>(Distance) - Radius);
            if (Distance > NegativeDot) return false;
            OutFraction = Distance / NegativeDot;
            const FVector3f Offset = Face.Normal * Radius;
            const FVector3f ProjectedStart = Start - Offset;
            const FVector3f Motion = Delta * OutFraction;
            OutContact = ProjectedStart + Motion;
        }
        else
        {
            const FVector3f Offset = Face.Normal * Distance;
            OutContact = Start - Offset;
            OutFraction = 0.0f;
        }
        return true;
    }

    bool PointPlaneContact(const FRedFactionNativeGeometryFace& Face,
        const FVector3f& Start, const FVector3f& Delta,
        float& OutFraction, FVector3f& OutContact)
    {
        // 569600 has no denominator guard or t<1 restriction. A coplanar
        // 0/0 reaches the ordered projected containment test unchanged.
        const float Distance = PlaneDistance(Face, Start);
        if (Distance < 0.0f) return false;
        const float NegativeDot = static_cast<float>(-ExtendedDot(Delta, Face.Normal));
        if (Distance > NegativeDot) return false;
        OutFraction = Distance / NegativeDot;
        const FVector3f Motion = Delta * OutFraction;
        OutContact = Start + Motion;
        return true;
    }

    bool EdgeContact(const FVector3f& Start, const FVector3f& Delta, float Radius,
        const FVector3f& EdgeStart, const FVector3f& EdgeEnd, float MaximumFraction,
        float& OutFraction, FVector3f* OutContact = nullptr)
    {
        // 56A540 stores each dot/coefficient/root to float at these phases.
        // Cylinder tangency is rejected; endpoint fallback tests EDGE START
        // only, with the ordered ring supplying every start vertex.
        const FVector3f Edge = EdgeEnd - EdgeStart;
        const FVector3f Offset = Start - EdgeStart;
        const float OffsetEdge = static_cast<float>(ExtendedDot(Offset, Edge));
        const float OffsetDelta = static_cast<float>(ExtendedDot(Offset, Delta));
        const float OffsetSquared = static_cast<float>(ExtendedDot(Offset, Offset));
        const float EdgeDelta = static_cast<float>(ExtendedDot(Edge, Delta));
        const float EdgeSquared = static_cast<float>(ExtendedDot(Edge, Edge));
        const float DeltaSquared = static_cast<float>(ExtendedDot(Delta, Delta));
        float A = static_cast<float>(static_cast<double>(EdgeDelta) * EdgeDelta -
            static_cast<double>(EdgeSquared) * DeltaSquared);
        float B = static_cast<float>((static_cast<double>(OffsetEdge) * EdgeDelta -
            static_cast<double>(OffsetDelta) * EdgeSquared) * 2.0);
        float C = static_cast<float>(static_cast<double>(OffsetEdge) * OffsetEdge +
            static_cast<double>(Radius) * Radius * EdgeSquared -
            static_cast<double>(OffsetSquared) * EdgeSquared);
        float Earliest = 0.0f;
        FVector3f Contact = FVector3f(0.0f);
        bool bEndpoint = A == 0.0f;
        if (!bEndpoint)
        {
            const float Discriminant = static_cast<float>(static_cast<double>(B) * B -
                static_cast<double>(A) * 4.0 * C);
            if (Discriminant <= 0.0f) return false;
            const float Root = FMath::Sqrt(Discriminant);
            Earliest = static_cast<float>((static_cast<double>(Root) - B) / (static_cast<double>(A) * 2.0));
            float Latest = static_cast<float>((-static_cast<double>(B) - Root) / (static_cast<double>(A) * 2.0));
            if (Earliest > Latest)
            {
                const float Swap = Earliest; Earliest = Latest; Latest = Swap;
            }
            if (Earliest >= -0.05000000074505806 && Earliest < 0.0f) Earliest = 0.000001f;
            if (Earliest >= 0.0f && Earliest <= 1.0f)
            {
                if (MaximumFraction <= Earliest) return false;
            }
            else
            {
                if (Earliest > 1.0f || Latest < 0.0f) return false;
                bEndpoint = true;
            }
            if (!bEndpoint)
            {
                const FVector3f Motion = Delta * Earliest;
                const FVector3f Center = Start + Motion;
                const FVector3f CenterOffset = Center - EdgeStart;
                const float Projection = static_cast<float>(ExtendedDot(CenterOffset, Edge) / EdgeSquared);
                if (!(Projection >= 0.0f && Projection <= 1.0f)) bEndpoint = true;
                else
                {
                    const FVector3f AlongEdge = Edge * Projection;
                    Contact = EdgeStart + AlongEdge;
                }
            }
        }
        if (bEndpoint)
        {
            A = DeltaSquared;
            B = static_cast<float>(static_cast<double>(OffsetDelta) * 2.0);
            C = static_cast<float>(static_cast<double>(OffsetSquared) - static_cast<double>(Radius) * Radius);
            const float Discriminant = static_cast<float>(static_cast<double>(B) * B -
                static_cast<double>(A) * 4.0 * C);
            if (Discriminant <= 0.0f) return false;
            const float Root = FMath::Sqrt(Discriminant);
            Earliest = static_cast<float>((static_cast<double>(Root) - B) / (static_cast<double>(A) * 2.0));
            const float Other = static_cast<float>((-static_cast<double>(B) - Root) / (static_cast<double>(A) * 2.0));
            if (Other < Earliest) Earliest = Other;
            if (Earliest < 0.0f || Earliest > 1.0f || MaximumFraction <= Earliest) return false;
            Contact = EdgeStart;
        }
        OutFraction = Earliest;
        if (OutContact) *OutContact = Contact;
        return true;
    }

    ERedFactionNativeGeometrySweepStatus QueryFaceContact(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        const FVector3f& Start, const FVector3f& Delta, const FVector3f& End, float Radius,
        FRedFactionNativeGeometrySphereContact& Result, uint32 Flags,
        IRedFactionNativeGeometryAlphaSampler* Alpha, FRedFactionNativeGeometryFaceCache* Cache,
        uint64 ExpectedRevision, FString& Error)
    {
        using EStatus = ERedFactionNativeGeometrySweepStatus;
        if (!Scene.Faces.IsValidIndex(FaceIndex))
        {if(Cache){Error=TEXT("The native sweep face index is invalid.");return EStatus::Unsupported;}return EStatus::Ready;}
        const auto Face = Scene.Faces[FaceIndex];
        const uint32 PortalWord = static_cast<uint32>(Face.PortalValue) & 0xffffu;
        if (!Face.bActive || (!Cache && Face.Vertices.Num() < 3) ||
            ((Flags & 0x20u) && (Face.Flags & 0x40u)) ||
            ((Flags & 0x40u) && (Face.Flags & 0x80u)) ||
            (!(Flags & 2u) && PortalWord > 0 && PortalWord <= 0x7fffu) ||
            (!(Flags & 0x1000u) && (Face.Flags & 4u)) ||
            (!(Flags & 8u) && (((Face.Flags & 0x2000u) && !(Flags & 0x2000u)) ||
                ((Face.Flags & 1u) && !(Flags & 0x800u))))) return EStatus::Ready;
        if (Flags & 0x400u)
        { Error = TEXT("The native query400 geomod-owner predicate is unavailable."); return EStatus::Unsupported; }
        if(Face.Vertices.Num()<3)
        {Error=TEXT("The admitted native collision face has fewer than three corners.");return EStatus::Unsupported;}
        const bool bSphere = Radius >= 0.00009999999747378752f;
        const FVector3f Expansion(bSphere ? Radius : 0.0f);
        if (!SegmentTouchesBounds(Face.BoundsMin - Expansion, Face.BoundsMax + Expansion, Start, End)) return EStatus::Ready;
        float Fraction = 0.0f;
        FVector3f Contact;
        if (bSphere ? !FrontPlaneContact(Face, Start, Delta, Radius, Fraction, Contact)
                    : !PointPlaneContact(Face, Start, Delta, Fraction, Contact)) return EStatus::Ready;
        if (Result.Fraction < Fraction) return EStatus::Ready;
        TArray<FVector3f, TInlineAllocator<16>> Positions;
        Positions.Reserve(Face.Vertices.Num());
        for (const int32 Index : Face.Vertices)
        {
            if (!Scene.Vertices.IsValidIndex(Index))
            {if(Cache){Error=TEXT("The admitted native collision face has an invalid vertex.");return EStatus::Unsupported;}return EStatus::Ready;}
            Positions.Add(Scene.Vertices[Index]);
        }
        if (RedFactionNativePolygonMath::ContainsProjectedPoint(MakeArrayView(Positions), Face.Normal, Contact))
        {
            if (((Flags & 0x80u) && (Face.Flags & 0x40u)) ||
                ((Flags & 0x100u) && (Face.Flags & 0x80u)))
            {
                if (!Alpha)
                { Error = TEXT("The reached native bitmap-sign/projected-UV/alpha provider is unavailable."); return EStatus::Unsupported; }
                uint8 PixelAlpha = 255;
                const auto Status = Alpha->SampleAlpha(Scene, FaceIndex, Contact, PixelAlpha, Error);
                if (Cache && (Cache->bRetired || Cache->Revision != ExpectedRevision))
                { Error = TEXT("A nested alpha provider replaced the native collision cache request."); return EStatus::OwnerChanged; }
                if (Status != EStatus::Ready) return Status;
                if (PixelAlpha < 0x80u) return EStatus::Ready;
            }
            Result.Fraction = Fraction;
            Result.Position = Contact;
            Result.Normal = Face.Normal; // Native plane normals are not normalized.
            Result.FaceIndex = FaceIndex;
            Result.bEdge = false;
            ++Result.HitCount;
            return EStatus::Ready;
        }
        if (!bSphere) return EStatus::Ready;
        const FVector3f SegmentMin = Start.ComponentMin(End) - FVector3f(Radius);
        const FVector3f SegmentMax = Start.ComponentMax(End) + FVector3f(Radius);
        for (int32 Index = 0; Index < Positions.Num(); ++Index)
        {
            const auto& A = Positions[Index];
            const auto& B = Positions[(Index + 1) % Positions.Num()];
            if (!SegmentTouchesBounds(SegmentMin, SegmentMax, A, B) ||
                !EdgeContact(Start, Delta, Radius, A, B, Result.Fraction, Fraction, &Contact)) continue;
            Result.Fraction = Fraction;
            Result.Position = Contact;
            const FVector3f Motion = Delta * Fraction;
            const FVector3f Center = Start + Motion;
            const FVector3f Normal = Center - Contact;
            const float SquaredLength = static_cast<float>(ExtendedDot(Normal, Normal));
            // 559200: float sqrt/reciprocal/component stores, no safe-normal fallback.
            const float Reciprocal = 1.0f / FMath::Sqrt(SquaredLength);
            Result.Normal = Normal * Reciprocal;
            Result.FaceIndex = FaceIndex;
            Result.bEdge = true;
            ++Result.HitCount;
        }
        return EStatus::Ready;
    }

    void DropFaceContact(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        const FVector3f& Start, const FVector3f& Delta, const FVector3f& End, float Radius,
        FRedFactionNativeGeometrySphereContact& Result)
    {
        FString Ignored;
        QueryFaceContact(Scene, FaceIndex, Start, Delta, End, Radius, Result,
            0x2000u, nullptr, nullptr, 0, Ignored);
    }

    void DropTreeContact(const FRedFactionNativeGeometryScene& Scene, int32 Root,
        const FVector3f& Start, const FVector3f& Delta, const FVector3f& End, float Radius,
        FRedFactionNativeGeometrySphereContact& Result)
    {
        if (!Scene.Nodes.IsValidIndex(Root)) return;
        TArray<int32, TInlineAllocator<64>> Pending;
        Pending.Add(Root);
        while (!Pending.IsEmpty())
        {
            const int32 Index = Pending.Pop(EAllowShrinking::No);
            if (!Scene.Nodes.IsValidIndex(Index)) continue;
            const auto& Node = Scene.Nodes[Index];
            if (!SegmentTouchesBounds(Node.BoundsMin - FVector3f(Radius),
                Node.BoundsMax + FVector3f(Radius), Start, End)) continue;
            for (const int32 FaceIndex : Node.Faces)
                DropFaceContact(Scene, FaceIndex, Start, Delta, End, Radius, Result);
            if (Node.HighChild != INDEX_NONE) Pending.Add(Node.HighChild);
            if (Node.LowChild != INDEX_NONE) Pending.Add(Node.LowChild);
        }
    }

    bool FaceHit(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        const FVector3f& Start, const FVector3f& Delta, const FVector3f& End, float Radius,
        const RedFactionNativeGeometrySpherePrivate::EQuery Query = RedFactionNativeGeometrySpherePrivate::EQuery::AISphere)
    {
        if (!Scene.Faces.IsValidIndex(FaceIndex)) return false;
        const auto& Face = Scene.Faces[FaceIndex];
        const uint32 PortalWord = static_cast<uint32>(Face.PortalValue) & 0xffffu;
        //52F1B0: AI query45 rejects damage face80. Pickup query1 does not
        //set query20/40, so both see-through40 and damage80 can obstruct.
        //Sight publicmask3/internal21 rejects see-through40 instead of damage80.
        //All three reject positive signed16portal,liquid4,invisible2000,bit1.
        const uint32 RejectedFlags =
            (Query == EQuery::AISphere ? 0x80u : Query == EQuery::Sight ? 0x40u : 0u) |
            4u | 0x2000u | 1u;
        if (!Face.bActive || Face.Vertices.Num() < 3 ||
            (Face.Flags & RejectedFlags) != 0 ||
            (PortalWord > 0 && PortalWord <= 0x7fffu)) return false;
        const bool bSphere = Radius >= 0.00009999999747378752f;
        const FVector3f Expansion(bSphere ? Radius : 0.0f);
        if (!SegmentTouchesBounds(Face.BoundsMin - Expansion, Face.BoundsMax + Expansion, Start, End)) return false;
        float Fraction = 0.0f;
        FVector3f Contact;
        if (bSphere ? !FrontPlaneContact(Face, Start, Delta, Radius, Fraction, Contact)
                    : !PointPlaneContact(Face, Start, Delta, Fraction, Contact)) return false;
        if (1.0f < Fraction) return false;
        TArray<FVector3f, TInlineAllocator<16>> Positions;
        Positions.Reserve(Face.Vertices.Num());
        for (const int32 Index : Face.Vertices)
        {
            if (!Scene.Vertices.IsValidIndex(Index)) return false;
            Positions.Add(Scene.Vertices[Index]);
        }
        if (RedFactionNativePolygonMath::ContainsProjectedPoint(MakeArrayView(Positions), Face.Normal, Contact)) return true;
        if (!bSphere) return false;
        const FVector3f SegmentMin = Start.ComponentMin(End) - FVector3f(Radius);
        const FVector3f SegmentMax = Start.ComponentMax(End) + FVector3f(Radius);
        float MaximumFraction = 1.0f;
        bool bHit = false;
        for (int32 Index = 0; Index < Positions.Num(); ++Index)
        {
            const FVector3f& A = Positions[Index];
            const FVector3f& B = Positions[(Index + 1) % Positions.Num()];
            if (SegmentTouchesBounds(SegmentMin, SegmentMax, A, B) &&
                EdgeContact(Start, Delta, Radius, A, B, MaximumFraction, Fraction))
            {
                MaximumFraction = Fraction;
                bHit = true;
            }
        }
        return bHit;
    }

    bool TreeHit(const FRedFactionNativeGeometryScene& Scene, int32 Root,
        const FVector3f& Start, const FVector3f& Delta, const FVector3f& End, float Radius,
        const RedFactionNativeGeometrySpherePrivate::EQuery Query = RedFactionNativeGeometrySpherePrivate::EQuery::AISphere)
    {
        if (!Scene.Nodes.IsValidIndex(Root)) return false;
        TArray<int32, TInlineAllocator<64>> Pending;
        Pending.Add(Root);
        while (!Pending.IsEmpty())
        {
            const int32 Index = Pending.Pop(EAllowShrinking::No);
            if (!Scene.Nodes.IsValidIndex(Index)) continue;
            const auto& Node = Scene.Nodes[Index];
            if (!SegmentTouchesBounds(Node.BoundsMin - FVector3f(Radius),
                Node.BoundsMax + FVector3f(Radius), Start, End)) continue;
            for (const int32 FaceIndex : Node.Faces)
                if (FaceHit(Scene, FaceIndex, Start, Delta, End, Radius, Query)) return true;
            // 52EF90 pushes high then low; the LIFO visits low first.
            if (Node.HighChild != INDEX_NONE) Pending.Add(Node.HighChild);
            if (Node.LowChild != INDEX_NONE) Pending.Add(Node.LowChild);
        }
        return false;
    }
}
}

static bool IsRedFactionNativeGeometrySphereClearInternal(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End, const float Radius, const RedFactionNativeGeometrySpherePrivate::EQuery Query)
{
    const FVector3f Delta = End - Start;
    const float LengthSquared = static_cast<float>(RedFactionNativeGeometrySpherePrivate::ExtendedDot(Delta, Delta));
    if (LengthSquared == 0.0f) return true;
    const FVector3f QueryEnd = Start + Delta;
    if (Scene.Rooms.IsEmpty())
    {
        for (const int32 FaceIndex : Scene.GlobalFaces)
            if (RedFactionNativeGeometrySpherePrivate::FaceHit(Scene, FaceIndex, Start, Delta, QueryEnd, Radius, Query)) return false;
        return true;
    }
    const FVector3f SegmentMin = Start.ComponentMin(QueryEnd) - FVector3f(Radius);
    const FVector3f SegmentMax = Start.ComponentMax(QueryEnd) + FVector3f(Radius);
    for (const auto& Room : Scene.Rooms)
    {
        // 52F8D0 visits ordinary rooms first; detail rooms are reached only
        // through ordered references. Sky primaries do not admit references.
        if (Room.bDetail || Room.bSky || !RedFactionNativeGeometrySpherePrivate::BoundsOverlap(
            SegmentMin, SegmentMax, Room.BoundsMin, Room.BoundsMax)) continue;
        if (RedFactionNativeGeometrySpherePrivate::TreeHit(Scene, Room.TreeRoot, Start, Delta, QueryEnd, Radius, Query)) return false;
        for (const int32 Reference : Room.References)
        {
            if (!Scene.Rooms.IsValidIndex(Reference)) continue;
            const auto& Related = Scene.Rooms[Reference];
            if (RedFactionNativeGeometrySpherePrivate::BoundsOverlap(SegmentMin, SegmentMax,
                    Related.BoundsMin, Related.BoundsMax) &&
                RedFactionNativeGeometrySpherePrivate::TreeHit(Scene, Related.TreeRoot, Start, Delta, QueryEnd, Radius, Query)) return false;
        }
    }
    return true;
}


bool IsRedFactionNativeGeometryAISphereClear(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End, const float Radius)
{
    return IsRedFactionNativeGeometrySphereClearInternal(Scene, Start, End, Radius, RedFactionNativeGeometrySpherePrivate::EQuery::AISphere);
}

bool IsRedFactionNativeGeometryPickupSegmentObstructed(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End)
{
    return !IsRedFactionNativeGeometrySphereClearInternal(Scene, Start, End, 0.0f, RedFactionNativeGeometrySpherePrivate::EQuery::Pickup);
}

bool QueryRedFactionMode12Cover(const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene,
    const FVector3f& Start, const FVector3f& End, bool& Blocked, FString& Error, uint32 Mask)
{
    // 405E00 -> 4D0220(17,NULL) -> 4D0590. Both inputs are already solid-local.
    // Trace preserves the alpha requirement on face80, including unavailability.
    FRedFactionNativeGeometrySphereQuery Query;
    Query.Start = Start;
    Query.Delta = End - Start;
    // Both 4025D0 masks add internal 400, an additional rejection
    // predicate. Without the face owner only a miss of this superset is conclusive.
    if (Mask != 17 && Mask != 0x21 && Mask != 0x27) return false;
    Query.Flags = (Mask == 17 ? 0x101u : Mask == 0x27 ? 0x61u : 1u) | 4u;
    FRedFactionNativeGeometryFaceCache Cache;
    FRedFactionNativeGeometrySphereContact Hit;
    if (TraceRedFactionNativeGeometrySphere(Scene, Query, true, Cache, Hit, Error) !=
        ERedFactionNativeGeometrySweepStatus::Ready) return false;
    if (Mask != 17 && Hit.HitCount > 0)
    { Error = TEXT("Probe hit requires the native GeoMod face owner type and byte 152."); return false; }
    Blocked = Hit.HitCount > 0;
    return true;
}

bool IsRedFactionNativeGeometrySightSegmentObstructed(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End)
{
    //402160 ->4D0220(publicmask3,NULL): current solids, never entity/model LOS.
    return !IsRedFactionNativeGeometrySphereClearInternal(Scene, Start, End, 0.0f,
        RedFactionNativeGeometrySpherePrivate::EQuery::Sight);
}

bool DoesRedFactionNativeGeometrySegmentTouchBounds(const FVector3f& Minimum,
    const FVector3f& Maximum, const FVector3f& Start, const FVector3f& End)
{
    return RedFactionNativeGeometrySpherePrivate::SegmentTouchesBounds(Minimum, Maximum, Start, End);
}

void TraceRedFactionNativeGeometryWeaponDropSphere(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End, const float Radius, FRedFactionNativeGeometrySphereContact& OutContact)
{
    OutContact = FRedFactionNativeGeometrySphereContact();
    const FVector3f Delta = End - Start;
    if (static_cast<float>(RedFactionNativeGeometrySpherePrivate::ExtendedDot(Delta, Delta)) == 0.0f) return;
    const FVector3f QueryEnd = Start + Delta;
    if (Scene.Rooms.IsEmpty())
    {
        for (const int32 FaceIndex : Scene.GlobalFaces)
            RedFactionNativeGeometrySpherePrivate::DropFaceContact(Scene, FaceIndex, Start, Delta, QueryEnd, Radius, OutContact);
        return;
    }
    const FVector3f SegmentMin = Start.ComponentMin(QueryEnd) - FVector3f(Radius);
    const FVector3f SegmentMax = Start.ComponentMax(QueryEnd) + FVector3f(Radius);
    for (const auto& Room : Scene.Rooms)
    {
        if (Room.bDetail || Room.bSky || !RedFactionNativeGeometrySpherePrivate::BoundsOverlap(
            SegmentMin, SegmentMax, Room.BoundsMin, Room.BoundsMax)) continue;
        RedFactionNativeGeometrySpherePrivate::DropTreeContact(Scene, Room.TreeRoot, Start, Delta, QueryEnd, Radius, OutContact);
        for (const int32 Reference : Room.References)
        {
            if (!Scene.Rooms.IsValidIndex(Reference)) continue;
            const auto& Related = Scene.Rooms[Reference];
            if (RedFactionNativeGeometrySpherePrivate::BoundsOverlap(SegmentMin, SegmentMax, Related.BoundsMin, Related.BoundsMax))
                RedFactionNativeGeometrySpherePrivate::DropTreeContact(Scene, Related.TreeRoot, Start, Delta, QueryEnd, Radius, OutContact);
        }
    }
}

namespace
{
namespace RedFactionNativeGeometrySpherePrivate
{
    using ESweep = ERedFactionNativeGeometrySweepStatus;
    bool StrictOverlap(const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
    { return A.X<D.X && B.X>C.X && A.Y<D.Y && B.Y>C.Y && A.Z<D.Z && B.Z>C.Z; }
    bool BumpCache(FRedFactionNativeGeometryFaceCache& Cache)
    {
        if (Cache.bRetired || Cache.Revision==MAX_uint64) { Cache.bRetired=true; return false; }
        ++Cache.Revision; return true;
    }
    ESweep SweepTree(const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene, int32 Root,
        const FRedFactionNativeGeometrySphereQuery& Q, const FVector3f& End,
        FRedFactionNativeGeometrySphereContact& Hit, FRedFactionNativeGeometryFaceCache& Cache,
        uint64 Revision, IRedFactionNativeGeometryAlphaSampler* Alpha, FString& Error)
    {
        if (Root==INDEX_NONE) return ESweep::Ready;
        TArray<int32,TInlineAllocator<64>> Stack; Stack.Add(Root);
        while(!Stack.IsEmpty())
        {
            const int32 Index=Stack.Pop(EAllowShrinking::No);
            if(!Scene->Nodes.IsValidIndex(Index))
            { Error=TEXT("The native collision tree contains an invalid node."); return ESweep::Unsupported; }
            const auto Node=Scene->Nodes[Index];
            if(!SegmentTouchesBounds(Node.BoundsMin-FVector3f(Q.Radius),Node.BoundsMax+FVector3f(Q.Radius),Q.Start,End))continue;
            for(const int32 Face:Node.Faces)
            {
                const int32 Before=Hit.HitCount;
                const auto Status=QueryFaceContact(*Scene,Face,Q.Start,Q.Delta,End,Q.Radius,Hit,Q.Flags,Alpha,&Cache,Revision,Error);
                if(Status!=ESweep::Ready)return Status;
                if(Hit.HitCount!=Before)Hit.FaceScene=Scene;
                if((Q.Flags&1u)&&Hit.HitCount>0)return ESweep::Ready;
            }
            if(Node.HighChild!=INDEX_NONE)Stack.Add(Node.HighChild);
            if(Node.LowChild!=INDEX_NONE)Stack.Add(Node.LowChild);
            if(Stack.Num()>1024)
            { Error=TEXT("The native collision tree stack exceeds its1024-node storage domain."); return ESweep::Unsupported; }
        }
        return ESweep::Ready;
    }
    void CacheFace(const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene, int32 Face,
        const FVector3f& Minimum,const FVector3f& Maximum,FRedFactionNativeGeometryFaceCache& Cache)
    {
        if(!Scene->Faces.IsValidIndex(Face))return;
        const auto& F=Scene->Faces[Face];
        if(StrictOverlap(F.BoundsMin,F.BoundsMax,Minimum,Maximum)&&Cache.Faces.Num()<1024)
        {
            FRedFactionNativeGeometryCachedFace Entry;Entry.Scene=Scene;Entry.FaceIndex=Face;Cache.Faces.Add(MoveTemp(Entry));
            if(Cache.Faces.Num()==1024)Cache.bBypass=true;
        }
    }
    ESweep CacheTree(const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene,int32 Root,
        const FVector3f& Minimum,const FVector3f& Maximum,FRedFactionNativeGeometryFaceCache& Cache,FString& Error)
    {
        if(Root==INDEX_NONE)return ESweep::Ready;
        TArray<int32,TInlineAllocator<64>> Stack;Stack.Add(Root);
        while(!Stack.IsEmpty())
        {
            const int32 Index=Stack.Pop(EAllowShrinking::No);
            if(!Scene->Nodes.IsValidIndex(Index))
            {Error=TEXT("The native cache tree contains an invalid node.");return ESweep::Unsupported;}
            const auto Node=Scene->Nodes[Index];
            //530320 deliberately does not prune the popped/root node.
            for(const int32 Face:Node.Faces)
            {if(!Scene->Faces.IsValidIndex(Face)){Error=TEXT("The native cache face index is invalid.");return ESweep::Unsupported;}CacheFace(Scene,Face,Minimum,Maximum,Cache);if(Cache.bBypass)return ESweep::Ready;}
            for(const int32 Child:{Node.HighChild,Node.LowChild})
            {
                if(Child==INDEX_NONE)continue;
                if(!Scene->Nodes.IsValidIndex(Child))
                {Error=TEXT("The native cache tree contains an invalid child.");return ESweep::Unsupported;}
                const auto& C=Scene->Nodes[Child];
                if(StrictOverlap(C.BoundsMin,C.BoundsMax,Minimum,Maximum))Stack.Add(Child);
            }
            if(Stack.Num()>1024)
            {Error=TEXT("The native cache tree stack exceeds its1024-node storage domain.");return ESweep::Unsupported;}
        }
        return ESweep::Ready;
    }
}
}

void ClearRedFactionNativeGeometryFaceCache(FRedFactionNativeGeometryFaceCache& Cache)
{
    if(!RedFactionNativeGeometrySpherePrivate::BumpCache(Cache))return;
    Cache.Faces.Reset();Cache.bBypass=false;
}
ERedFactionNativeGeometrySweepStatus BuildRedFactionNativeGeometryFaceCache(
    const TSharedPtr<const FRedFactionNativeGeometryScene>& InputScene,
    const FVector3f& Minimum,const FVector3f& Maximum,FRedFactionNativeGeometryFaceCache& Cache,FString& Error)
{
    using namespace RedFactionNativeGeometrySpherePrivate;
    const auto Scene=InputScene;
    if(!Scene){Error=TEXT("The immutable native collision scene is unavailable.");return ESweep::Unavailable;}
    if(!BumpCache(Cache)){Error=TEXT("The native collision cache request was retired.");return ESweep::OwnerChanged;}
    Cache.Faces.Reset();Cache.bBypass=false;
    if(Scene->Rooms.IsEmpty())
    {for(const int32 Face:Scene->GlobalFaces){if(!Scene->Faces.IsValidIndex(Face)){Error=TEXT("The native cache face index is invalid.");return ESweep::Unsupported;}CacheFace(Scene,Face,Minimum,Maximum,Cache);if(Cache.bBypass)break;}Error.Reset();return ESweep::Ready;}
    for(const auto& Room:Scene->Rooms)
    {
        if(Room.bDetail||Room.bSky||!StrictOverlap(Room.BoundsMin,Room.BoundsMax,Minimum,Maximum))continue;
        auto Status=CacheTree(Scene,Room.TreeRoot,Minimum,Maximum,Cache,Error);if(Status!=ESweep::Ready)return Status;
        if(Cache.bBypass){Error.Reset();return ESweep::Ready;}
        for(const int32 Reference:Room.References)
        {
            if(!Scene->Rooms.IsValidIndex(Reference)){Error=TEXT("The native cache room reference is invalid.");return ESweep::Unsupported;}
            const auto& Related=Scene->Rooms[Reference];
            if(!StrictOverlap(Related.BoundsMin,Related.BoundsMax,Minimum,Maximum))continue;
            Status=CacheTree(Scene,Related.TreeRoot,Minimum,Maximum,Cache,Error);if(Status!=ESweep::Ready)return Status;
            if(Cache.bBypass)break; //Only the child loop terminates here.
        }
    }
    Error.Reset();return ESweep::Ready;
}
ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometrySphere(
    const TSharedPtr<const FRedFactionNativeGeometryScene>& InputScene,
    const FRedFactionNativeGeometrySphereQuery& InputQuery,bool bInitializeMaximum,
    FRedFactionNativeGeometryFaceCache& Cache,FRedFactionNativeGeometrySphereContact& Hit,FString& Error,
    IRedFactionNativeGeometryAlphaSampler* Alpha)
{
    using namespace RedFactionNativeGeometrySpherePrivate;
    const auto Scene=InputScene;const auto Q=InputQuery;
    if(!Scene){Error=TEXT("The immutable native collision scene is unavailable.");return ESweep::Unavailable;}
    if(!BumpCache(Cache)){Error=TEXT("The native collision cache request was retired.");return ESweep::OwnerChanged;}
    const uint64 Revision=Cache.Revision;++Cache.QuerySerial;
    Hit.HitCount=0;Hit.bEdge=false;Hit.FaceIndex=INDEX_NONE;Hit.FaceScene.Reset();if(bInitializeMaximum)Hit.Fraction=1.0f;
    if(static_cast<float>(ExtendedDot(Q.Delta,Q.Delta))==0.0f){Error.Reset();return ESweep::Ready;}
    if(!(Q.Flags&4u)){Error=TEXT("The generic native query requires an explicit solid-local bit4 frame.");return ESweep::Unsupported;}
    const auto End=Q.Start+Q.Delta;
    const auto Test=[&](const TSharedPtr<const FRedFactionNativeGeometryScene>& FaceScene,int32 Face)
    {
        if(!FaceScene){Error=TEXT("A retained native cached face lost its scene.");return ESweep::Unavailable;}
        const int32 Before=Hit.HitCount;
        const auto Status=QueryFaceContact(*FaceScene,Face,Q.Start,Q.Delta,End,Q.Radius,Hit,Q.Flags,Alpha,&Cache,Revision,Error);
        if(Status==ESweep::Ready&&Hit.HitCount!=Before)Hit.FaceScene=FaceScene;
        return Status;
    };
    if(!Cache.bBypass&&!Cache.Faces.IsEmpty())
    {
        const auto Faces=Cache.Faces; //No borrowed cache row across Alpha callbacks.
        for(const auto& Face:Faces)
        {const auto Status=Test(Face.Scene,Face.FaceIndex);if(Status!=ESweep::Ready)return Status;if((Q.Flags&1u)&&Hit.HitCount>0){Error.Reset();return ESweep::Ready;}}
        if(Q.Flags&0x1000u)
            for(const auto& Room:Scene->Rooms)
                if(Room.bLiquid&&SegmentTouchesBounds(Room.BoundsMin,Room.BoundsMax,Q.Start,End))
                    for(const int32 Face:Room.Faces)
                        if(Scene->Faces.IsValidIndex(Face)&&(Scene->Faces[Face].Flags&4u))
                        {const auto Status=Test(Scene,Face);if(Status!=ESweep::Ready)return Status;if((Q.Flags&1u)&&Hit.HitCount>0){Error.Reset();return ESweep::Ready;}}
        Error.Reset();return ESweep::Ready;
    }
    if(Scene->Rooms.IsEmpty())
    {
        //The native flat solid list does not early-return on first-hit bit1.
        for(const int32 Face:Scene->GlobalFaces){const auto Status=Test(Scene,Face);if(Status!=ESweep::Ready)return Status;}
        Error.Reset();return ESweep::Ready;
    }
    const auto Minimum=Q.Start.ComponentMin(End)-FVector3f(Q.Radius);
    const auto Maximum=Q.Start.ComponentMax(End)+FVector3f(Q.Radius);
    for(const auto& Room:Scene->Rooms)
    {
        if(Room.bDetail)continue;
        const bool Overlap=BoundsOverlap(Minimum,Maximum,Room.BoundsMin,Room.BoundsMax);
        if(((Q.Flags&8u)||!Room.bSky)&&Overlap)
        {
            auto Status=SweepTree(Scene,Room.TreeRoot,Q,End,Hit,Cache,Revision,Alpha,Error);if(Status!=ESweep::Ready)return Status;
            if((Q.Flags&1u)&&Hit.HitCount>0){Error.Reset();return ESweep::Ready;}
            for(const int32 Reference:Room.References)
            {
                if(!Scene->Rooms.IsValidIndex(Reference)){Error=TEXT("The native sweep room reference is invalid.");return ESweep::Unsupported;}
                const auto& Related=Scene->Rooms[Reference];if(!BoundsOverlap(Minimum,Maximum,Related.BoundsMin,Related.BoundsMax))continue;
                Status=SweepTree(Scene,Related.TreeRoot,Q,End,Hit,Cache,Revision,Alpha,Error);if(Status!=ESweep::Ready)return Status;
                if((Q.Flags&1u)&&Hit.HitCount>0){Error.Reset();return ESweep::Ready;}
            }
        }
        if((Q.Flags&0x1000u)&&Room.bLiquid&&Overlap)
            for(const int32 Face:Room.Faces)
                if(Scene->Faces.IsValidIndex(Face)&&(Scene->Faces[Face].Flags&4u))
                {const auto Status=Test(Scene,Face);if(Status!=ESweep::Ready)return Status;if((Q.Flags&1u)&&Hit.HitCount>0){Error.Reset();return ESweep::Ready;}}
    }
    Error.Reset();return ESweep::Ready;
}
