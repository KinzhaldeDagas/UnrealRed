#include "RedFactionRuntimeGeometry.h"

#include "RedFactionImportTypes.h"
#include "RedFactionNativeGeometryScene.h"
#include "RedFactionUnrealGeoTopology.h"

namespace
{
namespace RedFactionRuntimeGeometryPrivate
{
    constexpr float NativeBoundsEpsilon = 0.0001f;

    FVector3f RawPoint(const FVector& Point)
    {
        return FVector3f(Point.X * 0.01, Point.Z * 0.01, -Point.Y * 0.01);
    }

    FVector3f RawDirection(const FVector& Direction)
    {
        return FVector3f(Direction.X, Direction.Z, -Direction.Y);
    }

    bool IsFinite(const FVector3f& Value)
    {
        return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
    }

    bool ValidBounds(const FVector3f& Minimum, const FVector3f& Maximum)
    {
        return IsFinite(Minimum) && IsFinite(Maximum) &&
            Minimum.X <= Maximum.X && Minimum.Y <= Maximum.Y && Minimum.Z <= Maximum.Z;
    }

    bool CaptureMetadata(const FRedFactionLevelGeometry& Level,
        FRedFactionNativeGeometryScene& Out, FString& OutError)
    {
        Out = FRedFactionNativeGeometryScene();
        // The axis conversion negates RF Z, so convert both corners and order them.
        const FVector3f WorldA = RawPoint(Level.BoundsMin), WorldB = RawPoint(Level.BoundsMax);
        Out.BoundsMin = WorldA.ComponentMin(WorldB);
        Out.BoundsMax = WorldA.ComponentMax(WorldB);
        if (!IsFinite(WorldA) || !IsFinite(WorldB) || !ValidBounds(Out.BoundsMin, Out.BoundsMax))
        {
            OutError = TEXT("Native query geometry has non-finite world bounds.");
            return false;
        }
        Out.Rooms.SetNum(Level.Rooms.Num());
        for (int32 Index = 0; Index < Level.Rooms.Num(); ++Index)
        {
            const FRedFactionRoomGeometry& Source = Level.Rooms[Index];
            FRedFactionNativeGeometryRoom& Room = Out.Rooms[Index];
            const FVector3f A = RawPoint(Source.BoundsMin), B = RawPoint(Source.BoundsMax);
            Room.BoundsMin = A.ComponentMin(B);
            Room.BoundsMax = A.ComponentMax(B);
            Room.RoomId = Source.RoomId;
            Room.References = Source.LinkedRooms;
            Room.LiquidDepth = static_cast<float>(static_cast<double>(Source.LiquidDepth) * 0.01);
            Room.bSky = Source.bSkyRoom;
            Room.bDetail = Source.bDetailRoom;
            Room.bLiquid = Source.bLiquidRoom;
            if (Source.RoomIndex != Index || !IsFinite(A) || !IsFinite(B) ||
                !ValidBounds(Room.BoundsMin, Room.BoundsMax) ||
                !FMath::IsFinite(Room.LiquidDepth))
            {
                OutError = FString::Printf(TEXT("Native query room %d has invalid identity, bounds or liquid depth."), Index);
                return false;
            }
            for (const int32 Reference : Room.References)
            {
                if (!Out.Rooms.IsValidIndex(Reference))
                {
                    OutError = FString::Printf(TEXT("Native query room %d references invalid room %d."), Index, Reference);
                    return false;
                }
            }
        }
        for (const FRedFactionRoomPortal& Source : Level.RoomPortals)
        {
            if (!Out.Rooms.IsValidIndex(Source.RoomA) || !Out.Rooms.IsValidIndex(Source.RoomB))
            {
                OutError = TEXT("Native query geometry has an invalid portal endpoint.");
                return false;
            }
            FRedFactionNativeGeometryPortal& Portal = Out.Portals.AddDefaulted_GetRef();
            Portal.RoomA = Source.RoomA;
            Portal.RoomB = Source.RoomB;
        }
        return true;
    }

