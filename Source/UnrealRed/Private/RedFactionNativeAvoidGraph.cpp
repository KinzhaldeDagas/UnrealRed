#include "RedFactionNativeAvoidGraph.h"
#include "RedFactionNativeDirectedRoute.h"

ERedFactionOriginalAIRouteResult FRedFactionNativeAvoidGraph::Search(
    FRedFactionOriginalAINavigationScene& Scene,const FVector3f& Start,const FVector3f& Avoid,
    float Radius,float Height,int32 FirstHint,int32 SecondHint,float Threshold,
    TFunctionRef<bool(const FVector3f&,const FVector3f&,float,bool&)> Clearance,
    TArray<FVector3f>& Out,float& Cost, TArray<int32>* NodeIds)
{
    using E=ERedFactionOriginalAIRouteResult;
    if (NodeIds) NodeIds->Reset();
    Out.Reset(); //519040 clears output count, but preserves old cost on failure.
    if(!Scene.IsInitialized() || Start.ContainsNaN() || Avoid.ContainsNaN() ||
        !FMath::IsFinite(Radius) || !FMath::IsFinite(Height) || Radius<0 || Height<0) return E::Unavailable;
    const uint64 Init=Scene.InitializationEpoch, Scratch=++Scene.ScratchMutationEpoch;
    const auto Current=[&](){return Scene.IsInitialized() && Scene.InitializationEpoch==Init && Scene.ScratchMutationEpoch==Scratch;};
    const auto Sq=[](const FVector3f& A,const FVector3f& B)
    {const FVector3f D=A-B;return float(double(D.X)*D.X+double(D.Y)*D.Y+double(D.Z)*D.Z);};
    auto& Nodes=Scene.Nodes;
    for(auto& N:Nodes)
    {
        N.bBlocked=N.GroundExclusion || !(Radius<=N.Radius && Height<=N.Height);
        if(!N.bBlocked){N.Working=N.Original;N.Working.Y=float(double(N.Original.Y)-double(N.Height)*0.5+Height);}
    }
    TArray<int32> StartNeighbors;
    if(Nodes.IsValidIndex(FirstHint))
    {StartNeighbors.Add(FirstHint);if(Nodes.IsValidIndex(SecondHint))StartNeighbors.Add(SecondHint);}
    else
    {
        for(auto& N:Nodes){N.bExcluded=N.bBlocked;if(!N.bBlocked){N.CachedDistanceSquared=Sq(Start,N.Working);N.bExcluded=N.CachedDistanceSquared>2500.0f;}}
        for(;;)
        {
            int32 Best=INDEX_NONE;
            for(int32 I=0;I<Nodes.Num();++I)if(!Nodes[I].bExcluded && (Best==INDEX_NONE || Nodes[Best].CachedDistanceSquared>Nodes[I].CachedDistanceSquared))Best=I;
            if(Best==INDEX_NONE)return E::NoRoute;
            bool Admitted=false;
            if(!FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(Avoid,Start,Nodes[Best].Working,Threshold,Admitted))return E::Unsupported;
            if(Admitted)
            {
                const FVector3f Working=Nodes[Best].Working;bool Clear=false;
                const bool Ready=Clearance(Working,Start,Radius,Clear);
                if(!Current())return E::OwnerChanged;
                if(!Ready)return E::Unavailable;
                if(Clear){StartNeighbors.Add(Best);break;}
            }
            Nodes[Best].bExcluded=true;
        }
    }
    for(auto& N:Nodes)if(!N.bBlocked){N.CachedDistanceSquared=MAX_flt;N.SearchParent=INDEX_NONE;N.bExcluded=false;N.bSearchQueued=false;}
    // Synthetic start is closed, cost0, and not an ordinary pool node.
    constexpr int32 Synthetic=-2;
    TArray<int32> Open;Open.Add(Synthetic);
    int32 Goal=INDEX_NONE;
    while(!Open.IsEmpty())
    {
        const auto NodeCost=[&](int32 Id){return Id==Synthetic?0.0f:Nodes[Id].CachedDistanceSquared;};
        int32 Min=0;for(int32 I=1;I<Open.Num();++I)if(NodeCost(Open[Min])>NodeCost(Open[I]))Min=I;
        const int32 Id=Open[Min];Open.RemoveAt(Min,1,EAllowShrinking::No);
        const FVector3f Position=Id==Synthetic?Start:Nodes[Id].Working;
        if(Id!=Synthetic)
        {
            bool Clear=false;const bool Ready=Clearance(Position,Avoid,0,Clear);
            if(!Current())return E::OwnerChanged;
            if(!Ready)return E::Unavailable;
            if(!Clear){Goal=Id;break;}
        }
        // Never keep borrowed shared-node arrays across a provider call.
        const TArray<int32> Neighbors=Id==Synthetic?StartNeighbors:Nodes[Id].Neighbors;
        for(int32 Next:Neighbors)
        {
            if(!Nodes.IsValidIndex(Next))return E::Unsupported;
            bool Admit=false;
            if(!FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(Avoid,Position,Nodes[Next].Working,Threshold,Admit))return E::Unsupported;
            auto& N=Nodes[Next];if(!Admit || N.bBlocked || N.bExcluded)continue;
            if(!N.bSearchQueued){N.bSearchQueued=true;Open.Add(Next);}
            const float NewCost=float(double(Sq(N.Working,Position))+NodeCost(Id));
            if(N.CachedDistanceSquared>NewCost){N.CachedDistanceSquared=NewCost;N.SearchParent=Id;}
        }
    }
    if(Goal==INDEX_NONE)return E::NoRoute;
    TArray<int32> Reverse;
    for(int32 Id=Goal;Id!=Synthetic;Id=Nodes[Id].SearchParent)
    {
        if(!Nodes.IsValidIndex(Id) || Reverse.Contains(Id))return E::Unsupported;
        Reverse.Add(Id);
    }
    TArray<FVector3f> Path;Path.Add(Start);float Sum=0;
    for(int32 I=Reverse.Num()-1;I>=0;--I)
    {if(Path.Num()<4)Path.Add(Nodes[Reverse[I]].Working);Sum=float(double(Sum)+Nodes[Reverse[I]].CachedDistanceSquared);}
    if(!FMath::IsFinite(Sum))return E::Unsupported;
    if (NodeIds)
    {
        NodeIds->Add(Synthetic);
        for (int32 I = Reverse.Num()-1; I >= 0 && NodeIds->Num() < 4; --I)
            NodeIds->Add(Reverse[I]);
    }
    Out=MoveTemp(Path);Cost=Sum;return E::Following;
}
