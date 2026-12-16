#include "RedFactionNativeGeometryScene.h"
#include "RedFactionNativePolygonMath.h"

namespace
{
// Keep helpers isolated when Unreal combines cpp files in a unity unit.
namespace RedFactionNativeGeometryLiquidPrivate
{
constexpr float Epsilon = 0.0001f;
constexpr uint32 OperandMask = 0x00800000u;
constexpr uint32 TouchMask = 0x08000000u;
constexpr uint32 ClassMask = 0x70000000u;

double DotWide(const FVector3f& A, const FVector3f& B)
{
    return double(A.X)*B.X + double(A.Y)*B.Y + double(A.Z)*B.Z;
}
float Dot(const FVector3f& A, const FVector3f& B)
{
    return static_cast<float>(DotWide(A,B));
}
FVector3f Cross(const FVector3f& A, const FVector3f& B)
{
    return FVector3f(
        static_cast<float>(double(A.Y)*B.Z-double(A.Z)*B.Y),
        static_cast<float>(double(A.Z)*B.X-double(A.X)*B.Z),
        static_cast<float>(double(A.X)*B.Y-double(A.Y)*B.X));
}
float PlaneDistance(const FRedFactionNativeGeometryFace& Face, const FVector3f& Point)
{
    return static_cast<float>(DotWide(Face.Normal,Point)+Face.Distance);
}
int32 PlaneClass(const FRedFactionNativeGeometryFace& Face, const FVector3f& Point)
{
    const float Distance = PlaneDistance(Face,Point);
    return Distance < -Epsilon ? 3 : Distance <= Epsilon ? 2 : 1;
}
int32 Operand(const FRedFactionNativeGeometryFace& Face)
{
    return (Face.Flags & OperandMask) != 0 ? 1 : 0;
}
int32 FaceClass(const FRedFactionNativeGeometryFace& Face)
{
    return (Face.Flags >> 28) & 7;
}
void SetFaceClass(FRedFactionNativeGeometryFace& Face, int32 Value)
{
    Face.Flags = (Face.Flags & ~ClassMask) | (uint32(Value) << 28);
}
bool BoundsOverlap(const FVector3f& AMin, const FVector3f& AMax,
    const FVector3f& BMin, const FVector3f& BMax)
{
    return BMax.X>=AMin.X && BMax.Y>=AMin.Y && BMax.Z>=AMin.Z &&
        BMin.X<=AMax.X && BMin.Y<=AMax.Y && BMin.Z<=AMax.Z;
}
bool FaceOverlap(const FRedFactionNativeGeometryFace& A,
    const FRedFactionNativeGeometryFace& B)
{
    return BoundsOverlap(A.BoundsMin,A.BoundsMax,B.BoundsMin,B.BoundsMax);
}
int32 SignedPortal(const int32 Value)
{
    const uint32 Low = uint32(Value) & 0xffffu;
    return Low <= 0x7fffu ? int32(Low) : int32(Low)-0x10000;
}
bool TerrainEligible(const FRedFactionNativeGeometryFace& Face)
{
    return (Face.Flags & 12u)==0 && SignedPortal(Face.PortalValue)<=0;
}

// 535F50 -> 56C450, using the already epsilon-expanded face bounds.
bool SegmentTouchesBounds(const FRedFactionNativeGeometryFace& Face,
    const FVector3f& Start, const FVector3f& End)
{
    const FVector3f& Min=Face.BoundsMin;
    const FVector3f& Max=Face.BoundsMax;
    const auto Outcode=[&](const FVector3f& P)
    {
        return (P.X>Max.X ? 1 : P.X<Min.X ? 2 : 0) |
            (P.Y>Max.Y ? 4 : P.Y<Min.Y ? 8 : 0) |
            (P.Z>Max.Z ? 32 : P.Z<Min.Z ? 16 : 0);
    };
    const int32 A=Outcode(Start), B=Outcode(End);
    if (!A || !B) return true;
    if (A&B) return false;
    for (int32 Axis=0;Axis<3;++Axis)
    {
        const int32 High=Axis==2 ? 32 : 1<<(Axis*2);
        const int32 Low=Axis==2 ? 16 : 2<<(Axis*2);
        if (!(A&(High|Low))) continue;
        const float Plane=A&High ? Max[Axis] : Min[Axis];
        const float Numerator=Plane-Start[Axis], Denominator=End[Axis]-Start[Axis];
        if (Denominator==0.0f) continue;
        bool bInside=true;
        for (int32 Other=0;Other<3;++Other)
        {
            if (Other==Axis) continue;
            const float P=static_cast<float>(
                (double(End[Other])-Start[Other])*Numerator/Denominator+Start[Other]);
            bInside &= P>=Min[Other] && P<=Max[Other];
        }
        if (bInside) return true;
    }
    return false;
}

struct FIntersectionLine
{
    FVector3f Point=FVector3f(0.0f);
    FVector3f Direction=FVector3f(0.0f);
};

// 56BA70: dominant squared cross component ties prefer X, then Y, then Z.
bool BuildIntersectionLine(const FRedFactionNativeGeometryFace& A,
    const FRedFactionNativeGeometryFace& B, FIntersectionLine& Out)
{
    Out.Direction=Cross(A.Normal,B.Normal);
    const FVector3f Square(Out.Direction.X*Out.Direction.X,
        Out.Direction.Y*Out.Direction.Y,Out.Direction.Z*Out.Direction.Z);
    constexpr double MinimumSquared=0.00000000999999993922529;
    float Reciprocal=0.0f;
    if (Square.Z>Square.Y && Square.Z>Square.X && Square.Z>MinimumSquared)
    {
        Reciprocal=1.0f/Out.Direction.Z;
        Out.Point=FVector3f(
            static_cast<float>(double(A.Normal.Y)*B.Distance-double(B.Normal.Y)*A.Distance),
            static_cast<float>(double(B.Normal.X)*A.Distance-double(A.Normal.X)*B.Distance),0.0f);
    }
    else if (Square.Y>Square.X && Square.Y>MinimumSquared)
    {
        Reciprocal=1.0f/Out.Direction.Y;
        Out.Point=FVector3f(
            static_cast<float>(double(B.Normal.Z)*A.Distance-double(A.Normal.Z)*B.Distance),0.0f,
            static_cast<float>(double(A.Normal.X)*B.Distance-double(B.Normal.X)*A.Distance));
    }
    else
    {
        if (Square.X<=MinimumSquared) return false;
        Reciprocal=1.0f/Out.Direction.X;
        Out.Point=FVector3f(0.0f,
            static_cast<float>(double(A.Normal.Z)*B.Distance-double(B.Normal.Z)*A.Distance),
            static_cast<float>(double(B.Normal.Y)*A.Distance-double(A.Normal.Y)*B.Distance));
    }
    Out.Point*=Reciprocal;
    const float LengthSquared=static_cast<float>(double(Square.X)+Square.Y+Square.Z);
    // 40CFF0 -> 40D010 rounds sqrt to float before this reciprocal.
    const float InverseLength=1.0f/FMath::Sqrt(LengthSquared);
    Out.Direction*=InverseLength;
    return true;
}

struct FIntersectionRecord
{
    int32 Vertex=INDEX_NONE;
    int32 EdgeEnd=INDEX_NONE;
    FVector3f Position=FVector3f(0.0f);
    float Parameter=0.0f;
};
struct FIntersectionInterval
{
    int32 Minimum=INDEX_NONE;
    int32 Maximum=INDEX_NONE;
    int32 Classification=0;
};
struct FCandidatePair
{
    int32 First=INDEX_NONE;
    int32 Second=INDEX_NONE;
};

class FMode6Builder
{
public:
    FRedFactionNativeGeometryScene& Scene;
    FString& Error;
    TArray<TArray<int32>> Incidence;
    TArray<FCandidatePair> Pairs;
    TArray<int32> Backup;