    bool SameMetadata(const FRedFactionLevelGeometry& Level,
        const FRedFactionNativeGeometryScene& Previous)
    {
        const FVector3f A = RawPoint(Level.BoundsMin), B = RawPoint(Level.BoundsMax);
        if (!IsFinite(A) || !IsFinite(B) || A.ComponentMin(B) != Previous.BoundsMin ||
            A.ComponentMax(B) != Previous.BoundsMax || Level.Rooms.Num() != Previous.Rooms.Num() ||
            Level.RoomPortals.Num() != Previous.Portals.Num()) return false;
        for (int32 Index = 0; Index < Level.Rooms.Num(); ++Index)
        {
            const auto& Source = Level.Rooms[Index];
            const auto& Stored = Previous.Rooms[Index];
            const FVector3f Minimum = RawPoint(Source.BoundsMin), Maximum = RawPoint(Source.BoundsMax);
            if (Source.RoomIndex != Index || !IsFinite(Minimum) || !IsFinite(Maximum) ||
                Source.RoomId != Stored.RoomId || Minimum.ComponentMin(Maximum) != Stored.BoundsMin ||
                Minimum.ComponentMax(Maximum) != Stored.BoundsMax || Source.LinkedRooms != Stored.References ||
                static_cast<float>(static_cast<double>(Source.LiquidDepth) * 0.01) != Stored.LiquidDepth ||
                Source.bSkyRoom != Stored.bSky || Source.bDetailRoom != Stored.bDetail ||
                Source.bLiquidRoom != Stored.bLiquid) return false;
        }
        for (int32 Index = 0; Index < Level.RoomPortals.Num(); ++Index)
            if (Level.RoomPortals[Index].RoomA != Previous.Portals[Index].RoomA ||
                Level.RoomPortals[Index].RoomB != Previous.Portals[Index].RoomB) return false;
        return true;
    }

    bool ValidateTopologyPolygon(const FUnrealGeoTopologySnapshot& Snapshot,
        int32 PolygonIndex, const FRedFactionNativeGeometryScene& Metadata, FString& OutError)
    {
        const FUnrealGeoTopologyPolygon& Polygon = Snapshot.Polygons[PolygonIndex];
        if (Polygon.HalfEdgeCount < 3 || !Metadata.Rooms.IsValidIndex(Polygon.SourceRoomIndex) ||
            Metadata.Rooms[Polygon.SourceRoomIndex].RoomId != Polygon.SourceRoomId ||
            !IsFinite(RawDirection(Polygon.Normal)))
        {
            OutError = FString::Printf(TEXT("Native query topology polygon %d has invalid room ownership or normal."), PolygonIndex);
            return false;
        }
        int32 EdgeIndex = Polygon.FirstHalfEdgeIndex;
        TSet<int32> Visited;
        for (int32 Corner = 0; Corner < Polygon.HalfEdgeCount; ++Corner)
        {
            if (!Snapshot.HalfEdges.IsValidIndex(EdgeIndex) || Visited.Contains(EdgeIndex))
            {
                OutError = TEXT("Native query topology has a broken polygon ring.");
                return false;
            }
            Visited.Add(EdgeIndex);
            const FUnrealGeoTopologyHalfEdge& Edge = Snapshot.HalfEdges[EdgeIndex];
            if (Edge.PolygonIndex != PolygonIndex || !Snapshot.Vertices.IsValidIndex(Edge.OriginVertexIndex) ||
                !IsFinite(RawPoint(Snapshot.Vertices[Edge.OriginVertexIndex].Position)))
            {
                OutError = TEXT("Native query topology has an invalid polygon corner.");
                return false;
            }
            EdgeIndex = Edge.NextHalfEdgeIndex;
        }
        if (EdgeIndex != Polygon.FirstHalfEdgeIndex)
        {
            OutError = TEXT("Native query topology polygon ring is not closed.");
            return false;
        }
        return true;
    }

    int64 SceneAllocatedSize(const FRedFactionNativeGeometryScene& Scene)
    {
        int64 Size = Scene.Vertices.GetAllocatedSize() + Scene.Faces.GetAllocatedSize() +
            Scene.GlobalFaces.GetAllocatedSize() + Scene.Rooms.GetAllocatedSize() +
            Scene.Portals.GetAllocatedSize() + Scene.Nodes.GetAllocatedSize();
        for (const auto& Face : Scene.Faces) Size += Face.Vertices.GetAllocatedSize();
        for (const auto& Room : Scene.Rooms)
            Size += Room.Faces.GetAllocatedSize() + Room.References.GetAllocatedSize();
        for (const auto& Node : Scene.Nodes) Size += Node.Faces.GetAllocatedSize();
        return Size;
    }
}
}

