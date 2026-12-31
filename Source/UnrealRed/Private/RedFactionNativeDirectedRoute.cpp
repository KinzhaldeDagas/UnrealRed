#include "RedFactionNativeDirectedRoute.h"
#include "RedFactionNativeDeadline.h"

namespace RedFactionNativeDirectedRoutePrivate
{
    bool Finite(const FVector3f& V) { return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z); }
    FVector3f Add(const FVector3f& A,const FVector3f& B) { return FVector3f(A.X+B.X,A.Y+B.Y,A.Z+B.Z); }
    FVector3f Sub(const FVector3f& A,const FVector3f& B) { return FVector3f(A.X-B.X,A.Y-B.Y,A.Z-B.Z); }
    FVector3f Mul(const FVector3f& V,float S) { return FVector3f(V.X*S,V.Y*S,V.Z*S); }
    float Dot(const FVector3f& A,const FVector3f& B) { return static_cast<float>(static_cast<double>(A.X)*B.X+static_cast<double>(A.Y)*B.Y+static_cast<double>(A.Z)*B.Z); }
    float Sq(const FVector3f& V) { return Dot(V,V); }
    float DistSq(const FVector3f& A,const FVector3f& B) { return Sq(Sub(A,B)); }
    float Dist(const FVector3f& A,const FVector3f& B) { return FMath::Sqrt(DistSq(A,B)); }
    FVector3f Unit(const FVector3f& V) { const float L=FMath::Sqrt(Sq(V));return L>0.0f?Mul(V,1.0f/L):FVector3f(1,0,0); }
    FVector3f UncheckedUnit(const FVector3f& V) { const float L=FMath::Sqrt(Sq(V));return Mul(V,1.0f/L); }
    FVector3f Cross(const FVector3f& A,const FVector3f& B) { return FVector3f(A.Y*B.Z-A.Z*B.Y,A.Z*B.X-A.X*B.Z,A.X*B.Y-A.Y*B.X); }
    //56CBA0: float length/reciprocal/projection stores, clamped along-distance
    //return and start+direction*projection; zero segment writes start.
    FVector3f Closest(const FVector3f& P,const FVector3f& A,const FVector3f& B,float& OutAlong)
    {
        const FVector3f Segment=Sub(B,A);const float Length=FMath::Sqrt(Sq(Segment));
        if (!(Length>0.0f)) { OutAlong=0;return A; }
        const FVector3f Direction=Mul(Segment,1.0f/Length);
        OutAlong=FMath::Clamp(Dot(Sub(P,A),Direction),0.0f,Length);
        return Add(A,Mul(Direction,OutAlong));
    }
    void Basis(const FVector3f& Direction,FVector3f (&Rows)[3])
    {
        const float Length=FMath::Sqrt(Sq(Direction));
        //55BF00 uses unchecked558EF0, distinct from unit-X normalization.
        //A zero direction produces NaNs; native ordered comparisons then take
        //the negative-Y snapped branch, which is still a finite basis.
        Rows[2]=Mul(Direction,1.0f/Length);
        constexpr float Epsilon=0.00009999999747378752f;
        if (Rows[2].X>=Epsilon || Rows[2].X<=-Epsilon || Rows[2].Z>=Epsilon || Rows[2].Z<=-Epsilon)
        { Rows[0]=UncheckedUnit(FVector3f(Rows[2].Z,0,-Rows[2].X));Rows[1]=Cross(Rows[2],Rows[0]); }
        else
        { const bool Up=Rows[2].Y>=0;Rows[0]=FVector3f(1,0,0);Rows[1]=FVector3f(0,0,Up?-1.0f:1.0f);Rows[2]=FVector3f(0,Up?1.0f:-1.0f,0); }
    }
    bool BoxContains(const FVector3f& P,const FVector3f& Centre,const FVector3f (&Rows)[3],const FVector3f& Full)
    {
        const FVector3f Relative=Sub(P,Centre);const float Dimensions[3]={Full.X,Full.Y,Full.Z};
        for(int32 Axis=0;Axis<3;++Axis){const float Local=Dot(Relative,Rows[Axis]);const float Lower=Dimensions[Axis]*-0.5f,Upper=Dimensions[Axis]*0.5f;if(Local>Upper || Local<Lower)return false;}return true;
    }
}

bool FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(const FVector3f& Avoid,
    const FVector3f& Start, const FVector3f& End, float SquaredThreshold, bool& OutAdmitted)
{
    using namespace RedFactionNativeDirectedRoutePrivate;
    OutAdmitted = false;
    if (SquaredThreshold == 0.0f) { OutAdmitted = true; return true; }
    // The endpoint adapter supports finite source coordinates and finite
    // intermediate lengths, rather than treating an unavailable domain as a
    // known native rejection. The final unordered threshold comparison is kept.
    if (!Finite(Avoid) || !Finite(Start) || !Finite(End) ||
        !FMath::IsFinite(DistSq(End,Start))) return false;
    float Along = 0;
    const FVector3f Point = Closest(Avoid,Start,End,Along);
    if (!Finite(Point)) return false;
    if (Point.X == Start.X && Point.Y == Start.Y && Point.Z == Start.Z)
    { OutAdmitted = true; return true; }
    const float Squared = DistSq(Avoid,Point);
    OutAdmitted = !(SquaredThreshold > Squared); // Native unordered admits.
    return true;
}