    FMode6Builder(FRedFactionNativeGeometryScene& InScene, FString& InError)
        : Scene(InScene), Error(InError)
    {
        RebuildIncidence();
    }

    bool Fail(const TCHAR* Message)
    {
        Error=Message;
        return false;
    }
    bool Active(int32 Index) const
    {
        return Scene.Faces.IsValidIndex(Index) && Scene.Faces[Index].bActive;
    }
    void RebuildIncidence()
    {
        Incidence.SetNum(Scene.Vertices.Num());
        for (auto& Faces:Incidence) Faces.Reset();
        for (int32 Index=0;Index<Scene.Faces.Num();++Index)
        {
            if (!Scene.Faces[Index].bActive) continue;
            for (int32 Vertex:Scene.Faces[Index].Vertices)
                if (Incidence.IsValidIndex(Vertex)) Incidence[Vertex].AddUnique(Index);
        }
    }
    void RemoveFace(int32 Index)
    {
        if (!Active(Index)) return;
        for (int32 Vertex:Scene.Faces[Index].Vertices)
            Incidence[Vertex].RemoveSingle(Index);
        RemoveRedFactionNativeGeometryFace(Scene,Index);
        Backup.RemoveSingle(Index);
    }
    int32 AddVertex(const FVector3f& Point)
    {
        const int32 Index=Scene.Vertices.Add(Point);
        Incidence.AddDefaulted();
        return Index;
    }
    int32 AddFace(const FRedFactionNativeGeometryFace& Source, const TArray<int32>& Ring)
    {
        FRedFactionNativeGeometryFace Face=Source;
        const int32 Room=Face.RoomIndex, Node=Face.SpatialNodeIndex;
        Face.Vertices=Ring;
        Face.RoomIndex=INDEX_NONE;
        Face.SpatialNodeIndex=INDEX_NONE;
        Face.bActive=true;
        const int32 Index=Scene.Faces.Add(MoveTemp(Face));
        Scene.GlobalFaces.Add(Index); // 519FF0 appends, including rejected children.
        for (int32 Vertex:Ring) Incidence[Vertex].AddUnique(Index);
        if (!FinalizeRedFactionNativeGeometryFace(Scene,Index))
        {
            RemoveFace(Index);
            return INDEX_NONE;
        }
        if (Node!=INDEX_NONE)
        {
            Scene.Faces[Index].SpatialNodeIndex=Node;
            Scene.Nodes[Node].Faces.Add(Index);
        }
        if (Room!=INDEX_NONE) AttachRedFactionNativeGeometryFace(Scene,Index,Room);
        return Index;
    }
    void Positions(int32 FaceIndex, TArray<FVector3f,TInlineAllocator<16>>& Out) const
    {
        Out.Reset();
        for (int32 Vertex:Scene.Faces[FaceIndex].Vertices) Out.Add(Scene.Vertices[Vertex]);
    }
    bool Validate() const
    {
        for (const FVector3f& Vertex:Scene.Vertices)
            if (Vertex.ContainsNaN()) return false;
        TSet<int32> Seen;
        for (int32 Index:Scene.GlobalFaces)
        {
            if (!Active(Index) || Seen.Contains(Index)) return false;
            Seen.Add(Index);
            const auto& Face=Scene.Faces[Index];
            if (Face.Vertices.Num()<3 || Face.Normal.ContainsNaN() ||
                !FMath::IsFinite(Face.Distance) || Face.BoundsMin.ContainsNaN() ||
                Face.BoundsMax.ContainsNaN()) return false;
            if (Face.RoomIndex!=INDEX_NONE && !Scene.Rooms.IsValidIndex(Face.RoomIndex)) return false;
            if (Face.SpatialNodeIndex!=INDEX_NONE && !Scene.Nodes.IsValidIndex(Face.SpatialNodeIndex)) return false;
            for (int32 Vertex:Face.Vertices)
                if (!Scene.Vertices.IsValidIndex(Vertex) || Scene.Vertices[Vertex].ContainsNaN()) return false;
        }
        for (int32 Index=0;Index<Scene.Faces.Num();++Index)
            if (Scene.Faces[Index].bActive && !Seen.Contains(Index)) return false;
        for (int32 RoomIndex=0;RoomIndex<Scene.Rooms.Num();++RoomIndex)
            for (int32 FaceIndex:Scene.Rooms[RoomIndex].Faces)
                if (!Active(FaceIndex) || Scene.Faces[FaceIndex].RoomIndex!=RoomIndex) return false;
        for (int32 NodeIndex=0;NodeIndex<Scene.Nodes.Num();++NodeIndex)
            for (int32 FaceIndex:Scene.Nodes[NodeIndex].Faces)
                if (!Active(FaceIndex) || Scene.Faces[FaceIndex].SpatialNodeIndex!=NodeIndex) return false;
        return true;
    }