struct FRedFactionRuntimeGeometry::FImpl
{
    FRedFactionNativeGeometryScene Authored;
    FRedFactionNativeGeometryScene Current;
    mutable TSharedPtr<const FRedFactionNativeGeometryScene> QuerySnapshot;
    // Input bounds/flags remain separate from bounds expanded by native attachment.
    FRedFactionNativeGeometryScene Metadata;
    TMap<int32, int32> AuthoredFaceBySource;
    TMap<int32, TArray<uint64>> BaselineIds;
    FString LogicalFileName;
    int64 Generation = 0;
    int64 TopologyHash = 0;
    int32 SchemaVersion = 0;
    bool bReady = false;

    bool CaptureAuthored(const FRedFactionLevelGeometry& Level, FString& OutError)
    {
        if (!RedFactionRuntimeGeometryPrivate::CaptureMetadata(Level, Authored, OutError)) return false;
        Metadata = Authored;
        // Level.Bounds is the serialized-room union. Native519E60 instead
        // reads every solid vertex, including unused ones, in pool order.
        Authored.BoundsMin = FVector3f(0.0f);
        Authored.BoundsMax = FVector3f(0.0f);
        LogicalFileName = Level.LogicalFileName;
        TMap<int32, int32> VertexBySourceIndex;
        if (Level.SourceVertices.Num() != Level.VertexCount)
        {
            OutError = TEXT("Native query initialization requires the complete serialized vertex pool.");
            return false;
        }
        for (int32 Index = 0; Index < Level.SourceVertices.Num(); ++Index)
        {
            const FVector3f Position = RedFactionRuntimeGeometryPrivate::RawPoint(Level.SourceVertices[Index]);
            if (!RedFactionRuntimeGeometryPrivate::IsFinite(Position))
            {
                OutError = TEXT("Native query vertex pool contains a non-finite position.");
                return false;
            }
            VertexBySourceIndex.Add(Index, Authored.Vertices.Add(Position));
            if (Index == 0)
            {
                Authored.BoundsMin = Position;
                Authored.BoundsMax = Position;
            }
            else
            {
                for (int32 Axis = 0; Axis < 3; ++Axis)
                {
                    if (Authored.BoundsMin[Axis] > Position[Axis]) Authored.BoundsMin[Axis] = Position[Axis];
                    if (Authored.BoundsMax[Axis] < Position[Axis]) Authored.BoundsMax[Axis] = Position[Axis];
                }
            }
        }
        if (!Authored.Vertices.IsEmpty())
        {
            Authored.BoundsMin -= FVector3f(RedFactionRuntimeGeometryPrivate::NativeBoundsEpsilon);
            Authored.BoundsMax += FVector3f(RedFactionRuntimeGeometryPrivate::NativeBoundsEpsilon);
        }
        for (int32 RoomIndex = 0; RoomIndex < Level.Rooms.Num(); ++RoomIndex)
        {
            for (const FRedFactionSourcePolygon& Source : Level.Rooms[RoomIndex].SourcePolygons)
            {
                if (Source.SourceFaceIndex < 0 || AuthoredFaceBySource.Contains(Source.SourceFaceIndex) ||
                    Source.RoomIndex != RoomIndex || Source.RoomId != Level.Rooms[RoomIndex].RoomId ||
                    Source.Positions.Num() < 3 || Source.SourceVertexIndices.Num() != Source.Positions.Num())
                {
                    OutError = TEXT("Native query source face has invalid identity, room or vertex-index metadata.");
                    return false;
                }
                FRedFactionNativeGeometryFace Face;
                Face.Normal = FVector3f(Source.Plane.X, Source.Plane.Z, -Source.Plane.Y);
                Face.Distance = static_cast<float>(-Source.Plane.W * 0.01);
                Face.Flags = static_cast<uint32>(Source.Flags);
                Face.PortalValue = Source.PortalValue;
                Face.SourceFaceIndex = Source.SourceFaceIndex;
                for (int32 Corner = 0; Corner < Source.Positions.Num(); ++Corner)
                {
                    const int32 SourceIndex = Source.SourceVertexIndices[Corner];
                    const FVector3f Position = RedFactionRuntimeGeometryPrivate::RawPoint(Source.Positions[Corner]);
                    if (SourceIndex < 0 || !RedFactionRuntimeGeometryPrivate::IsFinite(Position))
                    {
                        OutError = TEXT("Native query source face has an invalid vertex identity or position.");
                        return false;
                    }
                    int32* Existing = VertexBySourceIndex.Find(SourceIndex);
                    if (Existing)
                    {
                        if (Authored.Vertices[*Existing] != Position)
                        {
                            OutError = TEXT("One native source vertex identity has conflicting positions.");
                            return false;
                        }
                    }
                    else
                    {
                        OutError = TEXT("Native query face references a vertex outside the serialized pool.");
                        return false;
                    }
                    Face.Vertices.Add(*Existing);
                }
                const int32 FaceIndex = Authored.Faces.Add(MoveTemp(Face));
                if (!FinalizeRedFactionNativeGeometryFace(Authored, FaceIndex))
                {
                    OutError = FString::Printf(TEXT("Native query source face %d failed plane/area finalization."), Source.SourceFaceIndex);
                    return false;
                }
                AttachRedFactionNativeGeometryFace(Authored, FaceIndex, RoomIndex);
                AuthoredFaceBySource.Add(Source.SourceFaceIndex, FaceIndex);
                Authored.GlobalFaces.Add(FaceIndex);
            }
        }
        Authored.GlobalFaces.Sort([this](int32 A, int32 B)
        {
            return Authored.Faces[A].SourceFaceIndex < Authored.Faces[B].SourceFaceIndex;
        });
        if (Level.FaceCount > 0 && Authored.Faces.IsEmpty())
        {
            OutError = TEXT("Native query initialization has no retained source faces for a nonempty level.");
            return false;
        }
        return true;
    }