FRedFactionNativeDirectedRoute::FNode* FRedFactionNativeDirectedRoute::Node(FRedFactionOriginalAIRoute& R,int32 Id)
{
    return R.ResolveNode(Id);
}
int32 FRedFactionNativeDirectedRoute::Classify(FNode& N,const FVector3f& P,float Radius,float Height)
{
    using namespace RedFactionNativeDirectedRoutePrivate;
    const float Half=static_cast<float>(static_cast<double>(N.Height)*0.5);
    N.Working=N.Original;N.Working.Y=static_cast<float>(static_cast<double>(N.Original.Y)-Half+static_cast<double>(Height)*0.5);
    N.CachedDistanceSquared=DistSq(P,N.Working);
    if(P.Y>static_cast<double>(N.Original.Y)+Half || P.Y<static_cast<double>(N.Original.Y)-Half)return 2;
    const float NR=N.Radius*N.Radius,AR=Radius*Radius;FVector3f Horizontal=N.Original;Horizontal.Y=P.Y;const float D=DistSq(P,Horizontal);
    if(D<static_cast<double>(NR)-AR)return 0;
    return D>=static_cast<double>(NR)+AR?2:1;
}
int32 FRedFactionNativeDirectedRoute::Corridor(const FNode& A,const FNode& B,const FVector3f& P,float Radius,float& OutSquared)
{
    using namespace RedFactionNativeDirectedRoutePrivate;
    const FVector3f Centre=Mul(Add(A.Original,B.Original),0.5f);FVector3f Rows[3];Basis(Sub(A.Original,B.Original),Rows);
    const float R=FMath::Min(A.Radius,B.Radius);FVector3f Full(static_cast<float>(static_cast<double>(R)*2-static_cast<double>(Radius)*2),FMath::Min(A.Height,B.Height),Dist(A.Original,B.Original));
    if(BoxContains(P,Centre,Rows,Full))return 0;
    Full.X=static_cast<float>(static_cast<double>(Radius)*4+Full.X);
    if(!BoxContains(P,Centre,Rows,Full))return 2;
    float Along=0;const FVector3f Point=Closest(P,A.Original,B.Original,Along);OutSquared=DistSq(P,Point);return 1;
}
bool FRedFactionNativeDirectedRoute::TraceParents(FRedFactionOriginalAIRoute& R,int32 Goal,float& OutCost,FString& OutError)
{
    TArray<int32> Reverse;int32 Id=Goal;
    while(Id!=INDEX_NONE)
    {
        if(Reverse.Contains(Id) || Reverse.Num()>R.NavigationScene->Nodes.Num()+2)
        { OutError=TEXT("The native directed parent chain exceeds its supported acyclic storage domain.");return false; }
        FNode* N=Node(R,Id);if(!N){OutError=TEXT("The native directed parent chain contains an unavailable node identity.");return false;}
        Reverse.Add(Id);if(Id==StartNode)break;Id=N->SearchParent;
    }
    if(Reverse.IsEmpty() || Reverse.Last()!=StartNode){OutError=TEXT("The native directed parent chain does not reach its synthetic start.");return false;}
    R.Path.Reset();float Sum=0;
    for(int32 I=Reverse.Num()-1;I>=0;--I)
    {
        //518BA0 retains FIRST FOUR nodes while518B20 continues recursing and
        //summing every cumulative cost through a float return at each level.
        if(R.Path.Num()<4)R.Path.Add(Reverse[I]);
        if(Reverse[I]!=StartNode)Sum=static_cast<float>(static_cast<double>(Sum)+Node(R,Reverse[I])->CachedDistanceSquared);
    }
    OutCost=Sum;
    if(!FMath::IsFinite(OutCost)){OutError=TEXT("The native directed cumulative cost exceeds the supported finite value domain.");return false;}
    return true;
}

struct FRedFactionNativeDirectedRouteBuildContinuation
{
    using FNode=FRedFactionOriginalAINavigationScene::FNode;
    enum class EStep:uint8 { Owner,Cleanup,Inputs,ShortcutPosition,Body,Range,Scene,Endpoint,PointCandidate,
        AdjustEndpoint,TargetShape,Direct,StartSetup,StartCandidate,SearchSetup,Search,SearchClearance,
        SearchExpand,SearchFinish,ArmWait,Reference,Complete,Revoked };
    FRedFactionOriginalAIRoute* Route=nullptr;
    uint64 Epoch=0,Owner=0,SceneEpoch=0,Scratch=0;
    bool bOwnerCaptured=false,bHasScene=false,bReady=false,bBool=false,bShortcut=false,bAdvancing=false;
    EStep Step=EStep::Owner;
    FVector3f Destination=FVector3f::ZeroVector,Vector=FVector3f::ZeroVector;
    FRedFactionOriginalAIRouteBody Body;
    FRedFactionNativeDirectedRouteInputs Inputs;
    float AttackRange=0,TargetRadius=0,TargetHeight=0;
    int32 Now=0,EndFirst=INDEX_NONE,EndSecond=INDEX_NONE,Candidate=INDEX_NONE,SearchId=INDEX_NONE,Goal=INDEX_NONE;
    bool bEndpointInside=false;
    float Best=MAX_flt;
    TSharedPtr<FRedFactionOriginalAINavigationScene> Scene;
    TArray<FNode> Nodes;
    TArray<int32> Open;
    FRedFactionNativeDirectedRouteResult Result;
    bool PureCurrent() const
    {
        return Route && Route->PendingDirectedBuild.Get()==this && Route->MutationEpoch==Epoch &&
            (!bOwnerCaptured || Route->BoundOwner==Owner) &&
            (!bHasScene || (Route->IsInitialized() && Route->NavigationScene.Get()==Scene.Get() &&
                Scene->InitializationEpoch==SceneEpoch && Scene->ScratchMutationEpoch==Scratch && (Step==EStep::Complete || Scene->Nodes.Num()==Nodes.Num())));
    }
    FNode* Node(int32 Id)
    {
        if(Id==-2)return &Route->Start;if(Id==-3)return &Route->End;
        return Nodes.IsValidIndex(Id)?&Nodes[Id]:nullptr;
    }
    void PublishScratch()
    {
        if(!bHasScene || !PureCurrent())return;
        //The temporary endpoint adjacency belongs to this calculation frame.
        //Only native scratch values are published; a host suspension must not
        //leave another actor's graph with an attached synthetic endpoint.
        for(int32 I=0;I<Nodes.Num();++I)
        {
            auto& To=Scene->Nodes[I];const auto& From=Nodes[I];
            To.Working=From.Working;To.CachedDistanceSquared=From.CachedDistanceSquared;
            To.bBlocked=From.bBlocked;To.bExcluded=From.bExcluded;
            To.SearchParent=From.SearchParent;To.bSearchQueued=From.bSearchQueued;
        }
    }
};

FRedFactionNativeDirectedRouteResult FRedFactionNativeDirectedRoute::Build(FRedFactionOriginalAIRoute& R,
    IRedFactionNativeDirectedRouteBackend& B,const FVector3f& Destination)
{
    FRedFactionNativeDirectedRouteBuildTicket Ticket;
    return BeginBuild(R,B,Destination,Ticket);
}

FRedFactionNativeDirectedRouteResult FRedFactionNativeDirectedRoute::BeginBuild(FRedFactionOriginalAIRoute& R,
    IRedFactionNativeDirectedRouteBackend& B,const FVector3f& Destination,FRedFactionNativeDirectedRouteBuildTicket& OutTicket)
{
    return BeginBuildInternal(R,B,Destination,OutTicket,false);
}

FRedFactionNativeDirectedRouteResult FRedFactionNativeDirectedRoute::BeginBuildInternal(FRedFactionOriginalAIRoute& R,
    IRedFactionNativeDirectedRouteBackend& B,const FVector3f& Destination,FRedFactionNativeDirectedRouteBuildTicket& OutTicket,
    const bool PreserveUpdate)
{
    if(!PreserveUpdate)R.PendingDirectedUpdate.Reset();
    auto Frame=MakeShared<FRedFactionNativeDirectedRouteBuildContinuation>();
    Frame->Route=&R;Frame->Destination=Destination;Frame->Epoch=++R.MutationEpoch;
    R.PendingDirectedBuild=Frame;R.bHostOperationInterrupted=true;R.bDirectedSyntheticSceneIndependent=false;
    FRedFactionNativeDirectedRouteBuildTicket Ticket;Ticket.Request=Frame;
    OutTicket=Ticket;
    return ContinueBuild(R,B,Ticket);
}

