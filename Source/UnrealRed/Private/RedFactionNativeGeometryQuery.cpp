#include "RedFactionNativeGeometryScene.h"

#include "RedFactionNativePolygonMath.h"

namespace
{
namespace RedFactionNativeGeometryQueryPrivate
{
    constexpr float GeometryEpsilon = 0.0001f;

    bool FiniteVector(const FVector3f& Value)
    {
        return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
    }

    double ExtendedDot(const FVector3f& A, const FVector3f& B)
    {
        return static_cast<double>(A.X) * B.X + static_cast<double>(A.Y) * B.Y +
            static_cast<double>(A.Z) * B.Z;
    }

    float PlaneDistance(const FRedFactionNativeGeometryFace& Face, const FVector3f& Point)
    {
        // 41CB40 adds d before its sole float store, preserving cancellation.
        return static_cast<float>(ExtendedDot(Face.Normal, Point) + Face.Distance);
    }

    bool BoundsOverlap(const FVector3f& AMin, const FVector3f& AMax,
        const FVector3f& BMin, const FVector3f& BMax)
    {
        return AMin.X <= BMax.X && AMax.X >= BMin.X &&
            AMin.Y <= BMax.Y && AMax.Y >= BMin.Y &&
            AMin.Z <= BMax.Z && AMax.Z >= BMin.Z;
    }

    bool ContainsBounds(const FRedFactionNativeGeometryFace& Face,
        const FVector3f& Minimum, const FVector3f& Maximum)
    {
        return Face.BoundsMin.X >= Minimum.X && Face.BoundsMin.Y >= Minimum.Y &&
            Face.BoundsMin.Z >= Minimum.Z && Face.BoundsMax.X <= Maximum.X &&
            Face.BoundsMax.Y <= Maximum.Y && Face.BoundsMax.Z <= Maximum.Z;
    }

