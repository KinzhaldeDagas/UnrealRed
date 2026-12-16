#include "RedFactionAirlockRuntime.h"
#include "RedFactionNativePolygonMath.h"
#include "RedFactionTriggerInsideTime.h"

namespace
{
constexpr float Epsilon = .0001f;
FVector3f ToRaw(const FVector& P) { return FVector3f(P.X, P.Z, -P.Y); }
FVector3f RawPoint(const FVector& P) { return ToRaw(P * .01); }
int64 ArmAt(int64 Now, int64 Duration)
{
    constexpr int64 Period = FRedFactionTriggerInsideTime::ClockPeriodMilliseconds;
    return Duration <= Period-Now ? Now+Duration : Duration-(Period-Now);
}
bool Elapsed(int64 Deadline, int64 Now)
{
    constexpr int64 Half = FRedFactionTriggerInsideTime::ClockHalfPeriodMilliseconds;
    return Deadline <= Now ? Now-Deadline <= Half : Deadline-Now > Half;
}
bool SegmentTouchesFaceBounds(const FRedFactionSourcePolygon& Face, const FVector3f& Start, const FVector3f& End)
{
    FVector3f Min = RawPoint(Face.Positions[0]), Max = Min;
    for (const auto& Position : Face.Positions)
    {
        const auto P = RawPoint(Position);
        Min = Min.ComponentMin(P); Max = Max.ComponentMax(P);
    }
    Min -= FVector3f(Epsilon); Max += FVector3f(Epsilon);
    auto Outcode = [&](const FVector3f& P)
    {
        return (P.X>Max.X ? 1 : P.X<Min.X ? 2 : 0) |
            (P.Y>Max.Y ? 4 : P.Y<Min.Y ? 8 : 0) |
            (P.Z>Max.Z ? 32 : P.Z<Min.Z ? 16 : 0);
    };
    const int32 A = Outcode(Start), B = Outcode(End);
    if (!A || !B) return true;
    if (A&B) return false;
    // RF56C450 visits start-point boundary planes in X/Y/Z order.
    for (int32 Axis=0; Axis<3; ++Axis)
    {
        const int32 High = Axis==2 ? 32 : 1<<(Axis*2), Low = Axis==2 ? 16 : 2<<(Axis*2);
        if (!(A&(High|Low))) continue;
        const float Plane = A&High ? Max[Axis] : Min[Axis];
        const float Numerator = Plane-Start[Axis], Denominator = End[Axis]-Start[Axis];
        if (Denominator==0) continue;
        bool bInside = true;
        for (int32 Other=0; Other<3; ++Other)
            if (Other!=Axis)
            {
                const float P = float((double(End[Other])-Start[Other])*Numerator/Denominator+Start[Other]);
                bInside &= P>=Min[Other] && P<=Max[Other];
            }
        if (bInside) return true;
    }
    return false;
}
}

int32 FindRedFactionRoomForPoint(const FRedFactionLevelGeometry& Level, const FVector& LocalPoint)
{
    if (LocalPoint.ContainsNaN()) return INDEX_NONE;
    const auto Point = RawPoint(LocalPoint);
    const auto Extent = RawPoint(Level.BoundsMax-Level.BoundsMin).GetAbs();
    const float Length = Extent.X+Extent.Y+Extent.Z+Epsilon;
    FVector3f Direction(0,1,0);
    float Threshold = .97530001f;
    for (int32 Attempt=0;Attempt<16;++Attempt)
    {
        // Point-room lookup perturbs the current direction; fragment
        // classifiers independently recopy their source normal each attempt.
        Direction = RedFactionNativePolygonMath::BuildRetryDirection(Direction,Threshold);
        bool bRetry = false, bNearestFront = false;
        int32 NearestRoom = INDEX_NONE;
        float Distance = 0;
        FVector3f SegmentEnd = Point+Direction*Length;
        for (int32 RoomIndex=0;RoomIndex<Level.Rooms.Num() && !bRetry;++RoomIndex)
        {
            // 532BA0 scans world+156; 517BE0 moves detail rooms to +168.
            const auto& Room = Level.Rooms[RoomIndex]; if (Room.bSkyRoom || Room.bDetailRoom) continue;
            for (const auto& Face : Room.SourcePolygons)
            {
                if ((Face.Flags & (8|4)) || Face.Positions.Num()<3) continue;
                if (!SegmentTouchesFaceBounds(Face,Point,SegmentEnd)) continue;
                const auto Normal = ToRaw(Face.Normal);
                const float Dot = static_cast<float>(double(Normal.X) * Direction.X +
                    double(Normal.Y) * Direction.Y + double(Normal.Z) * Direction.Z);
                if (Dot == 0) continue;
                // 41CB40 adds stored d before the single float store. An
                // early float-rounded dot loses small distances at large RF
                // coordinates when the plane constant cancels most of it.
                const float PlaneDistance = static_cast<float>(double(Normal.X) * Point.X +
                    double(Normal.Y) * Point.Y + double(Normal.Z) * Point.Z -
                    static_cast<float>(Face.Plane.W * 0.01));
                const float T = -PlaneDistance/Dot, AbsT = FMath::Abs(T);
                if (T <= -Epsilon) continue;
                const bool bFront = PlaneDistance >= -Epsilon;
                const bool bReplace = NearestRoom==INDEX_NONE || AbsT<Distance-Epsilon ||
                    (AbsT<=Distance+Epsilon && ((!bNearestFront && bFront) || (bNearestFront==bFront && AbsT<Distance)));
                if (!bReplace) continue;
                const auto Hit = Point+Direction*T;
                TArray<FVector3f, TInlineAllocator<16>> RawPositions;
                RawPositions.Reserve(Face.Positions.Num());
                for (const FVector& Position : Face.Positions) RawPositions.Add(RawPoint(Position));
                if (!RedFactionNativePolygonMath::ContainsProjectedPoint(RawPositions,Normal,Hit)) continue;
                if (T>Epsilon && RedFactionNativePolygonMath::IsPointNearBoundary(RawPositions,Hit))
                {
                    if (Attempt<15) { bRetry=true; break; }
                    continue;
                }
                Distance=AbsT; NearestRoom=RoomIndex; bNearestFront=bFront; SegmentEnd=Hit;
            }
        }
        if (!bRetry) return bNearestFront ? NearestRoom : INDEX_NONE;
        Threshold = FMath::Max(-1.f,
            static_cast<float>(static_cast<double>(Threshold) - 0.13579000532627106));
    }
    return INDEX_NONE;
}