    bool GatherGroups(const FUnrealGeoTopologySnapshot& Snapshot,
        const FRedFactionNativeGeometryScene& InputMetadata,
        TMap<int32, TArray<uint64>>& Ids, TMap<int32, TArray<int32>>& Polygons,
        FString& OutError) const
    {
        TSet<uint64> SeenIds;
        for (int32 Index = 0; Index < Snapshot.Polygons.Num(); ++Index)
        {
            const auto& Polygon = Snapshot.Polygons[Index];
            if (Polygon.StableId == 0 || SeenIds.Contains(Polygon.StableId) ||
                !RedFactionRuntimeGeometryPrivate::ValidateTopologyPolygon(Snapshot, Index, InputMetadata, OutError))
            {
                if (OutError.IsEmpty()) OutError = TEXT("Native query topology has invalid stable polygon identities.");
                return false;
            }
            SeenIds.Add(Polygon.StableId);
            if (Polygon.Provenance != ERedFactionSurfaceProvenance::OriginalWorld ||
                Polygon.SourceFaceIndex == INDEX_NONE) continue;
            const int32* SourceIndex = AuthoredFaceBySource.Find(Polygon.SourceFaceIndex);
            if (!SourceIndex || Authored.Faces[*SourceIndex].RoomIndex != Polygon.SourceRoomIndex)
            {
                OutError = TEXT("Native query topology claims an unknown source face or changed source room.");
                return false;
            }
            Ids.FindOrAdd(Polygon.SourceFaceIndex).Add(Polygon.StableId);
            Polygons.FindOrAdd(Polygon.SourceFaceIndex).Add(Index);
        }
        // These sorted sets detect changed coverage only. Query traversal never sorts by hash.
        for (auto& Pair : Ids) Pair.Value.Sort();
        return true;
    }