FRedFactionNativeDirectedRouteResult FRedFactionNativeDirectedRoute::ContinueBuild(FRedFactionOriginalAIRoute& R,
    IRedFactionNativeDirectedRouteBackend& B,const FRedFactionNativeDirectedRouteBuildTicket& Ticket)
{
    using namespace RedFactionNativeDirectedRoutePrivate;
    using FFrame=FRedFactionNativeDirectedRouteBuildContinuation;
    using EStep=FFrame::EStep;
    const auto Held=R.PendingDirectedBuild;
    if(!Held || Ticket.Request.Get()!=Held.Get() || Held->Route!=&R)
    {FRedFactionNativeDirectedRouteResult Changed;Changed.Status=ERedFactionOriginalAIRouteResult::OwnerChanged;Changed.Diagnostic=TEXT("The directed build ticket no longer owns this route request.");return Changed;}
    auto& F=*Held;
    if(F.bAdvancing){auto Busy=F.Result;Busy.Status=ERedFactionOriginalAIRouteResult::Unavailable;Busy.Diagnostic=TEXT("The directed build is already advancing.");return Busy;}
    struct FAdvanceGuard{bool& Value;explicit FAdvanceGuard(bool& In):Value(In){Value=true;}~FAdvanceGuard(){Value=false;}} Guard(F.bAdvancing);
    const auto Phase=[&](ERedFactionNativeDirectedRoutePhase P){F.Result.CompletedPhases|=static_cast<uint32>(P);};
    const auto Check=[&]()
    {
        if(!F.PureCurrent())return ERedFactionOriginalAIRouteResult::OwnerChanged;
        const auto Status=F.bOwnerCaptured?B.CheckDirectedOwner(F.Owner):ERedFactionOriginalAIRouteResult::Following;
        return F.PureCurrent()?Status:ERedFactionOriginalAIRouteResult::OwnerChanged;
    };
    const auto Yield=[&](ERedFactionOriginalAIRouteResult Status,const TCHAR* Error)
    {
        //A later query cannot poison an already committed terminal value.
        //Temporary availability affects this read, not its completed effects.
        if(F.Step==EStep::Complete)
        {auto Query=F.Result;Query.Status=Status;Query.Diagnostic=Error;return Query;}
        F.Result.Status=Status;
        if(F.Result.Diagnostic.IsEmpty())F.Result.Diagnostic=Error;
        if(Status==ERedFactionOriginalAIRouteResult::OwnerChanged)F.Step=EStep::Revoked;
        if(F.PureCurrent())R.bHostOperationInterrupted=true;
        return F.Result;
    };
    const auto Advance=[&](EStep Step){F.Step=Step;F.bReady=false;};
    const auto Finish=[&](bool Accepted)
    {
        F.PublishScratch();F.Result.Status=Accepted?ERedFactionOriginalAIRouteResult::Following:ERedFactionOriginalAIRouteResult::NoRoute;
        F.Result.bNativeResultKnown=true;F.Result.bNativeAccepted=Accepted;F.Result.bEffectsComplete=true;
        F.Result.Diagnostic.Reset();F.Step=EStep::Complete;R.bHostOperationInterrupted=false;
        F.Nodes.Empty();F.Open.Empty();return F.Result;
    };
    if(F.Step==EStep::Revoked)return F.Result;
    auto Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The directed request owner or retained scene lease is unavailable."));
    if(F.Step==EStep::Complete)return F.Result;
    F.Result.Diagnostic.Reset();
    //A ready callback value is retained BEFORE checking subsequent availability.
    //Resume consumes it once; it never replays a completed provider call.
    for(;;)
    {
        switch(F.Step)
        {
        case EStep::Owner:
        {
            uint64 Owner=F.Owner;Status=B.CaptureDirectedOwner(Owner);
            if(!F.PureCurrent())return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("Directed owner capture was superseded."));
            if(Owner)
            {
                if(R.BoundOwner && R.BoundOwner!=Owner)return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The directed body lifetime changed."));
                F.Owner=Owner;F.bOwnerCaptured=true;R.BoundOwner=Owner;Advance(EStep::Cleanup);
            }
            if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The original directed body/source capture is unavailable."));
            if(!F.bOwnerCaptured)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The directed body identity is unavailable."));
            break;
        }
        case EStep::Cleanup:
            if(!F.bReady)F.bReady=B.ClearDirectedScriptedAnimationContext();
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed cleanup was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native directed cleanup phase is unavailable."));
            Phase(ERedFactionNativeDirectedRoutePhase::Cleanup);
            if(!Finite(F.Destination))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed destination is outside the finite host domain."));
            R.End.Original=R.End.Working=F.Destination;Phase(ERedFactionNativeDirectedRoutePhase::EndStored);Advance(EStep::Inputs);break;
        case EStep::Inputs:
            if(!F.bReady)F.bReady=B.ReadDirectedInputs(F.Inputs);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed request inputs were interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The prior native mode/secondary request is unavailable."));
            Phase(ERedFactionNativeDirectedRoutePhase::Inputs);
            F.bShortcut=F.Inputs.NativeMode==3 && F.Inputs.NativeSecondary==3;
            if(!R.bNativeValuesInitialized || (F.bShortcut && !R.bDimensionsInitialized))
                return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The retained native route birth values are unavailable."));
            R.bDirectedSyntheticSceneIndependent=F.bShortcut;
            if(F.bShortcut){R.Path.Reset();R.Path.Add(StartNode);R.Path.Add(EndNode);Advance(EStep::ShortcutPosition);}
            else Advance(EStep::Body);
            break;
        case EStep::ShortcutPosition:
            if(!F.bReady)F.bReady=B.ReadDirectedOwnerPosition(F.Vector);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed shortcut position was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The shortcut common position is unavailable."));
            if(!Finite(F.Vector))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The shortcut common position exceeds the finite host domain."));
            R.Start.Original=R.Start.Working=F.Vector;R.PreviousIndex=0;R.CurrentIndex=1;
            R.EndpointSnapshot=R.End.Original;Phase(ERedFactionNativeDirectedRoutePhase::PathInstalled);
            F.Result.bNativeResultKnown=true;F.Result.bNativeAccepted=true;Advance(EStep::ArmWait);break;
        case EStep::Body:
            if(!F.bReady)F.bReady=B.ReadDirectedBuildBody(F.Body);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed body preparation was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native common/dimensions body inputs are unavailable."));
            if(F.Body.OwnerToken!=F.Owner)return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The prepared directed body has a different lifetime."));
            if(!F.Body.bOrdinaryGrounded)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("This native movement-reference domain is not represented."));
            if(!Finite(F.Body.RawPosition) || !FMath::IsFinite(F.Body.Radius) || !FMath::IsFinite(F.Body.Height) || F.Body.Radius<0 || F.Body.Height<0)
                return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed body dimensions exceed the finite host domain."));
            R.Start.Original=R.Start.Working=F.Body.RawPosition;R.End.GroundExclusion=0;
            if(!R.bDimensionsInitialized){R.Start.OriginalRadius=R.Start.Radius=R.End.OriginalRadius=R.End.Radius=F.Body.Radius;R.Start.Height=R.End.Height=F.Body.Height;R.bDimensionsInitialized=true;}
            Phase(ERedFactionNativeDirectedRoutePhase::RequestPrepared);Advance(EStep::Range);break;
        case EStep::Range:
            if(!F.bReady)F.bReady=B.ReadDirectedAttackRange(F.AttackRange);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed attack range was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The original native attack-range operand is unavailable."));
            if(!FMath::IsFinite(F.AttackRange))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The attack range is outside the finite host domain."));
            Advance(EStep::Scene);break;
        case EStep::Scene:
            if(!F.bReady)F.bReady=B.EnsureDirectedSourceScene();
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The scene attachment was superseded."));
            if(!F.bReady || !R.IsInitialized())return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The navigation scene is unavailable after the native entry prefix."));
            F.Scene=R.NavigationScene;F.SceneEpoch=F.Scene->InitializationEpoch;F.Scratch=++F.Scene->ScratchMutationEpoch;
            F.Nodes=F.Scene->Nodes;F.bHasScene=true;Advance(EStep::Endpoint);break;
        case EStep::Endpoint:
        {
            const auto Fits=[&](const FFrame::FNode& N){return !N.GroundExclusion && N.Radius>=F.Body.Radius && N.Height>=F.Body.Height;};
            for(auto& N:F.Nodes)N.bBlocked=!Fits(N);
            F.Best=MAX_flt;
            for(int32 I=0;I<F.Nodes.Num();++I)if(!F.Nodes[I].bBlocked)
            {const int32 C=Classify(F.Nodes[I],F.Destination,F.Body.Radius,F.Body.Height);if(C==0){F.EndFirst=I;F.bEndpointInside=true;break;}if(C==1 && F.Best>F.Nodes[I].CachedDistanceSquared){F.Best=F.Nodes[I].CachedDistanceSquared;F.EndFirst=I;}}
            if(F.EndFirst!=INDEX_NONE)F.bEndpointInside=true;
            if(F.EndFirst==INDEX_NONE)
            {
                if(!F.Inputs.bUseStableHostNodeOrder)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The stable host node-order adapter was not admitted."));
                F.Result.bUsedStableHostNodeOrder=true;
                for(int32 I=0;I<F.Nodes.Num();++I)if(!F.Nodes[I].bBlocked)
                {
                    for(int32 J:F.Nodes[I].Neighbors)
                    {
                        if(!F.Nodes.IsValidIndex(J))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The native node adjacency domain is invalid."));
                        if(I>J || F.Nodes[J].bBlocked)continue;float Squared=0;const int32 C=Corridor(F.Nodes[I],F.Nodes[J],F.Destination,F.Body.Radius,Squared);
                        if(C==0){F.EndFirst=I;F.EndSecond=J;F.bEndpointInside=true;break;}
                        if(C==1 && F.Best>Squared){F.Best=Squared;F.EndFirst=I;F.EndSecond=J;}
                    }
                    if(F.bEndpointInside)break;
                }
                if(F.EndFirst!=INDEX_NONE)F.bEndpointInside=true;
            }
            F.PublishScratch();Advance(F.bEndpointInside?EStep::AdjustEndpoint:EStep::PointCandidate);break;
        }
        case EStep::PointCandidate:
            if(F.Candidate==INDEX_NONE)
            {
                F.Best=MAX_flt;
                for(int32 I=0;I<F.Nodes.Num();++I)if(!F.Nodes[I].bBlocked && F.Nodes[I].CachedDistanceSquared<=625.0f && F.Best>F.Nodes[I].CachedDistanceSquared){F.Candidate=I;F.Best=F.Nodes[I].CachedDistanceSquared;}
                if(F.Candidate==INDEX_NONE){Advance(EStep::AdjustEndpoint);break;}
            }
            if(!F.bReady)F.bReady=B.DirectedPointObstruction(F.Nodes[F.Candidate].Working,F.Destination,2.5f,1u,F.bBool);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Endpoint fallback changed its retained source/scratch lease."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native model endpoint obstruction query is unavailable."));
            if(!F.bBool){F.EndFirst=F.Candidate;Advance(EStep::AdjustEndpoint);}
            else{F.Nodes[F.Candidate].bBlocked=true;F.Candidate=INDEX_NONE;F.bReady=false;F.PublishScratch();}
            break;
        case EStep::AdjustEndpoint:
            if(F.bEndpointInside && F.EndFirst!=INDEX_NONE)
            {
                if(F.EndSecond!=INDEX_NONE)
                {
                    const float Length=Dist(F.Nodes[F.EndFirst].Working,F.Nodes[F.EndSecond].Working);
                    if(Length>0){const float A=static_cast<float>(static_cast<double>(F.Nodes[F.EndFirst].Working.Y)-static_cast<double>(F.Nodes[F.EndFirst].Height)*0.5);const float C=static_cast<float>(static_cast<double>(F.Nodes[F.EndSecond].Working.Y)-static_cast<double>(F.Nodes[F.EndSecond].Height)*0.5);float Along=0;Closest(F.Body.RawPosition,F.Nodes[F.EndFirst].Working,F.Nodes[F.EndSecond].Working,Along);const float Alpha=Along/Length;R.End.Working.Y=static_cast<float>(static_cast<double>(Alpha)*A+(1.0-static_cast<double>(Alpha))*C+F.Body.Height);}
                }
                else R.End.Working.Y=static_cast<float>(static_cast<double>(F.Nodes[F.EndFirst].Original.Y)-static_cast<double>(F.Nodes[F.EndFirst].Height)*0.5+F.Body.Height);
            }
            else if(F.EndFirst!=INDEX_NONE)
            {FVector3f Direction=Sub(R.End.Original,F.Nodes[F.EndFirst].Working);Direction.Y=0;Direction=UncheckedUnit(Direction);R.End.Working=Add(F.Nodes[F.EndFirst].Working,Mul(Direction,F.Nodes[F.EndFirst].Radius-F.Body.Radius));}
            if(!Finite(R.End.Working))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("Unchecked native endpoint normalization exceeds the finite host domain."));
            Phase(ERedFactionNativeDirectedRoutePhase::EndpointResolved);
            if(F.Inputs.NativeMode!=2 && F.Inputs.NativeMode!=16 && !(static_cast<double>(F.AttackRange)>=Dist(R.End.Working,R.End.Original)))return Finish(false);
            Advance(F.Inputs.NativeMode==3?EStep::TargetShape:EStep::Direct);break;
        case EStep::TargetShape:
            if(!F.bReady)F.bReady=B.ReadDirectedTargetDimensions(F.TargetRadius,F.TargetHeight);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Mode3 target dimensions were interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("Mode3 target resolution is unavailable, distinct from known NULL."));
            if(!FMath::IsFinite(F.TargetRadius) || !FMath::IsFinite(F.TargetHeight) || F.TargetRadius<0 || F.TargetHeight<0)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("Mode3 target dimensions exceed the finite host domain."));
            Advance(EStep::Direct);break;
        case EStep::Direct:
        {
            R.End.Neighbors.Reset();if(F.EndFirst!=INDEX_NONE)R.End.Neighbors.Add(F.EndFirst);if(F.EndSecond!=INDEX_NONE)R.End.Neighbors.Add(F.EndSecond);
            bool Direct=F.Inputs.NativeSecondary==3;
            for(int32 I=0;I<F.Nodes.Num()&&!Direct;++I)if(Classify(F.Nodes[I],R.Start.Working,F.Body.Radius,F.Body.Height)!=2 && Classify(F.Nodes[I],R.End.Original,F.TargetRadius,F.TargetHeight)!=2){R.FirstHint=I;Direct=true;break;}
            if(!Direct)
            {
                if(!F.Inputs.bUseStableHostNodeOrder)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The stable host edge-order adapter was not admitted."));
                F.Result.bUsedStableHostNodeOrder=true;
                for(int32 I=0;I<F.Nodes.Num()&&!Direct;++I)for(int32 J:F.Nodes[I].Neighbors)
                {
                    if(!F.Nodes.IsValidIndex(J))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The direct-route adjacency domain is invalid."));
                    if(I>J)continue;float Ignored=0;if(Corridor(F.Nodes[I],F.Nodes[J],R.Start.Working,F.Body.Radius,Ignored)==0 && Corridor(F.Nodes[I],F.Nodes[J],R.End.Original,F.TargetRadius,Ignored)!=2)
                    {if(DistSq(F.Body.RawPosition,F.Nodes[J].Original)<=DistSq(F.Body.RawPosition,F.Nodes[I].Original)){R.FirstHint=J;R.SecondHint=I;}else{R.FirstHint=I;R.SecondHint=J;}Direct=true;break;}
                }
            }
            F.PublishScratch();
            if(Direct){R.Path.Reset();R.Path.Add(StartNode);R.Path.Add(EndNode);Advance(EStep::ArmWait);}
            else Advance(EStep::StartSetup);
            break;
        }
        case EStep::StartSetup:
            R.Path.Reset();R.Start.Neighbors.Reset();
            for(auto& N:F.Nodes){N.bBlocked=N.GroundExclusion || N.Radius<F.Body.Radius || N.Height<F.Body.Height;if(!N.bBlocked){N.Working=N.Original;N.Working.Y=static_cast<float>(static_cast<double>(N.Original.Y)-static_cast<double>(N.Height)*0.5+F.Body.Height);}}
            if(F.Nodes.IsValidIndex(R.FirstHint)){R.Start.Neighbors.Add(R.FirstHint);if(F.Nodes.IsValidIndex(R.SecondHint))R.Start.Neighbors.Add(R.SecondHint);Advance(EStep::SearchSetup);}
            else{for(auto& N:F.Nodes){N.bExcluded=N.bBlocked;if(!N.bBlocked){N.CachedDistanceSquared=DistSq(R.Start.Working,N.Working);N.bExcluded=N.CachedDistanceSquared>2500.0f;}}F.Candidate=INDEX_NONE;Advance(EStep::StartCandidate);}
            F.PublishScratch();break;
        case EStep::StartCandidate:
            if(F.Candidate==INDEX_NONE)
            {
                for(int32 I=0;I<F.Nodes.Num();++I)if(!F.Nodes[I].bExcluded && (F.Candidate==INDEX_NONE || F.Nodes[I].CachedDistanceSquared<F.Nodes[F.Candidate].CachedDistanceSquared))F.Candidate=I;
                if(F.Candidate==INDEX_NONE)return Finish(false);
            }
            if(!F.bReady)F.bReady=B.SphereClearance(F.Nodes[F.Candidate].Working,R.Start.Working,F.Body.Radius,0x45u,F.bBool);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The start-clearance scratch/source lease changed."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native start sphere-clearance query is unavailable."));
            if(F.bBool){R.Start.Neighbors.Add(F.Candidate);Advance(EStep::SearchSetup);}
            else{F.Nodes[F.Candidate].bExcluded=true;F.Candidate=INDEX_NONE;F.bReady=false;F.PublishScratch();}
            break;
        case EStep::SearchSetup:
            if(F.EndFirst==INDEX_NONE)return Finish(false);
            F.Nodes[F.EndFirst].Neighbors.Add(EndNode);if(F.EndSecond!=INDEX_NONE)F.Nodes[F.EndSecond].Neighbors.Add(EndNode);
            for(auto& N:F.Nodes)if(!N.bBlocked){N.CachedDistanceSquared=MAX_flt;N.SearchParent=INDEX_NONE;N.bExcluded=false;N.bSearchQueued=false;}
            R.End.bBlocked=false;R.End.CachedDistanceSquared=MAX_flt;R.End.SearchParent=INDEX_NONE;R.End.bExcluded=false;R.End.bSearchQueued=false;
            R.Start.CachedDistanceSquared=0;R.Start.bExcluded=true;F.Open.Reset();F.Open.Add(StartNode);F.Goal=INDEX_NONE;
            F.PublishScratch();Advance(EStep::Search);break;
        case EStep::Search:
        {
            if(F.Open.IsEmpty()){Advance(EStep::SearchFinish);break;}
            int32 Minimum=0;for(int32 I=1;I<F.Open.Num();++I)if(F.Node(F.Open[Minimum])->CachedDistanceSquared>F.Node(F.Open[I])->CachedDistanceSquared)Minimum=I;
            F.SearchId=F.Open[Minimum];F.Open.RemoveAt(Minimum,1,EAllowShrinking::No);
            const auto* N=F.Node(F.SearchId);
            if(F.Inputs.NativeMode==3 && F.AttackRange>0 && static_cast<double>(F.AttackRange)>Dist(N->Working,R.End.Original))Advance(EStep::SearchClearance);
            else if(F.SearchId==EndNode){F.Goal=EndNode;Advance(EStep::SearchFinish);}
            else Advance(EStep::SearchExpand);
            break;
        }
        case EStep::SearchClearance:
            if(!F.bReady)F.bReady=B.SphereClearance(F.Node(F.SearchId)->Working,R.End.Original,0.10000000149011612f,0x45u,F.bBool);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The stop-radius query changed its scratch/source lease."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native stop-radius sphere-clearance query is unavailable."));
            if(F.bBool || F.SearchId==EndNode){F.Goal=F.SearchId;Advance(EStep::SearchFinish);}
            else Advance(EStep::SearchExpand);
            break;
        case EStep::SearchExpand:
        {
            const auto* N=F.Node(F.SearchId);
            for(int32 NextId:N->Neighbors)
            {
                auto* Next=F.Node(NextId);if(!Next || Next->bBlocked || Next->bExcluded)continue;
                if(!Next->bSearchQueued){Next->bSearchQueued=true;F.Open.Add(NextId);}
                const float Cost=static_cast<float>(static_cast<double>(DistSq(Next->Working,N->Working))+N->CachedDistanceSquared);
                if(Next->CachedDistanceSquared>Cost){Next->SearchParent=F.SearchId;Next->CachedDistanceSquared=Cost;}
            }
            F.PublishScratch();Advance(EStep::Search);break;
        }
        case EStep::SearchFinish:
            F.Nodes[F.EndFirst].Neighbors.RemoveAt(F.Nodes[F.EndFirst].Neighbors.Num()-1,1,EAllowShrinking::No);
            if(F.EndSecond!=INDEX_NONE)F.Nodes[F.EndSecond].Neighbors.RemoveAt(F.Nodes[F.EndSecond].Neighbors.Num()-1,1,EAllowShrinking::No);
            F.PublishScratch();
            if(F.Goal==INDEX_NONE){R.Path.Reset();return Finish(false);}
            if(!TraceParents(R,F.Goal,F.Result.ParentCostSum,F.Result.Diagnostic))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The native parent chain is outside the supported storage domain."));
            F.Result.bHasParentCostSum=true;R.End.Original=R.End.Working;
            if(R.Path.Num()<2)return Finish(false);
            Advance(EStep::ArmWait);break;
        case EStep::ArmWait:
            R.PreviousIndex=0;R.CurrentIndex=1;R.EndpointSnapshot=R.End.Original;
            Phase(ERedFactionNativeDirectedRoutePhase::PathInstalled);F.Result.bNativeResultKnown=true;F.Result.bNativeAccepted=true;
            if(!F.bReady)F.bReady=B.ReadDirectedNativeNow(F.Now);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The accepted path wait-clock phase was interrupted."));
            if(!F.bReady){R.NativeControls.bWaitDeadlineKnown=false;return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The accepted route is waiting for its original native clock arm."));}
            if(!FRedFactionNativeDeadline::IsValidNow(F.Now)){R.NativeControls.bWaitDeadlineKnown=false;return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed clock sample exceeds the native raw domain."));}
            R.NativeControls.WaitDeadline134=FRedFactionNativeDeadline::Arm(F.Now,0);R.NativeControls.bWaitDeadlineKnown=true;
            Phase(ERedFactionNativeDirectedRoutePhase::WaitArmed);Advance(EStep::Reference);break;
        case EStep::Reference:
            if(!F.bReady)F.bReady=F.bShortcut?B.ReadDirectedOwnerPosition(F.Vector):B.ReadDirectedReferencePosition(F.Vector);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The accepted path reference phase was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The original path reference point is unavailable."));
            if(!Finite(F.Vector))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The original path reference exceeds the finite host domain."));
            R.PreviousReference=F.Vector;Phase(ERedFactionNativeDirectedRoutePhase::ReferenceCopied);return Finish(true);
        case EStep::Complete:return F.Result;
        case EStep::Revoked:return F.Result;
        }
    }
}