    // 5339B0 and 533FF0: ordered finite records, including the bounded
    // residual-plane refinement used when the direct intersection misses epsilon.
    bool Collect(int32 FaceIndex, const FRedFactionNativeGeometryFace& Plane,
        const FIntersectionLine& Line, TArray<FIntersectionRecord>& Records,
        FIntersectionInterval& Out)
    {
        const TArray<int32> Ring=Scene.Faces[FaceIndex].Vertices;
        int32 Front=0, On=0, Back=0;
        for (int32 Index=0;Index<Ring.Num();++Index)
        {
            const int32 A=Ring[Index], B=Ring[(Index+1)%Ring.Num()];
            const FVector3f Start=Scene.Vertices[A], End=Scene.Vertices[B];
            const int32 AClass=PlaneClass(Plane,Start), BClass=PlaneClass(Plane,End);
            Front+=AClass==1; On+=AClass==2; Back+=AClass==3;
            if (AClass!=2 && (BClass==2 || AClass==BClass)) continue;
            FIntersectionRecord Record;
            Record.Vertex=A;
            Record.Position=Start;
            if (AClass!=2)
            {
                const FVector3f Edge=End-Start;
                const float Denominator=Dot(Edge,Plane.Normal);
                const float Distance=PlaneDistance(Plane,Start);
                const float Initial=Distance/Denominator;
                bool bAccepted=false;
                for (int32 Retry=0;Retry<4 && !bAccepted;++Retry)
                {
                    FVector3f Point=Start-Edge*Initial;
                    float Residual=PlaneDistance(Plane,Point);
                    if (Residual>=-Epsilon && Residual<=Epsilon)
                    {
                        Record.Position=Point;
                        bAccepted=true;
                        break;
                    }
                    float Low=-1.0f, High=0.0f;
                    float LowValue=PlaneDistance(Plane,Start-Edge*Low);
                    float HighValue=PlaneDistance(Plane,Start-Edge*High);
                    float Trial=Initial;
                    for (int32 Step=0;Step<64;++Step)
                    {
                        Point=Start-Edge*Trial;
                        Residual=PlaneDistance(Plane,Point);
                        if (Residual>=-Epsilon && Residual<=Epsilon)
                        {
                            Record.Position=Point;
                            bAccepted=true;
                            break;
                        }
                        if (double(LowValue)*Residual>=0.0)
                        {
                            if (double(Residual)*HighValue<0.0)
                            {
                                Low=Trial;
                                LowValue=Residual;
                            }
                        }
                        else
                        {
                            High=Trial;
                            HighValue=Residual;
                        }
                        Trial=static_cast<float>((double(Low)+High)*0.5);
                    }
                }
                if (!bAccepted) continue; // Native LABEL_43 skips this edge.
                Record.EdgeEnd=B;
            }
            Record.Parameter=Dot(Record.Position-Line.Point,Line.Direction);
            if (Record.Position.ContainsNaN() || !FMath::IsFinite(Record.Parameter))
                return Fail(TEXT("Native liquid intersection produced non-finite geometry."));
            // RF's shared workspace has128 records. Reject overflow rather than
            // let its pre-cap endpoint bookkeeping address outside that storage.
            if (Records.Num()>=128)
                return Fail(TEXT("Native liquid intersection exceeds the128-record workspace."));
            const int32 RecordIndex=Records.Add(Record);
            if (Out.Minimum==INDEX_NONE ||
                Records[Out.Minimum].Parameter>Record.Parameter) Out.Minimum=RecordIndex;
            if (Out.Maximum==INDEX_NONE ||
                Records[Out.Maximum].Parameter<Record.Parameter) Out.Maximum=RecordIndex;
        }
        Out.Classification=On==Ring.Num() ? 0 :
            Front==Ring.Num() || Back==Ring.Num() ? 1 : Front && Back ? 3 : 2;
        return true;
    }