    bool AppendTopologyFace(const FUnrealGeoTopologySnapshot& Snapshot, int32 PolygonIndex,
        const FRedFactionNativeGeometryFace* RawSource,
        TMap<int32, int32>& VertexByTopologyIndex,
        FRedFactionNativeGeometryScene& Scene, int32& OutFaceIndex, FString& OutError) const
    {
        const auto& Polygon = Snapshot.Polygons[PolygonIndex];
        FRedFactionNativeGeometryFace Face;
        Face.Normal = RawSource ? RawSource->Normal : RedFactionRuntimeGeometryPrivate::RawDirection(Polygon.Normal);
        Face.Flags = static_cast<uint32>(Polygon.RfFaceFlags);
        Face.PortalValue = Polygon.PortalValue;
        Face.SourceFaceIndex = Polygon.SourceFaceIndex;
        int32 EdgeIndex = Polygon.FirstHalfEdgeIndex;
        for (int32 Corner = 0; Corner < Polygon.HalfEdgeCount; ++Corner)
        {
            const auto& Edge = Snapshot.HalfEdges[EdgeIndex];
            int32* Existing = VertexByTopologyIndex.Find(Edge.OriginVertexIndex);
            if (!Existing)
            {
                // Topology already owns snapped vertex identity. Never additionally weld by coordinates.
                const int32 NewIndex = Scene.Vertices.Add(RedFactionRuntimeGeometryPrivate::RawPoint(Snapshot.Vertices[Edge.OriginVertexIndex].Position));
                VertexByTopologyIndex.Add(Edge.OriginVertexIndex, NewIndex);
                Existing = VertexByTopologyIndex.Find(Edge.OriginVertexIndex);
            }
            Face.Vertices.Add(*Existing);
            EdgeIndex = Edge.NextHalfEdgeIndex;
        }
        if (RawSource)
        {
            // Native splits copy the original four-float plane; the host ring is the adapter.
            Face.Distance = RawSource->Distance;
        }
        else
        {
            const FVector3f& Point = Scene.Vertices[Face.Vertices[0]];
            Face.Distance = static_cast<float>(-(static_cast<double>(Face.Normal.X) * Point.X +
                static_cast<double>(Face.Normal.Y) * Point.Y + static_cast<double>(Face.Normal.Z) * Point.Z));
        }
        OutFaceIndex = Scene.Faces.Add(MoveTemp(Face));
        if (!FinalizeRedFactionNativeGeometryFace(Scene, OutFaceIndex))
        {
            OutError = FString::Printf(TEXT("Native query host-adapter polygon %d failed plane/area finalization."), PolygonIndex);
            return false;
        }
        Scene.bUsesHostTopologyAdapter = true;
        return true;
    }

    bool BuildOverlay(const FUnrealGeoTopologySnapshot& Snapshot,
        const FRedFactionNativeGeometryScene& InputMetadata,
        FRedFactionNativeGeometryScene& Scene, FString& OutError) const
    {
        TMap<int32, TArray<uint64>> CurrentIds;
        TMap<int32, TArray<int32>> CurrentPolygons;
        if (!GatherGroups(Snapshot, InputMetadata, CurrentIds, CurrentPolygons, OutError)) return false;
        Scene = InputMetadata;
        Scene.BoundsMin = Authored.BoundsMin;
        Scene.BoundsMax = Authored.BoundsMax;
        Scene.Vertices = Authored.Vertices;
        TArray<TArray<int32>> Replacements;
        Replacements.SetNum(Authored.Faces.Num());
        TMap<int32, int32> VertexByTopologyIndex;
        for (int32 Index = 0; Index < Authored.Faces.Num(); ++Index)
        {
            const auto& RawFace = Authored.Faces[Index];
            const TArray<uint64>* Baseline = BaselineIds.Find(RawFace.SourceFaceIndex);
            const TArray<uint64>* Present = CurrentIds.Find(RawFace.SourceFaceIndex);
            if (!Baseline || (Present && *Baseline == *Present))
            {
                // Omitted collision faces and untouched source faces retain exact raw rings.
                FRedFactionNativeGeometryFace Copy = RawFace;
                Copy.RoomIndex = INDEX_NONE;
                Copy.SpatialNodeIndex = INDEX_NONE;
                Replacements[Index].Add(Scene.Faces.Add(MoveTemp(Copy)));
            }
            else
            {
                Scene.bUsesHostTopologyAdapter = true;
                // Absence of a covered key is a tombstone, never an authored-face fallback.
                if (const TArray<int32>* Fragments = CurrentPolygons.Find(RawFace.SourceFaceIndex))
                {
                    for (const int32 PolygonIndex : *Fragments)
                    {
                        int32 FaceIndex = INDEX_NONE;
                        if (!AppendTopologyFace(Snapshot, PolygonIndex, &RawFace,
                                VertexByTopologyIndex, Scene, FaceIndex, OutError)) return false;
                        Replacements[Index].Add(FaceIndex);
                    }
                }
            }
        }
        for (const int32 AuthoredIndex : Authored.GlobalFaces)
            for (const int32 FaceIndex : Replacements[AuthoredIndex]) Scene.GlobalFaces.Add(FaceIndex);
        for (int32 RoomIndex = 0; RoomIndex < Authored.Rooms.Num(); ++RoomIndex)
            for (const int32 AuthoredIndex : Authored.Rooms[RoomIndex].Faces)
                for (const int32 FaceIndex : Replacements[AuthoredIndex])
                    AttachRedFactionNativeGeometryFace(Scene, FaceIndex, RoomIndex);

        // Current topology encounter order is deterministic host order, not native insertion order.
        for (int32 Index = 0; Index < Snapshot.Polygons.Num(); ++Index)
        {
            const auto& Polygon = Snapshot.Polygons[Index];
            if (Polygon.Provenance == ERedFactionSurfaceProvenance::OriginalWorld &&
                Polygon.SourceFaceIndex != INDEX_NONE) continue;
            int32 FaceIndex = INDEX_NONE;
            if (!AppendTopologyFace(Snapshot, Index, nullptr,
                    VertexByTopologyIndex, Scene, FaceIndex, OutError)) return false;
            Scene.GlobalFaces.Add(FaceIndex);
            AttachRedFactionNativeGeometryFace(Scene, FaceIndex, Polygon.SourceRoomIndex);
        }
        // Preserve the complete authored extent (including unused vertices).
        // Current host fragments can expand it; this is part of the explicit adapter.
        for (const int32 FaceIndex : Scene.GlobalFaces)
        {
            Scene.BoundsMin = Scene.BoundsMin.ComponentMin(Scene.Faces[FaceIndex].BoundsMin);
            Scene.BoundsMax = Scene.BoundsMax.ComponentMax(Scene.Faces[FaceIndex].BoundsMax);
        }
        return true;
    }
};

