#include "RedFactionNativeRoomVisibility.h"

bool FRedFactionNativeRoomVisibility::Initialize(const FRedFactionLevelGeometry &G)
{
    if (bBusy)
        return false;
    bInitialized = bGroupKnown = bPassComplete = false;
    Rooms.Reset();
    Portals.Reset();
    VisibleOrder.Reset();
    Rooms.SetNum(G.Rooms.Num());
    for (int32 I = 0; I < Rooms.Num(); ++I)
    {
        Rooms[I].Sky = G.Rooms[I].bSkyRoom;
        Rooms[I].Detail = G.Rooms[I].bDetailRoom;
    }
    // 515AB0 initializes runtime64 to0; it is NOT the serialized liquid byte388.
    // Runtime64 writers must be integrated separately; no liquid substitution.
    for (const auto &Source : G.RoomPortals)
    {
        if (!Rooms.IsValidIndex(Source.RoomA) || !Rooms.IsValidIndex(Source.RoomB) || Source.RoomA == Source.RoomB ||
            Source.BoundsMin.ContainsNaN() || Source.BoundsMax.ContainsNaN() ||
            Source.BoundsMin.X > Source.BoundsMax.X || Source.BoundsMin.Y > Source.BoundsMax.Y ||
            Source.BoundsMin.Z > Source.BoundsMax.Z)
            return false;
        FPortal P;
        P.A = Source.RoomA;
        P.B = Source.RoomB;
        P.Min = Source.BoundsMin;
        P.Max = Source.BoundsMax;
        const int32 Id = Portals.Add(P);
        Rooms[P.A].Portals.Add(Id);
        Rooms[P.B].Portals.Add(Id);
    }
    bInitialized = true;
    return true;
}
void FRedFactionNativeRoomVisibility::BeginGroup(uint64 Id)
{
    if (!bInitialized || bBusy)
        return;
    if (bGroupKnown && GroupId == Id)
        return;
    GroupId = Id;
    bGroupKnown = true;
    bGroupFailed = false;
    bPassComplete = false;
    for (auto &R : Rooms)
        R.Visible352 = false; // 51E850: authored144, not353.
}
bool FRedFactionNativeRoomVisibility::RenderWorldPass(int32 Start, const FVector &Eye, float Width, float Height,
                                                      FProject Project)
{
    if (bBusy || !bInitialized || !bGroupKnown || bGroupFailed)
        return false;
    InvalidateGroup(); // No later view can make partial writes a complete union.
    if (Eye.ContainsNaN() || !FMath::IsFinite(Width) || !FMath::IsFinite(Height) || Width <= 0 || Height <= 0)
        return false;
    TGuardValue<bool> Busy(bBusy, true);
    bPassComplete = false;
    VisibleOrder.Reset();
    for (auto &R : Rooms)
        if (!R.Detail)
        {
            R.Visited353 = false;
            R.Depth = 255;
        } // 520F70 ordinary156.
    for (auto &P : Portals)
    {
        P.Checked = false;
        P.Rejected = false;
    } // 520FE0.
    const FVector4f Full(0, 0, Width, Height);
    TFunction<bool(int32, const FVector4f &, int32, bool)> Visit;
    Visit = [&](int32 Id, const FVector4f &Incoming, int32 Depth, bool Stop) {
        if (!Rooms.IsValidIndex(Id))
            return false;
        auto &R = Rooms[Id];
        if (R.Sky || R.Detail)
            return true;
        if (R.Visited353)
        {
            R.Rect = FVector4f(FMath::Min(R.Rect.X, Incoming.X), FMath::Min(R.Rect.Y, Incoming.Y),
                               FMath::Max(R.Rect.Z, Incoming.Z), FMath::Max(R.Rect.W, Incoming.W));
            const int32 Old = VisibleOrder.IndexOfByKey(Id);
            if (Old == INDEX_NONE)
                return false;
            VisibleOrder.RemoveAt(Old, 1, EAllowShrinking::No);
            VisibleOrder.Add(Id);
        }
        else
        {
            VisibleOrder.Add(Id);
            R.Rect = Incoming;
        }
        R.Visited353 = R.Visible352 = true;
        R.Depth = Depth;
        if (Stop || (R.Stop64 && Id != Start))
            return true;
        for (int32 Pid : R.Portals)
        {
            auto &P = Portals[Pid];
            const int32 Other = P.A == Id ? P.B : P.A;
            if (Rooms[Other].Depth < R.Depth)
                continue;
            if (!P.Checked)
            {
                P.Checked = true; // RF1m in imported cm.
                if (Eye.X >= P.Min.X - 100 && Eye.X <= P.Max.X + 100 && Eye.Y >= P.Min.Y - 100 &&
                    Eye.Y <= P.Max.Y + 100 && Eye.Z >= P.Min.Z - 100 && Eye.Z <= P.Max.Z + 100)
                {
                    P.Rect = Full;
                    P.Rejected = false;
                }
                else if (!Project(P.Min, P.Max, P.Rejected, P.Rect) || (!P.Rejected && P.Rect.ContainsNaN()))
                    return false;
            }
            if (P.Rejected)
                continue;
            const FVector4f Clip(FMath::Max(Incoming.X, P.Rect.X), FMath::Max(Incoming.Y, P.Rect.Y),
                                 FMath::Min(Incoming.Z, P.Rect.Z), FMath::Min(Incoming.W, P.Rect.W));
            if (!(Clip.Z <= Clip.X) && !(Clip.W <= Clip.Y))
            {
                if (Depth >= 256)
                    return false; // Malformed unsupported graph domain, no fabricated result.
                if (!Visit(Other, Clip, Depth + 1, false))
                    return false;
                Rooms[Other].Depth = 255; // Even when child rejected sky/detail.
            }
        }
        return true;
    };
    // 520950: null start/one ordinary room/disabled portal traversal visits all
    // ordinary rooms with flag1. Portal traversal is enabled for this adapter.
    int32 Ordinary = 0;
    for (const auto &R : Rooms)
        if (!R.Detail)
            ++Ordinary;
    if (Start == INDEX_NONE || Ordinary <= 1)
    {
        for (int32 I = 0; I < Rooms.Num(); ++I)
            if (!Rooms[I].Detail && !Visit(I, Full, 0, true))
                return false;
    }
    else if (!Visit(Start, Full, 0, false))
        return false;
    bGroupFailed = false;
    bPassComplete = true;
    return true;
}
bool FRedFactionNativeRoomVisibility::Read352(int32 Id, uint8 &Out) const
{
    if (!bGroupKnown || !bPassComplete || !Rooms.IsValidIndex(Id))
        return false;
    Out = Rooms[Id].Visible352 ? 1 : 0;
    return true;
}