    void PropagateSplitVertex(int32 A, int32 B, int32 Vertex)
    {
        // 52CC40 excludes operand0. 51A7C0 also requires the target's detail
        // bit to equal51A760's all-incident-faces-detail result for endpoint A.
        const TArray<int32> AIncident=Incidence[A];
        const TArray<int32> BIncident=Incidence[B];
        bool bAllDetail=true;
        for (int32 FaceIndex:AIncident)
            if (Active(FaceIndex) && (Scene.Faces[FaceIndex].Flags&8u)==0)
                bAllDetail=false;
        for (int32 FaceIndex:BIncident)
        {
            if (!Active(FaceIndex) || !AIncident.Contains(FaceIndex)) continue;
            auto& Face=Scene.Faces[FaceIndex];
            if (Operand(Face)==0 || ((Face.Flags&8u)!=0)!=bAllDetail ||
                Face.Vertices.Contains(Vertex)) continue;
            bool bInserted=false;
            for (int32 Index=0;Index<Face.Vertices.Num();++Index)
            {
                const int32 Start=Face.Vertices[Index];
                const int32 End=Face.Vertices[(Index+1)%Face.Vertices.Num()];
                if ((Start==A && End==B) || (Start==B && End==A))
                {
                    Face.Vertices.Insert(Vertex,Index+1);
                    ++Index;
                    bInserted=true;
                }
            }
            if (bInserted) Incidence[Vertex].AddUnique(FaceIndex);
        }
    }

    // 534120: output0 follows Low->High, output1 High->Low. The return edge
    // includes sorted shared records in the opposite direction for each child.
    bool SplitFace(int32 FaceIndex, int32 LowIndex, int32 HighIndex,
        const TArray<int32>& Ordered, const TArray<FIntersectionRecord>& Records,
        int32& First, int32& Second)
    {
        First=Second=INDEX_NONE;
        const auto Original=Scene.Faces[FaceIndex];
        const int32 Low=Records[Ordered[LowIndex]].Vertex;
        const int32 High=Records[Ordered[HighIndex]].Vertex;
        const int32 LowCorner=Original.Vertices.IndexOfByKey(Low);
        if (LowCorner==INDEX_NONE) return false;
        const int32 Count=Original.Vertices.Num();
        if (Original.Vertices[(LowCorner+1)%Count]==High ||
            Original.Vertices[(LowCorner+Count-1)%Count]==High) return false;
        const int32 HighCorner=Original.Vertices.IndexOfByKey(High);
        if (HighCorner==INDEX_NONE) return false;
        TArray<int32> Ring0, Ring1;
        for (int32 Corner=LowCorner;;Corner=(Corner+1)%Count)
        {
            Ring0.Add(Original.Vertices[Corner]);
            if (Corner==HighCorner) break;
        }
        for (int32 Index=HighIndex-1;Index>LowIndex;--Index)
        {
            const int32 Vertex=Records[Ordered[Index]].Vertex;
            if (!Ring0.Contains(Vertex)) Ring0.Add(Vertex);
        }
        for (int32 Corner=HighCorner;;Corner=(Corner+1)%Count)
        {
            Ring1.Add(Original.Vertices[Corner]);
            if (Corner==LowCorner) break;
        }
        for (int32 Index=LowIndex+1;Index<HighIndex;++Index)
        {
            const int32 Vertex=Records[Ordered[Index]].Vertex;
            if (!Ring1.Contains(Vertex)) Ring1.Add(Vertex);
        }
        First=AddFace(Original,Ring0);
        Second=AddFace(Original,Ring1);
        return true;
    }

    // 52CDD0 preserves each pending pair's stack position. It also changes
    // the pair to(child,other), regardless of which old slot held the parent.
    void RefreshPairs(int32 Original, const TArray<int32>& Children)
    {
        for (int32 Index=Pairs.Num()-1;Index>=0;--Index)
        {
            const auto Pair=Pairs[Index];
            const int32 Other=Pair.First==Original ? Pair.Second :
                Pair.Second==Original ? Pair.First : INDEX_NONE;
            if (Other==INDEX_NONE) continue;
            bool bReused=false;
            for (int32 Child:Children)
            {
                if (!Active(Child) || !FaceOverlap(Scene.Faces[Child],Scene.Faces[Other])) continue;
                const FCandidatePair Replacement{Child,Other};
                if (!bReused)
                {
                    Pairs[Index]=Replacement;
                    bReused=true;
                }
                else
                {
                    Pairs.Insert(Replacement,Index);
                }
            }
            if (!bReused) Pairs.RemoveAt(Index);
        }
    }