struct FRedFactionNativeDirectedRouteUpdateContinuation
{
    enum class EStep:uint8 {Body,Inputs,Reached,Draw,Toggle,Destination,Build,Retry,Reset,RetryCompletion,Advance,Arrival,Target,Complete,Revoked};
    FRedFactionOriginalAIRoute* Route=nullptr;
    uint64 Epoch=0,Owner=0,SceneEpoch=0,Scratch=0,BeforeArrival=0;
    TSharedPtr<FRedFactionOriginalAINavigationScene> Scene;
    FRedFactionOriginalAIRouteBody Body;
    FRedFactionNativeDirectedRouteInputs Inputs;
    FRedFactionNativeDirectedRouteBuildTicket BuildTicket;
    FRedFactionOriginalAIRouteResetReceipt ResetReceipt;
    FVector3f Destination=FVector3f::ZeroVector;
    EStep Step=EStep::Body;
    bool bReady=false,bAdvancing=false,bRetryEffectsComplete=false,bOwnReset=false;
    uint32 Draw=0;
    bool PureCurrent() const
    {
        return Route && Route->PendingDirectedUpdate.Get()==this && Route->MutationEpoch==Epoch &&
            (!Owner || Route->BoundOwner==Owner) &&
            (Scene.IsValid()?(Route->NavigationScene.Get()==Scene.Get() && Route->IsInitialized() &&
                Scene->InitializationEpoch==SceneEpoch && Scene->ScratchMutationEpoch==Scratch):
                (!Route->NavigationScene.IsValid() && (Route->HasSceneIndependentDirectedRoute() || bOwnReset)));
    }
};