FRedFactionRuntimeGeometry::FRedFactionRuntimeGeometry() = default;
FRedFactionRuntimeGeometry::~FRedFactionRuntimeGeometry() = default;
FRedFactionRuntimeGeometry::FRedFactionRuntimeGeometry(FRedFactionRuntimeGeometry&&) = default;
FRedFactionRuntimeGeometry& FRedFactionRuntimeGeometry::operator=(FRedFactionRuntimeGeometry&&) = default;

bool FRedFactionRuntimeGeometry::Initialize(const FRedFactionLevelGeometry& Level,
    const FUnrealGeoTopologySnapshot& Baseline, FString& OutError)
{
    Reset();
    OutError.Reset();
    auto NewImpl = MakeUnique<FImpl>();
    if (!NewImpl->CaptureAuthored(Level, OutError)) return false;
    TMap<int32, TArray<int32>> BaselinePolygons;
    if (!NewImpl->GatherGroups(Baseline, NewImpl->Metadata,
            NewImpl->BaselineIds, BaselinePolygons, OutError)) return false;
    Impl = MoveTemp(NewImpl);
    return Refresh(Level, Baseline, OutError);
}

bool FRedFactionRuntimeGeometry::Refresh(const FRedFactionLevelGeometry& Level,
    const FUnrealGeoTopologySnapshot& Current, FString& OutError)
{
    OutError.Reset();
    if (!Impl)
    {
        OutError = TEXT("Native query geometry has no retained source baseline.");
        return false;
    }
    // Unchanged queries do not allocate/copy every room and reference array.
    if (Impl->bReady && Impl->LogicalFileName == Level.LogicalFileName &&
        Impl->Generation == Current.Generation && Impl->TopologyHash == Current.TopologyHash &&
        Impl->SchemaVersion == Current.SchemaVersion && RedFactionRuntimeGeometryPrivate::SameMetadata(Level, Impl->Metadata)) return true;
    FRedFactionNativeGeometryScene InputMetadata;
    if (!RedFactionRuntimeGeometryPrivate::CaptureMetadata(Level, InputMetadata, OutError))
    {
        Impl->bReady = false;
        return false;
    }
    if (Impl->LogicalFileName != Level.LogicalFileName || InputMetadata.Rooms.Num() != Impl->Authored.Rooms.Num())
    {
        Impl->bReady = false;
        OutError = TEXT("Native query refresh belongs to a different imported level baseline.");
        return false;
    }
    for (int32 Index = 0; Index < InputMetadata.Rooms.Num(); ++Index)
        if (InputMetadata.Rooms[Index].RoomId != Impl->Authored.Rooms[Index].RoomId)
        {
            Impl->bReady = false;
            OutError = TEXT("Native query refresh changed a retained room identity.");
            return false;
        }
    // A failed refresh cannot expose the preceding scene as current success.
    Impl->bReady = false;
    FRedFactionNativeGeometryScene Staged;
    if (!Impl->BuildOverlay(Current, InputMetadata, Staged, OutError)) return false;
    // Initial tree construction includes source liquid faces. Newly generated
    // mode-6 liquid faces are attached afterwards and remain spatially unowned.
    BuildRedFactionNativeGeometryTrees(Staged);
    if (!RebuildRedFactionNativeGeometryLiquids(Staged, OutError)) return false;
    Impl->Current = MoveTemp(Staged);
    Impl->QuerySnapshot.Reset();
    Impl->Metadata = MoveTemp(InputMetadata);
    Impl->Generation = Current.Generation;
    Impl->TopologyHash = Current.TopologyHash;
    Impl->SchemaVersion = Current.SchemaVersion;
    Impl->bReady = true;
    return true;
}