    bool SplitPair(const FCandidatePair& Pair)
    {
        if (!Active(Pair.First) || !Active(Pair.Second))
            return Fail(TEXT("Native liquid candidate references an inactive face."));
        const auto A=Scene.Faces[Pair.First], B=Scene.Faces[Pair.Second];
        FIntersectionLine Line;
        if (!BuildIntersectionLine(A,B,Line)) return true;
        if (Line.Point.ContainsNaN() || Line.Direction.ContainsNaN())
            return Fail(TEXT("Native liquid plane intersection is non-finite."));
        TArray<FIntersectionRecord> Records;
        FIntersectionInterval IA, IB;
        if (!Collect(Pair.First,B,Line,Records,IA)) return false;
        if (IA.Classification<=1) return true;
        if (!Collect(Pair.Second,A,Line,Records,IB)) return false;
        if (IB.Classification<=1) return true;
        if (IA.Minimum==INDEX_NONE || IA.Maximum==INDEX_NONE ||
            IB.Minimum==INDEX_NONE || IB.Maximum==INDEX_NONE)
            return Fail(TEXT("Native liquid finite interval lacks an endpoint."));
        if (!(Records[IA.Maximum].Parameter>double(Records[IB.Minimum].Parameter)-Epsilon &&
              Records[IA.Minimum].Parameter<double(Records[IB.Maximum].Parameter)+Epsilon)) return true;
        int32 Ends[]={IA.Minimum,IA.Maximum,IB.Minimum,IB.Maximum};
        for (int32 I=0;I<3;++I)
            for (int32 J=I;J<4;++J)
                if (Records[Ends[J]].Parameter<Records[Ends[I]].Parameter) Swap(Ends[I],Ends[J]);
        const float CommonLength=Records[Ends[2]].Parameter-Records[Ends[1]].Parameter;
        if (CommonLength<Epsilon)
        {
            Scene.Faces[Pair.First].Flags|=TouchMask;
            Scene.Faces[Pair.Second].Flags|=TouchMask;
            return true;
        }
        for (auto& Record:Records)
        {
            if (Record.EdgeEnd==INDEX_NONE) continue;
            const int32 Vertex=AddVertex(Record.Position);
            PropagateSplitVertex(Record.Vertex,Record.EdgeEnd,Vertex);
            Record.Vertex=Vertex;
            Record.EdgeEnd=INDEX_NONE;
        }
        TArray<int32> Ordered;
        for (int32 Index=0;Index<Records.Num();++Index) Ordered.Add(Index);
        // Preserve RF's strict-less swap order rather than impose a new
        // coordinate/identity tie sort on coincident records.
        for (int32 I=0;I<Ordered.Num()-1;++I)
            for (int32 J=I;J<Ordered.Num();++J)
                if (Records[Ordered[J]].Parameter<Records[Ordered[I]].Parameter) Swap(Ordered[I],Ordered[J]);
        for (int32 I=0;I<Ordered.Num()-1;++I)
            for (int32 J=I+1;J<Ordered.Num();++J)
                if (Records[Ordered[I]].Vertex==Records[Ordered[J]].Vertex)
                {
                    Ordered.RemoveAt(J);
                    // Native advances J after removal; retain that traversal.
                }
        const auto FindRecord=[&](int32 RecordIndex) -> int32
        {
            for (int32 Index=0;Index<Ordered.Num();++Index)
                if (Records[Ordered[Index]].Vertex==Records[RecordIndex].Vertex) return Index;
            return INDEX_NONE;
        };
        TArray<int32> Touched;
        const int32 Faces[]={Pair.First,Pair.Second};
        const FIntersectionInterval Intervals[]={IA,IB};
        for (int32 Side=0;Side<2;++Side)
        {
            const int32 FaceIndex=Faces[Side];
            const auto Interval=Intervals[Side];
            if (Interval.Classification==3 && Operand(Scene.Faces[FaceIndex])!=0)
            {
                const int32 Low=FindRecord(Interval.Minimum), High=FindRecord(Interval.Maximum);
                if (Low==INDEX_NONE || High==INDEX_NONE || Low>High)
                    return Fail(TEXT("Native liquid sorted interval lost endpoint identity."));
                int32 First, Second;
                if (SplitFace(FaceIndex,Low,High,Ordered,Records,First,Second))
                {
                    TArray<int32> Children;
                    if (First!=INDEX_NONE) Children.Add(First);
                    if (Second!=INDEX_NONE) Children.Add(Second);
                    Touched.Append(Children);
                    RefreshPairs(FaceIndex,Children);
                    RemoveFace(FaceIndex);
                }
                else
                {
                    Touched.Add(FaceIndex);
                }
            }
            else
            {
                Touched.Add(FaceIndex);
            }
        }
        for (int32 FaceIndex:Touched)
        {
            Scene.Faces[FaceIndex].Flags|=TouchMask;
            SetFaceClass(Scene.Faces[FaceIndex],0);
        }
        return true;
    }

    bool SplitOversizedFace(int32 FaceIndex)
    {
        // 534F50 chooses a diagonal from the longest projected collinear
        // run, otherwise index0 and count/2; it does not triangulate the loop.
        const auto Face=Scene.Faces[FaceIndex];
        const FVector3f Abs=Face.Normal.GetAbs();
        const int32 Drop=Abs.Z>=Abs.X && Abs.Z>=Abs.Y ? 2 : Abs.Y>=Abs.X ? 1 : 0;
        constexpr int32 Axes[3][2]={{2,1},{0,2},{1,0}};
        const int32 X=Axes[Drop][Face.Normal[Drop]>0.0f ? 0 : 1];
        const int32 Y=Axes[Drop][Face.Normal[Drop]>0.0f ? 1 : 0];
        int32 RunStart=INDEX_NONE, RunLength=INDEX_NONE;
        int32 BestStart=INDEX_NONE, BestLength=INDEX_NONE;
        const int32 Count=Face.Vertices.Num();
        for (int32 Index=0;Index<Count;++Index)
        {
            const auto& Previous=Scene.Vertices[Face.Vertices[(Index+Count-1)%Count]];
            const auto& Current=Scene.Vertices[Face.Vertices[Index]];
            const auto& Next=Scene.Vertices[Face.Vertices[(Index+1)%Count]];
            const float NextX=Next[X]-Previous[X], NextY=Next[Y]-Previous[Y];
            const float CurrentX=Current[X]-Previous[X], CurrentY=Current[Y]-Previous[Y];
            const float Area=static_cast<float>(double(NextX)*CurrentY-double(CurrentX)*NextY);
            if (Area>=-Epsilon && Area<=Epsilon)
            {
                if (RunStart>=0)
                {
                    if (++RunLength>BestLength)
                    {
                        BestStart=RunStart;
                        BestLength=RunLength;
                    }
                }
                else
                {
                    RunStart=Index;
                    RunLength=1;
                }
            }
            else if (RunStart>=0)
            {
                RunStart=INDEX_NONE;
            }
        }
        const int32 FirstCorner=BestLength<=0 ? 0 : (BestStart+BestLength/2)%Count;
        const int32 SecondCorner=BestLength<=0 ? Count/2 :
            (BestLength+BestStart+(Count-BestLength)/2)%Count;
        TArray<FIntersectionRecord> Records;
        FIntersectionRecord A, B;
        A.Vertex=Face.Vertices[FirstCorner];
        B.Vertex=Face.Vertices[SecondCorner];
        Records.Add(A); Records.Add(B);
        const TArray<int32> Ordered{0,1};
        int32 First, Second;
        if (!SplitFace(FaceIndex,0,1,Ordered,Records,First,Second))
            return Fail(TEXT("Native liquid oversized-face diagonal cannot be represented."));
        RemoveFace(FaceIndex);
        return true;
    }