    bool SegmentTouchesBounds(const FVector3f& Minimum, const FVector3f& Maximum,
        const FVector3f& Start, const FVector3f& End)
    {
        const auto Outcode = [&](const FVector3f& Point)
        {
            return (Point.X > Maximum.X ? 1 : Point.X < Minimum.X ? 2 : 0) |
                (Point.Y > Maximum.Y ? 4 : Point.Y < Minimum.Y ? 8 : 0) |
                (Point.Z > Maximum.Z ? 32 : Point.Z < Minimum.Z ? 16 : 0);
        };
        const int32 A = Outcode(Start), B = Outcode(End);
        if (A == 0 || B == 0) return true;
        if ((A & B) != 0) return false;
        // 56C450 tests start-point boundary planes in X/Y/Z order.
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

    bool GatherFacePositions(const FRedFactionNativeGeometryScene& Scene,
        const FRedFactionNativeGeometryFace& Face,
        TArray<FVector3f, TInlineAllocator<16>>& Out)
    {
        Out.Reset();
        if (!Face.bActive || Face.Vertices.Num() < 3) return false;
        Out.Reserve(Face.Vertices.Num());
        for (const int32 VertexIndex : Face.Vertices)
        {
            if (!Scene.Vertices.IsValidIndex(VertexIndex)) return false;
            Out.Add(Scene.Vertices[VertexIndex]);
        }
        return true;
    }

    bool ContainsFacePoint(const FRedFactionNativeGeometryScene& Scene,
        const FRedFactionNativeGeometryFace& Face, const FVector3f& Point)
    {
        TArray<FVector3f, TInlineAllocator<16>> Positions;
        return GatherFacePositions(Scene, Face, Positions) &&
            RedFactionNativePolygonMath::ContainsProjectedPoint(MakeArrayView(Positions), Face.Normal, Point);
    }

    FVector3f SegmentPoint(const FVector3f& Start, const FVector3f& Delta, float Fraction)
    {
        // Native vector multiply writes floats before the separate vector add.
        const FVector3f Offset = Delta * Fraction;
        return Start + Offset;
    }

    void FinalizeNodeBounds(FRedFactionNativeGeometryScene& Scene, int32 NodeIndex)
    {
        auto& Node = Scene.Nodes[NodeIndex];
        bool bFirst = true;
        for (const int32 FaceIndex : Node.Faces)
        {
            if (!Scene.Faces.IsValidIndex(FaceIndex) || !Scene.Faces[FaceIndex].bActive) continue;
            const auto& Face = Scene.Faces[FaceIndex];
            if (bFirst)
            {
                Node.BoundsMin = Face.BoundsMin;
                Node.BoundsMax = Face.BoundsMax;
                bFirst = false;
            }
            else
            {
                Node.BoundsMin = Node.BoundsMin.ComponentMin(Face.BoundsMin);
                Node.BoundsMax = Node.BoundsMax.ComponentMax(Face.BoundsMax);
            }
        }
        if (bFirst)
        {
            Node.BoundsMin = FVector3f(0.0f);
            Node.BoundsMax = FVector3f(0.0f);
        }
    }

    void PartitionTree(FRedFactionNativeGeometryScene& Scene, int32 Root)
    {
        TArray<int32, TInlineAllocator<64>> Pending;
        Pending.Add(Root);
        while (!Pending.IsEmpty())
        {
            const int32 NodeIndex = Pending.Pop(EAllowShrinking::No);
            const FVector3f Minimum = Scene.Nodes[NodeIndex].BoundsMin;
            const FVector3f Maximum = Scene.Nodes[NodeIndex].BoundsMax;
            int32 Axis = 0;
            float Longest = Maximum.X - Minimum.X;
            if (Longest < static_cast<double>(Maximum.Y) - Minimum.Y)
            {
                Longest = Maximum.Y - Minimum.Y;
                Axis = 1;
            }
            if (Longest < static_cast<double>(Maximum.Z) - Minimum.Z) Axis = 2;
            const float Midpoint = static_cast<float>((static_cast<double>(Maximum[Axis]) + Minimum[Axis]) / 2.0);
            FVector3f HighMin = Minimum, LowMax = Maximum;
            HighMin[Axis] = Midpoint;
            LowMax[Axis] = Midpoint;
            TArray<int32> HighFaces, LowFaces, ParentFaces;
            for (const int32 FaceIndex : Scene.Nodes[NodeIndex].Faces)
            {
                const auto& Face = Scene.Faces[FaceIndex];
                // 557050 assigns inclusive split ties to the high half first.
                if (ContainsBounds(Face, HighMin, Maximum)) HighFaces.Add(FaceIndex);
                else if (ContainsBounds(Face, Minimum, LowMax)) LowFaces.Add(FaceIndex);
                else ParentFaces.Add(FaceIndex);
            }
            if (HighFaces.IsEmpty() || LowFaces.IsEmpty()) continue;
            const int32 High = Scene.Nodes.AddDefaulted();
            const int32 Low = Scene.Nodes.AddDefaulted();
            Scene.Nodes[NodeIndex].HighChild = High;
            Scene.Nodes[NodeIndex].LowChild = Low;
            Scene.Nodes[NodeIndex].Faces = MoveTemp(ParentFaces);
            Scene.Nodes[High].Faces = MoveTemp(HighFaces);
            Scene.Nodes[Low].Faces = MoveTemp(LowFaces);
            for (const int32 FaceIndex : Scene.Nodes[High].Faces) Scene.Faces[FaceIndex].SpatialNodeIndex = High;
            for (const int32 FaceIndex : Scene.Nodes[Low].Faces) Scene.Faces[FaceIndex].SpatialNodeIndex = Low;
            FinalizeNodeBounds(Scene, High);
            FinalizeNodeBounds(Scene, Low);
            // Construction recurses high first; query stacks intentionally visit low first.
            Pending.Add(Low);
            Pending.Add(High);
        }
    }

    bool ParticleFaceHit(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        const FVector3f& Start, const FVector3f& Delta,
        const FVector3f& SegmentMin, const FVector3f& SegmentMax,
        FRedFactionNativeGeometryTrace& Out)
    {
        if (!Scene.Faces.IsValidIndex(FaceIndex)) return false;
        const auto& Face = Scene.Faces[FaceIndex];
        if (!Face.bActive || !BoundsOverlap(Face.BoundsMin, Face.BoundsMax, SegmentMin, SegmentMax)) return false;
        const float Distance = PlaneDistance(Face, Start);
        if (Distance < 0.0f) return false;
        const float NegativeDot = static_cast<float>(-ExtendedDot(Delta, Face.Normal));
        if (Distance > NegativeDot) return false;
        const float Fraction = Distance / NegativeDot;
        // This strict comparison also rejects the native coplanar 0/0 NaN.
        if (!(Fraction < 1.0f)) return false;
        if (!ContainsFacePoint(Scene, Face, SegmentPoint(Start, Delta, Fraction))) return false;
        Out.Fraction = Fraction;
        Out.Normal = Face.Normal;
        Out.FaceIndex = FaceIndex;
        Out.bLiquid = false;
        return true;
    }

    bool ParticleTreeHit(const FRedFactionNativeGeometryScene& Scene, int32 Root,
        const FVector3f& Start, const FVector3f& Delta,
        const FVector3f& SegmentMin, const FVector3f& SegmentMax,
        FRedFactionNativeGeometryTrace& Out)
    {
        if (!Scene.Nodes.IsValidIndex(Root)) return false;
        TArray<int32, TInlineAllocator<64>> Pending;
        Pending.Add(Root);
        while (!Pending.IsEmpty())
        {
            const int32 Index = Pending.Pop(EAllowShrinking::No);
            if (!Scene.Nodes.IsValidIndex(Index)) continue;
            const auto& Node = Scene.Nodes[Index];
            if (!BoundsOverlap(Node.BoundsMin, Node.BoundsMax, SegmentMin, SegmentMax)) continue;
            for (const int32 FaceIndex : Node.Faces)
                if (ParticleFaceHit(Scene, FaceIndex, Start, Delta, SegmentMin, SegmentMax, Out)) return true;
            if (Node.HighChild != INDEX_NONE) Pending.Add(Node.HighChild);
            if (Node.LowChild != INDEX_NONE) Pending.Add(Node.LowChild);
        }
        return false;
    }

    bool CrossPortal(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex, int32& RoomIndex)
    {
        const uint32 LowWord = static_cast<uint32>(Scene.Faces[FaceIndex].PortalValue) & 0xffffu;
        const int32 Signed = LowWord <= 0x7fffu ? static_cast<int32>(LowWord) : static_cast<int32>(LowWord) - 0x10000;
        if (Signed < 2 || !Scene.Portals.IsValidIndex(Signed - 2)) return false;
        const auto& Portal = Scene.Portals[Signed - 2];
        if (RoomIndex == Portal.RoomA && Scene.Rooms.IsValidIndex(Portal.RoomB)) RoomIndex = Portal.RoomB;
        else if (RoomIndex == Portal.RoomB && Scene.Rooms.IsValidIndex(Portal.RoomA)) RoomIndex = Portal.RoomA;
        else return false;
        return true;
    }

    struct FPointQuery
    {
        FVector3f Start = FVector3f(0.0f);
        FVector3f Direction = FVector3f(0.0f);
        FVector3f End = FVector3f(0.0f);
        float Nearest = 0.0f;
        int32 FaceIndex = INDEX_NONE;
        bool bFront = false;
        bool bStrictDomain = false, bUnsupported = false;
    };

    bool AccumulatePointFace(const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        FPointQuery& Query)
    {
        if (!Scene.Faces.IsValidIndex(FaceIndex)) { Query.bUnsupported = Query.bStrictDomain; return false; }
        const auto& Face = Scene.Faces[FaceIndex];
        if (!Face.bActive || (Face.Flags & 0x0cu) != 0 ||
            !SegmentTouchesBounds(Face.BoundsMin, Face.BoundsMax, Query.Start, Query.End)) return false;
        const float Denominator = static_cast<float>(ExtendedDot(Face.Normal, Query.Direction));
        if (Query.bStrictDomain && !FMath::IsFinite(Denominator)) { Query.bUnsupported = true; return false; }
        if (Denominator == 0.0f) return false;
        const float Distance = PlaneDistance(Face, Query.Start);
        const float T = -Distance / Denominator;
        if (Query.bStrictDomain && (!FMath::IsFinite(Distance) || !FMath::IsFinite(T)))
        { Query.bUnsupported = true; return false; }
        if (T <= -GeometryEpsilon) return false;
        const float Absolute = FMath::Abs(T);
        const bool bFront = Distance >= -GeometryEpsilon;
        if (Query.FaceIndex != INDEX_NONE)
        {
            if (Absolute > static_cast<double>(Query.Nearest) + GeometryEpsilon) return false;
            if (Absolute >= static_cast<double>(Query.Nearest) - GeometryEpsilon)
            {
                if (Query.bFront && !bFront) return false;
                if (Query.bFront == bFront && !(Absolute < Query.Nearest)) return false;
            }
        }
        const FVector3f Point = SegmentPoint(Query.Start, Query.Direction, T);
        if (Query.bStrictDomain && !FiniteVector(Point)) { Query.bUnsupported = true; return false; }
        TArray<FVector3f, TInlineAllocator<16>> Positions;
        if (!GatherFacePositions(Scene, Face, Positions) ||
            !RedFactionNativePolygonMath::ContainsProjectedPoint(MakeArrayView(Positions), Face.Normal, Point)) return false;
        if (T > GeometryEpsilon &&
            RedFactionNativePolygonMath::IsPointNearBoundary(MakeArrayView(Positions), Point)) return true;
        Query.Nearest = Absolute;
        Query.FaceIndex = FaceIndex;
        Query.bFront = bFront;
        Query.End = Point;
        return false;
    }
}
}

bool FinalizeRedFactionNativeGeometryFace(FRedFactionNativeGeometryScene& Scene, int32 FaceIndex)
{
    if (!Scene.Faces.IsValidIndex(FaceIndex)) return false;
    auto& Face = Scene.Faces[FaceIndex];
    if (Face.Vertices.Num() < 3 || !RedFactionNativeGeometryQueryPrivate::FiniteVector(Face.Normal) || !FMath::IsFinite(Face.Distance)) return false;
    for (const int32 VertexIndex : Face.Vertices)
        if (!Scene.Vertices.IsValidIndex(VertexIndex) || !RedFactionNativeGeometryQueryPrivate::FiniteVector(Scene.Vertices[VertexIndex])) return false;
    const FVector3f First = Scene.Vertices[Face.Vertices[0]];
    Face.BoundsMin = First;
    Face.BoundsMax = First;
    for (const int32 VertexIndex : Face.Vertices)
    {
        Face.BoundsMin = Face.BoundsMin.ComponentMin(Scene.Vertices[VertexIndex]);
        Face.BoundsMax = Face.BoundsMax.ComponentMax(Scene.Vertices[VertexIndex]);
    }
    Face.BoundsMin -= FVector3f(RedFactionNativeGeometryQueryPrivate::GeometryEpsilon);
    Face.BoundsMax += FVector3f(RedFactionNativeGeometryQueryPrivate::GeometryEpsilon);
    FVector3f Area(0.0f);
    for (int32 Index = 1; Index + 1 < Face.Vertices.Num(); ++Index)
    {
        const FVector3f A = Scene.Vertices[Face.Vertices[Index]] - First;
        const FVector3f B = Scene.Vertices[Face.Vertices[Index + 1]] - First;
        Area += FVector3f(
            static_cast<float>(static_cast<double>(A.Y) * B.Z - static_cast<double>(A.Z) * B.Y),
            static_cast<float>(static_cast<double>(A.Z) * B.X - static_cast<double>(A.X) * B.Z),
            static_cast<float>(static_cast<double>(A.X) * B.Y - static_cast<double>(A.Y) * B.X));
    }
    const float SignedArea = static_cast<float>(RedFactionNativeGeometryQueryPrivate::ExtendedDot(Area, Face.Normal));
    return FMath::IsFinite(SignedArea) && SignedArea != 0.0f;
}

void RemoveRedFactionNativeGeometryFace(FRedFactionNativeGeometryScene& Scene, int32 FaceIndex)
{
    if (!Scene.Faces.IsValidIndex(FaceIndex)) return;
    auto& Face = Scene.Faces[FaceIndex];
    Scene.GlobalFaces.Remove(FaceIndex);
    if (Scene.Rooms.IsValidIndex(Face.RoomIndex)) Scene.Rooms[Face.RoomIndex].Faces.Remove(FaceIndex);
    if (Scene.Nodes.IsValidIndex(Face.SpatialNodeIndex)) Scene.Nodes[Face.SpatialNodeIndex].Faces.Remove(FaceIndex);
    Face.RoomIndex = INDEX_NONE;
    Face.SpatialNodeIndex = INDEX_NONE;
    Face.bActive = false;
}

void AttachRedFactionNativeGeometryFace(FRedFactionNativeGeometryScene& Scene, int32 FaceIndex, int32 RoomIndex)
{
    if (!Scene.Faces.IsValidIndex(FaceIndex) || !Scene.Rooms.IsValidIndex(RoomIndex)) return;
    auto& Face = Scene.Faces[FaceIndex];
    if (!Face.bActive) return;
    if (Scene.Rooms.IsValidIndex(Face.RoomIndex)) Scene.Rooms[Face.RoomIndex].Faces.Remove(FaceIndex);
    Face.RoomIndex = RoomIndex;
    auto& Room = Scene.Rooms[RoomIndex];
    Room.Faces.Add(FaceIndex);
    // 515E70 appends and expands even when the old room equals the new room.
    Room.BoundsMin = Face.BoundsMin.ComponentMin(Room.BoundsMin);
    Room.BoundsMax = Face.BoundsMax.ComponentMax(Room.BoundsMax);
}

void BuildRedFactionNativeGeometryTrees(FRedFactionNativeGeometryScene& Scene)
{
    Scene.Nodes.Reset();
    for (auto& Face : Scene.Faces) Face.SpatialNodeIndex = INDEX_NONE;
    for (auto& Room : Scene.Rooms)
    {
        const int32 Root = Scene.Nodes.AddDefaulted();
        Room.TreeRoot = Root;
        for (const int32 FaceIndex : Room.Faces)
        {
            if (!Scene.Faces.IsValidIndex(FaceIndex) || !Scene.Faces[FaceIndex].bActive) continue;
            // Initial557450 seeding has no liquid/unknown/invisible face filter.
            Scene.Nodes[Root].Faces.Add(FaceIndex);
            Scene.Faces[FaceIndex].SpatialNodeIndex = Root;
        }
        RedFactionNativeGeometryQueryPrivate::FinalizeNodeBounds(Scene, Root);
        RedFactionNativeGeometryQueryPrivate::PartitionTree(Scene, Root);
    }
}

static int32 FindRedFactionNativeGeometryRoomInternal(const FRedFactionNativeGeometryScene& Scene,
    const FVector3f& Point, bool bStrictDomain, bool& bAvailable)
{
    bAvailable = false;
    if (!RedFactionNativeGeometryQueryPrivate::FiniteVector(Point)) return INDEX_NONE;
    float Length = Scene.BoundsMax.X - Scene.BoundsMin.X;
    Length = static_cast<float>(static_cast<double>(Scene.BoundsMax.Y) - Scene.BoundsMin.Y + Length);
    Length = static_cast<float>(static_cast<double>(Scene.BoundsMax.Z) - Scene.BoundsMin.Z + Length);
    Length = static_cast<float>(static_cast<double>(Length) + RedFactionNativeGeometryQueryPrivate::GeometryEpsilon);
    if (!FMath::IsFinite(Length)) return INDEX_NONE;
    bAvailable = true;
    FVector3f Direction(0.0f, 1.0f, 0.0f);
    float Threshold = 0.97530001f;
    for (int32 Attempt = 0; Attempt < 16; ++Attempt)
    {
        Direction = RedFactionNativePolygonMath::BuildRetryDirection(Direction, Threshold);
        RedFactionNativeGeometryQueryPrivate::FPointQuery Query;
        Query.bStrictDomain = bStrictDomain;
        Query.Start = Point;
        Query.Direction = Direction;
        Query.End = RedFactionNativeGeometryQueryPrivate::SegmentPoint(Point, Direction, Length);
        if (bStrictDomain && (!RedFactionNativeGeometryQueryPrivate::FiniteVector(Direction) ||
            !RedFactionNativeGeometryQueryPrivate::FiniteVector(Query.End))) { bAvailable = false; return INDEX_NONE; }
        bool bRestart = false;
        for (const auto& Room : Scene.Rooms)
        {
            if (Room.bDetail || Room.bSky) continue;
            if (Scene.Nodes.IsValidIndex(Room.TreeRoot))
            {
                TArray<int32, TInlineAllocator<64>> Pending;
                Pending.Add(Room.TreeRoot);
                while (!Pending.IsEmpty() && !bRestart)
                {
                    const int32 NodeIndex = Pending.Pop(EAllowShrinking::No);
                    if (!Scene.Nodes.IsValidIndex(NodeIndex)) continue;
                    const auto& Node = Scene.Nodes[NodeIndex];
                    if (!RedFactionNativeGeometryQueryPrivate::SegmentTouchesBounds(Node.BoundsMin, Node.BoundsMax, Query.Start, Query.End)) continue;
                    for (const int32 FaceIndex : Node.Faces)
                    {
                        const bool NearBoundary = RedFactionNativeGeometryQueryPrivate::AccumulatePointFace(Scene, FaceIndex, Query);
                        if (Query.bUnsupported) { bAvailable = false; return INDEX_NONE; }
                        if (NearBoundary && Attempt < 15)
                        {
                            bRestart = true;
                            break;
                        }
                    }
                    if (Node.HighChild != INDEX_NONE) Pending.Add(Node.HighChild);
                    if (Node.LowChild != INDEX_NONE) Pending.Add(Node.LowChild);
                }
            }
            else
            {
                for (const int32 FaceIndex : Room.Faces)
                {
                    const bool NearBoundary = RedFactionNativeGeometryQueryPrivate::AccumulatePointFace(Scene, FaceIndex, Query);
                    if (Query.bUnsupported) { bAvailable = false; return INDEX_NONE; }
                    if (NearBoundary && Attempt < 15)
                    {
                        bRestart = true;
                        break;
                    }
                }
            }
            if (bRestart) break;
        }
        if (!bRestart)
            return Query.FaceIndex != INDEX_NONE && Query.bFront ? Scene.Faces[Query.FaceIndex].RoomIndex : INDEX_NONE;
        if (Threshold > -1.0f)
            Threshold = FMath::Max(-1.0f, static_cast<float>(static_cast<double>(Threshold) - 0.13579000532627106));
    }
    return INDEX_NONE;
}

int32 FindRedFactionNativeGeometryRoom(const FRedFactionNativeGeometryScene& Scene, const FVector3f& Point)
{
    bool Available = false;
    return FindRedFactionNativeGeometryRoomInternal(Scene, Point, false, Available);
}

bool TryFindRedFactionNativeGeometryRoom(const FRedFactionNativeGeometryScene& Scene,
    const FVector3f& Point, int32& OutRoom)
{
    bool Available = false;
    const int32 Pending = FindRedFactionNativeGeometryRoomInternal(Scene, Point, true, Available);
    if (!Available) return false;
    OutRoom = Pending;
    return true;
}

bool DoesRedFactionNativeGeometryCrossRoom(const FRedFactionNativeGeometryScene& Scene,
    const FVector3f& Start, const FVector3f& End)
{
    if (!RedFactionNativeGeometryQueryPrivate::FiniteVector(Start) || !RedFactionNativeGeometryQueryPrivate::FiniteVector(End)) return false;
    const FVector3f Delta = End - Start;
    const FVector3f SegmentMin = Start.ComponentMin(End) - FVector3f(RedFactionNativeGeometryQueryPrivate::GeometryEpsilon);
    const FVector3f SegmentMax = Start.ComponentMax(End) + FVector3f(RedFactionNativeGeometryQueryPrivate::GeometryEpsilon);
    TArray<int32, TInlineAllocator<64>> Pending;
    // 5170E0 seeds all ordinary roots, including sky; its stack is LIFO.
    for (const auto& Room : Scene.Rooms)
        if (!Room.bDetail && Scene.Nodes.IsValidIndex(Room.TreeRoot)) Pending.Add(Room.TreeRoot);
    while (!Pending.IsEmpty())
    {
        const int32 NodeIndex = Pending.Pop(EAllowShrinking::No);
        if (!Scene.Nodes.IsValidIndex(NodeIndex)) continue;
        const auto& Node = Scene.Nodes[NodeIndex];
        if (!RedFactionNativeGeometryQueryPrivate::BoundsOverlap(Node.BoundsMin, Node.BoundsMax, SegmentMin, SegmentMax) ||
            !RedFactionNativeGeometryQueryPrivate::SegmentTouchesBounds(Node.BoundsMin, Node.BoundsMax, Start, End)) continue;
        for (const int32 FaceIndex : Node.Faces)
        {
            if (!Scene.Faces.IsValidIndex(FaceIndex)) continue;
            const auto& Face = Scene.Faces[FaceIndex];
            if (!Face.bActive || (Face.Flags & 0x0cu) != 0 ||
                !RedFactionNativeGeometryQueryPrivate::BoundsOverlap(Face.BoundsMin, Face.BoundsMax, SegmentMin, SegmentMax)) continue;
            const float Denominator = static_cast<float>(RedFactionNativeGeometryQueryPrivate::ExtendedDot(Delta, Face.Normal));
            if (Denominator == 0.0f) continue;
            const float Fraction = -RedFactionNativeGeometryQueryPrivate::PlaneDistance(Face, Start) / Denominator;
            if (FMath::Abs(Fraction) <= 1.000100016593933 &&
                RedFactionNativeGeometryQueryPrivate::ContainsFacePoint(Scene, Face, RedFactionNativeGeometryQueryPrivate::SegmentPoint(Start, Delta, Fraction))) return true;
        }
        if (Node.HighChild != INDEX_NONE) Pending.Add(Node.HighChild);
        if (Node.LowChild != INDEX_NONE) Pending.Add(Node.LowChild);
    }
    return false;
}

bool TraceRedFactionNativeGeometryParticle(const FRedFactionNativeGeometryScene& Scene, int32& RoomIndex,
    const FVector3f& Start, const FVector3f& End, bool bLiquidEligible,
    FRedFactionNativeGeometryTrace& OutHit, int32 Depth)
{
    // 4CC4E0 checks depth before touching caller output. A normal miss clears
    // only the liquid marker; fraction/normal remain the caller's prior values.
    if (Depth >= 5) return false;
    OutHit.bLiquid = false;
    if (!Scene.Rooms.IsValidIndex(RoomIndex) || !RedFactionNativeGeometryQueryPrivate::FiniteVector(Start) || !RedFactionNativeGeometryQueryPrivate::FiniteVector(End)) return false;
    const FVector3f Delta = End - Start;
    const FVector3f SegmentMin = Start.ComponentMin(End), SegmentMax = Start.ComponentMax(End);
    const auto& Room = Scene.Rooms[RoomIndex];
    FRedFactionNativeGeometryTrace Contact;
    for (const int32 Reference : Room.References)
    {
        if (Scene.Rooms.IsValidIndex(Reference) && RedFactionNativeGeometryQueryPrivate::ParticleTreeHit(Scene, Scene.Rooms[Reference].TreeRoot,
                Start, Delta, SegmentMin, SegmentMax, Contact))
        {
            // Referenced geometry is immediate hard contact, even portals/liquid metadata.
            OutHit = Contact;
            OutHit.bLiquid = false;
            return true;
        }
    }
    const bool bLiquidList = bLiquidEligible && Room.bLiquid;
    bool bHit = false;
    if (bLiquidList)
    {
        for (const int32 FaceIndex : Room.Faces)
            if (RedFactionNativeGeometryQueryPrivate::ParticleFaceHit(Scene, FaceIndex, Start, Delta, SegmentMin, SegmentMax, Contact))
            {
                bHit = true;
                break;
            }
    }
    else
    {
        bHit = RedFactionNativeGeometryQueryPrivate::ParticleTreeHit(Scene, Room.TreeRoot, Start, Delta, SegmentMin, SegmentMax, Contact);
    }
    // An eligible liquid-list miss has no ordinary-tree fallback.
    if (!bHit) return false;
    if (RedFactionNativeGeometryQueryPrivate::CrossPortal(Scene, Contact.FaceIndex, RoomIndex))
    {
        const float Remaining = 1.0f - Contact.Fraction;
        const float Advance = FMath::Min(Remaining, 0.02f);
        const FVector3f HitPoint = RedFactionNativeGeometryQueryPrivate::SegmentPoint(Start, Delta, Contact.Fraction);
        const FVector3f NextStart = RedFactionNativeGeometryQueryPrivate::SegmentPoint(HitPoint, Delta, Advance);
        // Native directly returns the recursive LOCAL fraction, without recomposition.
        return TraceRedFactionNativeGeometryParticle(Scene, RoomIndex, NextStart, End,
            bLiquidEligible, OutHit, Depth + 1);
    }
    OutHit = Contact;
    OutHit.bLiquid = bLiquidList && (Scene.Faces[Contact.FaceIndex].Flags & 0x04u) != 0;
    return true;
}