void FRedFactionRuntimeGeometry::Reset()
{
    Impl.Reset();
}

bool FRedFactionRuntimeGeometry::IsReady() const
{
    return Impl && Impl->bReady;
}

bool FRedFactionRuntimeGeometry::UsesHostTopologyAdapter() const
{
    return IsReady() && Impl->Current.bUsesHostTopologyAdapter;
}

int64 FRedFactionRuntimeGeometry::GetAllocatedSize() const
{
    if (!Impl) return 0;
    int64 Size = sizeof(FImpl) + RedFactionRuntimeGeometryPrivate::SceneAllocatedSize(Impl->Authored) +
        RedFactionRuntimeGeometryPrivate::SceneAllocatedSize(Impl->Current) + RedFactionRuntimeGeometryPrivate::SceneAllocatedSize(Impl->Metadata) +
        Impl->AuthoredFaceBySource.GetAllocatedSize() + Impl->BaselineIds.GetAllocatedSize() +
        Impl->LogicalFileName.GetAllocatedSize();
    for (const auto& Pair : Impl->BaselineIds) Size += Pair.Value.GetAllocatedSize();
    if (Impl->QuerySnapshot)
        Size += sizeof(FRedFactionNativeGeometryScene) +
            RedFactionRuntimeGeometryPrivate::SceneAllocatedSize(*Impl->QuerySnapshot);
    return Size;
}

int32 FRedFactionRuntimeGeometry::FindRoom(const FVector& LocalPoint) const
{
    const FVector3f Point = RedFactionRuntimeGeometryPrivate::RawPoint(LocalPoint);
    return IsReady() && RedFactionRuntimeGeometryPrivate::IsFinite(Point)
        ? FindRedFactionNativeGeometryRoom(Impl->Current, Point) : INDEX_NONE;
}

int32 FRedFactionRuntimeGeometry::ResolveRoom(int32 PriorRoom, const FVector& PreviousLocalPoint,
    const FVector& LocalPoint) const
{
    const FVector3f Start = RedFactionRuntimeGeometryPrivate::RawPoint(PreviousLocalPoint), End = RedFactionRuntimeGeometryPrivate::RawPoint(LocalPoint);
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(Start) || !RedFactionRuntimeGeometryPrivate::IsFinite(End)) return INDEX_NONE;
    if (!Impl->Current.Rooms.IsValidIndex(PriorRoom))
        return FindRedFactionNativeGeometryRoom(Impl->Current, End);
    if (Start == End || !DoesRedFactionNativeGeometryCrossRoom(Impl->Current, Start, End)) return PriorRoom;
    return FindRedFactionNativeGeometryRoom(Impl->Current, End);
}

bool FRedFactionRuntimeGeometry::TraceParticle(int32& RoomIndex, const FVector& LocalStart,
    const FVector& LocalEnd, bool bLiquidEligible, FRedFactionRuntimeGeometryHit& OutHit) const
{
    OutHit = FRedFactionRuntimeGeometryHit();
    const FVector3f Start = RedFactionRuntimeGeometryPrivate::RawPoint(LocalStart), End = RedFactionRuntimeGeometryPrivate::RawPoint(LocalEnd);
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(Start) || !RedFactionRuntimeGeometryPrivate::IsFinite(End)) return false;
    FRedFactionNativeGeometryTrace Hit;
    OutHit.bHit = TraceRedFactionNativeGeometryParticle(
        Impl->Current, RoomIndex, Start, End, bLiquidEligible, Hit);
    OutHit.Fraction = Hit.Fraction;
    OutHit.Normal = FVector(Hit.Normal.X, -Hit.Normal.Z, Hit.Normal.Y);
    OutHit.bLiquid = OutHit.bHit && Hit.bLiquid;
    return true;
}