    bool CleanupList(bool bBackup)
    {
        // 52ACE0 saves the original next link before appending children.
        // In particular, children of the last visited face are not revisited.
        TArray<int32>& List=bBackup ? Backup : Scene.GlobalFaces;
        int32 Current=List.IsEmpty() ? INDEX_NONE : List[0];
        while (Current!=INDEX_NONE)
        {
            const int32 Position=List.IndexOfByKey(Current);
            if (Position==INDEX_NONE || !Active(Current))
                return Fail(TEXT("Native liquid cleanup lost ordered face membership."));
            const int32 Next=Position+1<List.Num() ? List[Position+1] : INDEX_NONE;
            if (Scene.Faces[Current].Vertices.Num()>16 && !SplitOversizedFace(Current)) return false;
            Current=Next;
        }
        return true;
    }

    int32 Classify(int32 SourceIndex, int32 RoomIndex)
    {
        // 532310 uses the selected room list, source-face owner and ORIGINAL
        // source normal at each restart. This differs from null-owner Airlock.
        const auto Source=Scene.Faces[SourceIndex];
        FVector3f Centroid(0.0f);
        for (int32 Vertex:Source.Vertices) Centroid+=Scene.Vertices[Vertex];
        Centroid*=1.0f/static_cast<float>(Source.Vertices.Num());
        const auto& Room=Scene.Rooms[RoomIndex];
        float Length=Room.BoundsMax.X-Room.BoundsMin.X;
        Length=static_cast<float>(double(Room.BoundsMax.Y)-Room.BoundsMin.Y+Length);
        Length=static_cast<float>(double(Room.BoundsMax.Z)-Room.BoundsMin.Z+Length);
        Length=static_cast<float>(double(Length)+Epsilon);
        float Threshold=0.97530001f;
        int32 RetryRequests=0;
        for (;;)
        {
            const FVector3f Direction=RedFactionNativePolygonMath::BuildRetryDirection(Source.Normal,Threshold);
            FVector3f SegmentEnd=Centroid+Direction*Length;
            bool bHasHit=false, bNearestFront=false, bNearestCoplanar=false;
            float NearestDistance=0.0f;
            bool bRestart=false;
            for (int32 TargetIndex:Room.Faces)
            {
                if (TargetIndex==SourceIndex || !Active(TargetIndex)) continue;
                const auto& Target=Scene.Faces[TargetIndex];
                if ((Target.Flags&12u)!=0 || !SegmentTouchesBounds(Target,Centroid,SegmentEnd)) continue;
                const float Denominator=Dot(Direction,Target.Normal);
                if (Denominator==0.0f) continue;
                const float StartDistance=PlaneDistance(Target,Centroid);
                const float Parameter=-StartDistance/Denominator;
                if (Parameter<=-Epsilon) continue;
                const float Absolute=FMath::Abs(Parameter);
                bool bFront=false, bCoplanar=false;
                if (StartDistance>Epsilon) bFront=true;
                else if (StartDistance>=-Epsilon)
                {
                    int32 Front=0, On=0, Back=0;
                    for (int32 Vertex:Source.Vertices)
                    {
                        const int32 Class=PlaneClass(Target,Scene.Vertices[Vertex]);
                        Front+=Class==1; On+=Class==2; Back+=Class==3;
                    }
                    bCoplanar=On==Source.Vertices.Num();
                    bFront=bCoplanar ? Dot(Source.Normal,Target.Normal)<0.0f : Front>Back;
                }
                bool bReplace=!bHasHit;
                if (bHasHit && Absolute<=double(NearestDistance)+Epsilon)
                {
                    if (Absolute<double(NearestDistance)-Epsilon) bReplace=true;
                    else if (bNearestFront!=bFront) bReplace=bFront;
                    else bReplace=Absolute<NearestDistance;
                }
                if (!bReplace) continue;
                const FVector3f Hit=Centroid+Direction*Parameter;
                TArray<FVector3f,TInlineAllocator<16>> Ring;
                Positions(TargetIndex,Ring);
                if (!RedFactionNativePolygonMath::ContainsProjectedPoint(
                        MakeArrayView(Ring),Target.Normal,Hit)) continue;
                if (Parameter>Epsilon && RedFactionNativePolygonMath::IsPointNearBoundary(MakeArrayView(Ring),Hit))
                {
                    if (++RetryRequests<16)
                    {
                        if (Threshold>-1.0f)
                        {
                            Threshold=static_cast<float>(double(Threshold)-0.1357900053262711);
                            if (Threshold<-1.0f) Threshold=-1.0f;
                        }
                        bRestart=true;
                        break;
                    }
                    continue;
                }
                bHasHit=true;
                NearestDistance=Absolute;
                bNearestFront=bFront;
                bNearestCoplanar=bCoplanar;
                SegmentEnd=Hit;
            }
            if (bRestart) continue;
            if (!bHasHit) return 2;
            if (bNearestCoplanar) return bNearestFront ? 4 : 3;
            return bNearestFront ? 1 : 2;
        }
    }