ERedFactionOriginalAIRouteResult FRedFactionNativeDirectedRoute::Update(FRedFactionOriginalAIRoute& R,
    IRedFactionNativeDirectedRouteBackend& B,FVector3f& OutTarget,FString& OutError)
{
    using namespace RedFactionNativeDirectedRoutePrivate;
    using FFrame=FRedFactionNativeDirectedRouteUpdateContinuation;
    using EStep=FFrame::EStep;
    OutTarget=FVector3f::ZeroVector;OutError.Reset();
    auto Held=R.PendingDirectedUpdate;
    if(!Held)
    {
        if((!R.IsInitialized() && !R.HasSceneIndependentDirectedRoute()) || R.bHostOperationInterrupted)return ERedFactionOriginalAIRouteResult::Unavailable;
        if(!R.HasRoute())return ERedFactionOriginalAIRouteResult::NoRoute;
        Held=MakeShared<FFrame>();Held->Route=&R;Held->Epoch=++R.MutationEpoch;Held->Owner=R.BoundOwner;
        Held->Scene=R.NavigationScene;
        if(Held->Scene){Held->SceneEpoch=Held->Scene->InitializationEpoch;Held->Scratch=Held->Scene->ScratchMutationEpoch;}
        R.PendingDirectedUpdate=Held;
    }
    auto& F=*Held;
    if(F.bAdvancing){OutError=TEXT("The directed update is already advancing.");return ERedFactionOriginalAIRouteResult::Unavailable;}
    struct FAdvanceGuard{bool& Value;explicit FAdvanceGuard(bool& In):Value(In){Value=true;}~FAdvanceGuard(){Value=false;}} Guard(F.bAdvancing);
    const auto Check=[&]()
    {
        if(!F.PureCurrent())return ERedFactionOriginalAIRouteResult::OwnerChanged;
        const auto Status=F.Owner?B.CheckDirectedOwner(F.Owner):ERedFactionOriginalAIRouteResult::Following;
        return F.PureCurrent()?Status:ERedFactionOriginalAIRouteResult::OwnerChanged;
    };
    const auto Yield=[&](ERedFactionOriginalAIRouteResult Status,const TCHAR* Message)
    {
        OutError=Message;
        if(Status==ERedFactionOriginalAIRouteResult::OwnerChanged)
        {
            F.Step=EStep::Revoked;
            if(R.PendingDirectedUpdate.Get()==Held.Get())R.PendingDirectedUpdate.Reset();
        }
        else if(F.PureCurrent())R.bHostOperationInterrupted=true;
        return Status;
    };
    const auto Advance=[&](EStep Step){F.Step=Step;F.bReady=false;};
    const auto Finish=[&](ERedFactionOriginalAIRouteResult Status)
    {
        if(R.PendingDirectedUpdate.Get()==Held.Get())R.PendingDirectedUpdate.Reset();
        R.bHostOperationInterrupted=false;F.Step=EStep::Complete;return Status;
    };
    auto Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The retained directed update owner/source/scratch lease changed."));
    if(F.Step==EStep::Revoked)return ERedFactionOriginalAIRouteResult::OwnerChanged;
    for(;;)
    {
        switch(F.Step)
        {
        case EStep::Body:
            if(!F.bReady)F.bReady=B.GetCurrentBody(F.Body);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The directed update body query was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The strict directed motion body provider is unavailable."));
            if(!F.Body.OwnerToken || (R.BoundOwner && R.BoundOwner!=F.Body.OwnerToken))return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The directed update body lifetime changed."));
            F.Owner=F.Body.OwnerToken;R.BoundOwner=F.Owner;
            if(!F.Body.bOrdinaryGrounded)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed update movement domain is unsupported."));
            if(!Finite(F.Body.RawPosition) || !Finite(F.Body.RawReferencePosition) || !FMath::IsFinite(F.Body.Radius) || !FMath::IsFinite(F.Body.Height) || F.Body.Radius<0 || F.Body.Height<0 || !FMath::IsFinite(F.Body.NativeArrivalDistance) || F.Body.NativeArrivalDistance<=0)
                return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed motion body exceeds the finite host domain."));
            Advance(EStep::Inputs);break;
        case EStep::Inputs:
            if(!F.bReady)F.bReady=B.ReadDirectedInputs(F.Inputs);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("Directed update inputs were interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The directed update native mode inputs are unavailable."));
            if(F.Inputs.NativeMode!=2 && F.Inputs.NativeMode!=10)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("Only numeric2/10 directed updates are represented."));
            Advance(EStep::Reached);break;
        case EStep::Reached:
        {
            auto* CurrentNode=Node(R,R.Path[R.CurrentIndex]);if(!CurrentNode)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The current directed path node is unavailable."));
            FVector3f Reference=F.Body.RawReferencePosition;Reference.Y=CurrentNode->Original.Y;
            const float Near=FMath::Min(Dist(F.Body.RawPosition,R.Target),Dist(CurrentNode->Original,Reference));
            bool Reached=Near<F.Body.NativeArrivalDistance;
            if(R.bAtFullSegment && !Reached)
            {
                if(R.Path[R.CurrentIndex]>=0)
                {
                    if(!F.Scene)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("A source node requires a retained navigation scene."));
                    F.Scratch=++F.Scene->ScratchMutationEpoch;
                }
                Reached=Classify(*CurrentNode,F.Body.RawPosition,F.Body.Radius,F.Body.Height)==0;
            }
            if(!R.bAtFullSegment || !Reached){Advance(EStep::Target);break;}
            R.bAtFullSegment=false;Advance(F.Body.bMultiplayerOrSplit?EStep::Draw:EStep::Destination);break;
        }
        case EStep::Draw:
            if(!F.bReady)F.bReady=B.RawRandom(F.Draw);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The committed multiplayer route draw was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native CRT route draw is unavailable."));
            Advance(F.Draw%2u?EStep::Toggle:EStep::Destination);break;
        case EStep::Toggle:
            if(!F.bReady){B.ToggleStrafe();F.bReady=true;}
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The directed strafe toggle was interrupted."));
            Advance(EStep::Destination);break;
        case EStep::Destination:
            if(F.Inputs.NativeMode==2 && R.Path[R.CurrentIndex]==EndNode){Advance(EStep::Advance);break;}
            if(!F.bReady)F.bReady=B.ReadDirectedDestination(F.Destination);
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The directed replan target was interrupted."));
            if(!F.bReady)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The original directed replan target is unavailable."));
            Advance(EStep::Build);break;
        case EStep::Build:
        {
            FRedFactionNativeDirectedRouteResult Built;
            if(!F.BuildTicket.IsSet())
            {
                const uint64 Before=F.Epoch;
                Built=BeginBuildInternal(R,B,F.Destination,F.BuildTicket,true);
                if(R.PendingDirectedUpdate.Get()!=Held.Get() || !R.PendingDirectedBuild || F.BuildTicket.Request.Get()!=R.PendingDirectedBuild.Get() || R.PendingDirectedBuild->Epoch!=Before+1)
                    return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("A newer route replaced the update's own replan."));
                F.Epoch=R.PendingDirectedBuild->Epoch;
            }
            else Built=ContinueBuild(R,B,F.BuildTicket);
            if(R.PendingDirectedUpdate.Get()!=Held.Get() || R.MutationEpoch!=F.Epoch)return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The pending directed replan was superseded."));
            if(R.PendingDirectedBuild && R.PendingDirectedBuild->bHasScene)
            {F.Scene=R.PendingDirectedBuild->Scene;F.SceneEpoch=R.PendingDirectedBuild->SceneEpoch;F.Scratch=R.PendingDirectedBuild->Scratch;}
            if(Built.Status==ERedFactionOriginalAIRouteResult::OwnerChanged)return Yield(Built.Status,TEXT("The retained replan source or scratch publication changed."));
            if(Built.Status==ERedFactionOriginalAIRouteResult::Unavailable)return Yield(Built.Status,TEXT("The directed update is waiting at its retained replan phase."));
            if(Built.Status==ERedFactionOriginalAIRouteResult::Unsupported)return Yield(Built.Status,TEXT("The retained replan entered an unsupported native domain."));
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The replan completion source changed."));
            if(Built.Status==ERedFactionOriginalAIRouteResult::NoRoute){Advance(EStep::Retry);break;}
            if(!Built.bNativeAccepted || !Built.bEffectsComplete)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native replan result is incomplete."));
            Advance(EStep::Advance);break;
        }
        case EStep::Retry:
            if(!F.bReady){F.bRetryEffectsComplete=B.CommitDirectedRetry();F.bReady=true;}
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The directed retry prefix was interrupted."));
            Advance(EStep::Reset);break;
        case EStep::Reset:
        {
            const auto Clock=[&](int32& Now)
            {
                const auto Before=B.CheckDirectedOwner(F.Owner);if(Before!=ERedFactionOriginalAIRouteResult::Following)return Before;
                const bool Ready=B.ReadDirectedNativeNow(Now);const auto After=B.CheckDirectedOwner(F.Owner);
                return After!=ERedFactionOriginalAIRouteResult::Following?After:(Ready?ERedFactionOriginalAIRouteResult::Following:ERedFactionOriginalAIRouteResult::Unavailable);
            };
            FRedFactionOriginalAIRouteResetResult Reset;
            if(!F.ResetReceipt.bReset)
            {
                const uint64 Before=F.Epoch;Reset=R.ResetNative(Clock);
                if(!R.AcceptOwnReset(Reset.Receipt,Before,F.Owner))return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The retry reset was superseded."));
                F.Epoch=Reset.Receipt.AfterEpoch;F.bOwnReset=true;
            }
            else Reset=R.ResumeNativeReset(F.ResetReceipt,Clock);
            F.ResetReceipt=Reset.Receipt;
            if(Reset.Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Reset.Status,TEXT("The retry reset is waiting at its exact native clock frontier."));
            if(!F.bRetryEffectsComplete)
            {Advance(EStep::RetryCompletion);return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The native reset completed; its original retry suffix remains pending."));}
            return Finish(ERedFactionOriginalAIRouteResult::NoRoute);
        }
        case EStep::RetryCompletion:
            //The backend owns its exact secondary/timestamp/deadline frontier;
            //this callback resumes only missing effects after the known reset.
            F.bRetryEffectsComplete=B.CommitDirectedRetry();
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The retained retry suffix was superseded."));
            if(!F.bRetryEffectsComplete)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The original native retry suffix is still unavailable."));
            return Finish(ERedFactionOriginalAIRouteResult::NoRoute);
        case EStep::Advance:
            if(R.CurrentIndex>=R.Path.Num()-1){R.UpdateHints();F.BeforeArrival=F.Epoch;Advance(EStep::Arrival);}
            else{R.PreviousIndex=R.CurrentIndex;++R.CurrentIndex;R.UpdateHints();Advance(EStep::Target);}
            break;
        case EStep::Arrival:
        {
            const bool Arrived=B.CommitDirectedArrival(F.ResetReceipt);
            if(F.Inputs.NativeMode==2 && F.ResetReceipt.bReset)
            {
                if(!R.AcceptOwnReset(F.ResetReceipt,F.BeforeArrival,F.Owner))return Yield(ERedFactionOriginalAIRouteResult::OwnerChanged,TEXT("The mode2 arrival reset receipt is stale or belongs to a newer route."));
                F.Epoch=F.ResetReceipt.AfterEpoch;F.bOwnReset=true;
                Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The mode2 arrival source changed after reset."));
                if(!Arrived || !F.ResetReceipt.bEffectsComplete)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The mode2 arrival is waiting at its retained effect frontier."));
                return Finish(ERedFactionOriginalAIRouteResult::NoRoute);
            }
            Status=Check();if(Status!=ERedFactionOriginalAIRouteResult::Following)return Yield(Status,TEXT("The common route arrival was interrupted."));
            if(!Arrived)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("The common arrival effect is incomplete."));
            if(F.Inputs.NativeMode==2)return Yield(ERedFactionOriginalAIRouteResult::Unavailable,TEXT("Mode2 arrival requires its exact reset receipt."));
            Advance(EStep::Target);break;
        }
        case EStep::Target:
        {
            //40F320 hands out no point before the body has once stood inside a
            //node. An accepted route starts at a node with a clear way to the
            //body, so one that starts a few metres off walks there first.
            if(!R.HasRoute())return Finish(ERedFactionOriginalAIRouteResult::NoRoute);
            const auto* CurrentNode=Node(R,R.Path[R.CurrentIndex]);const auto* Previous=Node(R,R.Path[R.PreviousIndex]);
            if(!CurrentNode || !Previous)return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The directed segment endpoints are unavailable."));
            const FVector3f Segment=Sub(CurrentNode->Original,Previous->Original);
            const FVector3f LateralDirection=Unit(FVector3f(-Segment.Z,0,Segment.X));
            const float Clearance=FMath::Max(0.0f,FMath::Min(CurrentNode->Radius,Previous->Radius)-F.Body.Radius);
            const FVector3f LateralOffset=Mul(LateralDirection,Clearance*R.Lateral);
            R.Target=Add(CurrentNode->Original,LateralOffset);R.Target.Y=F.Body.RawReferencePosition.Y;
            if(!R.bAtFullSegment)
            {
                const float Length=Dist(CurrentNode->Original,Previous->Original);
                if(Length>0)
                {
                    const float PreviousClearance=FMath::Max(0.0f,Previous->Radius-F.Body.Radius);
                    const float Alpha=FMath::Clamp(PreviousClearance/Length,0.0f,1.0f);
                    R.Target=Add(Add(Previous->Original,Mul(Segment,Alpha)),LateralOffset);R.Target.Y=F.Body.RawReferencePosition.Y;
                    const float Near=FMath::Min(Dist(F.Body.RawPosition,R.Target),Dist(F.Body.RawReferencePosition,R.Target));
                    if(F.Body.NativeArrivalDistance>Near){R.Target=Add(CurrentNode->Original,LateralOffset);R.Target.Y=F.Body.RawReferencePosition.Y;R.bAtFullSegment=true;}
                }
            }
            if(!Finite(R.Target))return Yield(ERedFactionOriginalAIRouteResult::Unsupported,TEXT("The native movement target exceeds the finite host domain."));
            OutTarget=R.Target;return Finish(ERedFactionOriginalAIRouteResult::Following);
        }
        case EStep::Complete:return ERedFactionOriginalAIRouteResult::NoRoute;
        case EStep::Revoked:return ERedFactionOriginalAIRouteResult::OwnerChanged;
        }
    }
}