bool FRedFactionRuntimeGeometry::CaptureNativeScene(TSharedPtr<const FRedFactionNativeGeometryScene>& OutScene) const
{
    if (!IsReady()) return false;
    if (!Impl->QuerySnapshot) Impl->QuerySnapshot = MakeShared<const FRedFactionNativeGeometryScene>(Impl->Current);
    OutScene = Impl->QuerySnapshot;
    return true;
}

bool FRedFactionRuntimeGeometry::QueryNativeRoomRF(const FVector3f& Point, int32& OutRoom) const
{
    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    if (!CaptureNativeScene(Scene)) return false;
    return TryFindRedFactionNativeGeometryRoom(*Scene, Point, OutRoom);
}

bool FRedFactionRuntimeGeometry::IsAISphereClear(const FVector& LocalStartCM,
    const FVector& LocalEndCM, const float LocalRadiusCM, bool& OutClear) const
{
    OutClear = false;
    const FVector3f Start = RedFactionRuntimeGeometryPrivate::RawPoint(LocalStartCM);
    const FVector3f End = RedFactionRuntimeGeometryPrivate::RawPoint(LocalEndCM);
    const float Radius = static_cast<float>(static_cast<double>(LocalRadiusCM) * 0.01);
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(Start) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End - Start) || !FMath::IsFinite(Radius)) return false;
    OutClear = IsRedFactionNativeGeometryAISphereClear(Impl->Current, Start, End, Radius);
    return true;
}

bool FRedFactionRuntimeGeometry::TraceWeaponDropSphere(const FVector& LocalStartCM,
    const FVector& LocalEndCM, const float LocalRadiusCM,
    FRedFactionRuntimeGeometrySphereContact& OutContact) const
{
    OutContact = FRedFactionRuntimeGeometrySphereContact();
    const FVector3f Start = RedFactionRuntimeGeometryPrivate::RawPoint(LocalStartCM);
    const FVector3f End = RedFactionRuntimeGeometryPrivate::RawPoint(LocalEndCM);
    const float Radius = static_cast<float>(static_cast<double>(LocalRadiusCM) * 0.01);
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(Start) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End - Start) || !FMath::IsFinite(Radius)) return false;
    FRedFactionNativeGeometrySphereContact Hit;
    TraceRedFactionNativeGeometryWeaponDropSphere(Impl->Current, Start, End, Radius, Hit);
    OutContact.Position = FVector(Hit.Position.X, -Hit.Position.Z, Hit.Position.Y) * 100.0;
    OutContact.Normal = FVector(Hit.Normal.X, -Hit.Normal.Z, Hit.Normal.Y);
    OutContact.Fraction = Hit.Fraction;
    OutContact.HitCount = Hit.HitCount;
    OutContact.FaceIndex = Hit.FaceIndex;
    OutContact.bEdge = Hit.bEdge;
    return true;
}

bool FRedFactionRuntimeGeometry::QueryPickupSegmentObstruction(
    const FVector& LocalStartCM, const FVector& LocalEndCM, bool& OutObstructed) const
{
    OutObstructed = false;
    const FVector3f Start = RedFactionRuntimeGeometryPrivate::RawPoint(LocalStartCM);
    const FVector3f End = RedFactionRuntimeGeometryPrivate::RawPoint(LocalEndCM);
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(Start) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(End - Start)) return false;
    OutObstructed = IsRedFactionNativeGeometryPickupSegmentObstructed(Impl->Current, Start, End);
    return true;
}

bool FRedFactionRuntimeGeometry::QueryNativeAISightSegmentObstructionRF(
    const FVector3f& RawStart, const FVector3f& RawEnd, bool& OutObstructed) const
{
    OutObstructed = false;
    if (!IsReady() || !RedFactionRuntimeGeometryPrivate::IsFinite(RawStart) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(RawEnd) ||
        !RedFactionRuntimeGeometryPrivate::IsFinite(RawEnd - RawStart)) return false;
    OutObstructed = IsRedFactionNativeGeometrySightSegmentObstructed(Impl->Current, RawStart, RawEnd);
    return true;
}