    bool BuildQuad(int32 RoomIndex, int32& OutFace)
    {
        const auto Room=Scene.Rooms[RoomIndex];
        const float Height=Room.BoundsMin.Y+Room.LiquidDepth;
        if (Room.BoundsMin.ContainsNaN() || Room.BoundsMax.ContainsNaN() ||
            !FMath::IsFinite(Height))
            return Fail(TEXT("Native liquid room bounds or depth are non-finite."));
        TArray<int32> Ring;
        Ring.Add(AddVertex(FVector3f(Room.BoundsMin.X,Height,Room.BoundsMax.Z)));
        Ring.Add(AddVertex(FVector3f(Room.BoundsMax.X,Height,Room.BoundsMax.Z)));
        Ring.Add(AddVertex(FVector3f(Room.BoundsMax.X,Height,Room.BoundsMin.Z)));
        Ring.Add(AddVertex(FVector3f(Room.BoundsMin.X,Height,Room.BoundsMin.Z)));
        // 5308E0's null-plane Newell/centroid construction, including float
        // accumulation and scalar-return stores; no first-triangle substitute.
        FVector3f Newell(0.0f), Sum(0.0f);
        for (int32 Index=0;Index<Ring.Num();++Index)
        {
            const auto& A=Scene.Vertices[Ring[Index]];
            const auto& B=Scene.Vertices[Ring[(Index+1)%Ring.Num()]];
            Newell.X=static_cast<float>((double(A.Y)-B.Y)*(double(A.Z)+B.Z)+Newell.X);
            Newell.Y=static_cast<float>((double(A.Z)-B.Z)*(double(A.X)+B.X)+Newell.Y);
            Newell.Z=static_cast<float>((double(A.X)-B.X)*(double(A.Y)+B.Y)+Newell.Z);
            Sum+=A;
        }
        const float LengthSquared=Dot(Newell,Newell);
        const float Length=FMath::Sqrt(LengthSquared);
        if (!FMath::IsFinite(Length) || Length==0.0f)
            return Fail(TEXT("Native liquid quad has degenerate geometry."));
        const float InverseLength=1.0f/Length;
        FRedFactionNativeGeometryFace Quad;
        Quad.Normal=Newell*InverseLength;
        Quad.Distance=static_cast<float>(-DotWide(Sum,Newell)*InverseLength/Ring.Num());
        Quad.Flags=0x144u|OperandMask;
        Quad.bGeneratedLiquid=true;
        OutFace=AddFace(Quad,Ring);
        return OutFace!=INDEX_NONE ||
            Fail(TEXT("Native liquid quad failed whole-loop geometry admission."));
    }

    void FinalizeWorldBounds()
    {
        // 519E60 includes the current vertex pool, even vertices just made
        // unused by removing the prior liquid. Stage6 removes those later.
        if (Scene.Vertices.IsEmpty()) return;
        Scene.BoundsMin=Scene.BoundsMax=Scene.Vertices[0];
        for (int32 Index=1;Index<Scene.Vertices.Num();++Index)
        {
            Scene.BoundsMin=Scene.BoundsMin.ComponentMin(Scene.Vertices[Index]);
            Scene.BoundsMax=Scene.BoundsMax.ComponentMax(Scene.Vertices[Index]);
        }
        Scene.BoundsMin-=FVector3f(Epsilon);
        Scene.BoundsMax+=FVector3f(Epsilon);
    }

    void CompactUnusedVertices()
    {
        // 52E750 removes zero-incidence vertices. Indices are remapped
        // bijectively; distinct coincident vertices never coalesce.
        TArray<int32> Remap;
        Remap.Init(INDEX_NONE,Scene.Vertices.Num());
        for (int32 FaceIndex:Scene.GlobalFaces)
            for (int32 Vertex:Scene.Faces[FaceIndex].Vertices) Remap[Vertex]=0;
        TArray<FVector3f> Surviving;
        for (int32 Index=0;Index<Remap.Num();++Index)
            if (Remap[Index]!=INDEX_NONE) Remap[Index]=Surviving.Add(Scene.Vertices[Index]);
        for (auto& Face:Scene.Faces)
            if (Face.bActive)
                for (int32& Vertex:Face.Vertices) Vertex=Remap[Vertex];
        Scene.Vertices=MoveTemp(Surviving);
        RebuildIncidence();
    }