TArray<int32> GetRedFactionRoomPortalIndices(const FRedFactionLevelGeometry& Level, int32 RoomIndex)
{
    TArray<int32> Result;
    for (int32 Index=0;Index<Level.RoomPortals.Num();++Index)
    {
        const auto& P=Level.RoomPortals[Index];
        if (P.RoomA==RoomIndex) Result.Add(Index);
        if (P.RoomB==RoomIndex) Result.Add(Index); // Constructor appends to both owners, even identical ones.
    }
    return Result;
}

void InitializeRedFactionRoomPressure(const FRedFactionLevelGeometry& Level, TArray<bool>& Out)
{
    Out.Reset();
    auto Other=[](const FRedFactionRoomPortal& P,int32 Room) { return P.RoomA==Room ? P.RoomB : P.RoomA; };
    for (int32 Index=0;Index<Level.Rooms.Num();++Index)
    {
        bool bPressure=!Level.Rooms[Index].bOutsideRoom;
        const auto Links=GetRedFactionRoomPortalIndices(Level,Index);
        if (Level.Rooms[Index].RoomId!=-1 && Links.Num()==2)
        {
            const int32 A=Other(Level.RoomPortals[Links[0]],Index), B=Other(Level.RoomPortals[Links[1]],Index);
            const auto AL=GetRedFactionRoomPortalIndices(Level,A), BL=GetRedFactionRoomPortalIndices(Level,B);
            const int32 Bridge=AL.Num()==2 && BL.Num()==1 ? A : AL.Num()==1 && BL.Num()==2 ? B : INDEX_NONE;
            if (Bridge!=INDEX_NONE)
            {
                const auto BridgeLinks=GetRedFactionRoomPortalIndices(Level,Bridge);
                const auto& First=Level.RoomPortals[BridgeLinks[0]];
                const auto& Far=(First.RoomA==Index || First.RoomB==Index) ? Level.RoomPortals[BridgeLinks[1]] : First;
                const int32 Beyond=Other(Far,Bridge);
                if (Level.Rooms.IsValidIndex(Beyond)) bPressure=!Level.Rooms[Beyond].bOutsideRoom;
            }
        }
        Out.Add(bPressure);
    }
}

int32 ResolveRedFactionAirlockAdjacentRoom(const FRedFactionLevelGeometry& Level,
    int32 Airlock, int32 Player, int32 Mover, bool& bOutSinglePortal)
{
    bOutSinglePortal=false;
    if (Player!=Airlock) return Player;
    if (!Level.Rooms.IsValidIndex(Mover)) return INDEX_NONE;
    const auto Links=GetRedFactionRoomPortalIndices(Level,Mover);
    if (Links.Num()==1) { bOutSinglePortal=true; return INDEX_NONE; }
    if (Links.Num()<2) return INDEX_NONE; // Invalid source graph cannot provide the two native records.
    for (int32 Link : {Links[0],Links[1]})
        for (int32 Room : {Level.RoomPortals[Link].RoomA,Level.RoomPortals[Link].RoomB})
            if (Room!=Mover && Room!=Airlock) return Room;
    return INDEX_NONE;
}

void FRedFactionAirlockCycle::Arm(int64 Now) { CycleDeadline=ArmAt(Now,1000); PressureDeadline=-1; }
bool FRedFactionAirlockCycle::Step(int64 Now)
{
    if (!IsArmed() || !Elapsed(CycleDeadline,Now)) return false;
    if (PressureDeadline<0) { PressureDeadline=ArmAt(Now,50); return false; }
    return Elapsed(PressureDeadline,Now);
}