    bool RebuildRoom(int32 RoomIndex)
    {
        if (Scene.Rooms[RoomIndex].bLiquid)
        {
            const TArray<int32> OldFaces=Scene.Rooms[RoomIndex].Faces;
            for (int32 FaceIndex:OldFaces)
                if (Active(FaceIndex) && (Scene.Faces[FaceIndex].Flags&4u)!=0) RemoveFace(FaceIndex);
        }
        if (Scene.Rooms[RoomIndex].LiquidDepth<=0.0f) Scene.Rooms[RoomIndex].bLiquid=false;
        if (!Scene.Rooms[RoomIndex].bLiquid) return true;
        FinalizeWorldBounds();
        const FVector3f WorldMin=Scene.BoundsMin, WorldMax=Scene.BoundsMax;
        for (int32 FaceIndex:Scene.GlobalFaces)
        {
            auto& Face=Scene.Faces[FaceIndex];
            Face.Flags&=~(OperandMask|TouchMask|ClassMask);
            if (Face.RoomIndex!=INDEX_NONE)
            {
                if (Scene.Rooms[Face.RoomIndex].bDetail) Face.Flags|=8u;
                else Face.Flags&=~8u;
            }
        }
        int32 Cutter;
        if (!BuildQuad(RoomIndex,Cutter)) return false;
        const FVector3f CutterMin=Scene.Faces[Cutter].BoundsMin;
        const FVector3f CutterMax=Scene.Faces[Cutter].BoundsMax;
        Backup=MoveTemp(Scene.GlobalFaces);
        Scene.GlobalFaces.Reset();
        const TArray<int32> Original=Backup;
        TArray<int32> WorldCandidates, CutterCandidates;
        for (int32 FaceIndex:Original)
        {
            auto& Face=Scene.Faces[FaceIndex];
            const bool bCutter=Operand(Face)!=0;
            if (!BoundsOverlap(Face.BoundsMin,Face.BoundsMax,
                    bCutter ? WorldMin : CutterMin,bCutter ? WorldMax : CutterMax))
                SetFaceClass(Face,2);
            if (!bCutter && FaceClass(Face)==2) continue;
            if (!TerrainEligible(Face) && (Face.Flags&4u)==0) continue;
            (bCutter ? CutterCandidates : WorldCandidates).Add(FaceIndex);
            Backup.RemoveSingle(FaceIndex);
            Scene.GlobalFaces.Add(FaceIndex);
        }
        Pairs.Reset();
        for (int32 World:WorldCandidates)
            for (int32 Liquid:CutterCandidates)
                if (FaceOverlap(Scene.Faces[World],Scene.Faces[Liquid]))
                    Pairs.Add(FCandidatePair{World,Liquid});
        // 52B9A0 appends to tail and52BE50 pops that same tail: LIFO.
        while (!Pairs.IsEmpty())
        {
            const FCandidatePair Pair=Pairs.Last();
            Pairs.RemoveAt(Pairs.Num()-1);
            if (!SplitPair(Pair)) return false;
        }
        if (!CleanupList(false) || !CleanupList(true)) return false;
        for (int32 FaceIndex:Scene.GlobalFaces)
            if (Operand(Scene.Faces[FaceIndex])==0) SetFaceClass(Scene.Faces[FaceIndex],1);
        for (int32 FaceIndex:Scene.GlobalFaces)
            if (Operand(Scene.Faces[FaceIndex])!=0 && FaceClass(Scene.Faces[FaceIndex])==0)
                SetFaceClass(Scene.Faces[FaceIndex],Classify(FaceIndex,RoomIndex));
        const TArray<int32> Classified=Scene.GlobalFaces;
        for (int32 FaceIndex:Classified)
        {
            const auto& Face=Scene.Faces[FaceIndex];
            const int32 Class=FaceClass(Face);
            if (Operand(Face)!=0 && Class>=2 && Class<=4) RemoveFace(FaceIndex);
            else if (Class>=1 && Class<=4 && Face.RoomIndex==INDEX_NONE)
                AttachRedFactionNativeGeometryFace(Scene,FaceIndex,RoomIndex);
        }
        // 5357B0 changes only primary UVs, absent from this contact-only scene.
        // 534840/5346B0 reverse the full corner sequence and the copied plane.
        const TArray<int32> Survivors=Scene.GlobalFaces;
        for (int32 FaceIndex:Survivors)
        {
            if (Operand(Scene.Faces[FaceIndex])==0) continue;
            auto Reverse=Scene.Faces[FaceIndex];
            Reverse.Normal=-Reverse.Normal;
            Reverse.Distance=-Reverse.Distance;
            TArray<int32> Ring=Reverse.Vertices;
            for (int32 Index=0;Index<Ring.Num()/2;++Index) Swap(Ring[Index],Ring[Ring.Num()-Index-1]);
            const int32 Clone=AddFace(Reverse,Ring);
            if (Clone==INDEX_NONE)
                return Fail(TEXT("Native liquid reverse clone failed geometry admission."));
            Scene.GlobalFaces.RemoveSingle(Clone);
            Scene.GlobalFaces.Insert(Clone,0);
        }
        Backup.Append(Scene.GlobalFaces);
        Scene.GlobalFaces=MoveTemp(Backup);
        Backup.Reset();
        CompactUnusedVertices();
        return true;
    }
};
}
}

bool RebuildRedFactionNativeGeometryLiquids(
    FRedFactionNativeGeometryScene& Scene, FString& OutError)
{
    OutError.Reset();
    FRedFactionNativeGeometryScene Staged=Scene;
    RedFactionNativeGeometryLiquidPrivate::FMode6Builder Builder(Staged,OutError);
    if (!Builder.Validate())
    {
        OutError=TEXT("Native liquid builder received invalid retained face geometry.");
        return false;
    }
    // 477370 visits ordinary world+156 rooms in order.515FD0 that follows
    // each native call initializes pressure and does not rebuild geometry.
    for (int32 RoomIndex=0;RoomIndex<Staged.Rooms.Num();++RoomIndex)
        if (!Staged.Rooms[RoomIndex].bDetail && !Builder.RebuildRoom(RoomIndex)) return false;
    if (!Builder.Validate())
    {
        OutError=TEXT("Native liquid publication failed retained geometry validation.");
        return false;
    }
    Scene=MoveTemp(Staged);
    return true;
}
