#include "RedFactionOriginalAIRoute.h"
#include "RedFactionNativeDeadline.h"
#include "RedFactionNativeAvoidGraph.h"

namespace RedFactionOriginalAIRoutePrivate
{
    bool Finite(const FVector3f& V)
    {
        return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
    }

    FVector3f Subtract(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(A.X - B.X, A.Y - B.Y, A.Z - B.Z);
    }

    FVector3f Add(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(A.X + B.X, A.Y + B.Y, A.Z + B.Z);
    }

    FVector3f Multiply(const FVector3f& V, const float Scale)
    {
        return FVector3f(V.X * Scale, V.Y * Scale, V.Z * Scale);
    }

    float LengthSquared(const FVector3f& V)
    {
        return static_cast<float>(static_cast<double>(V.X) * V.X +
            static_cast<double>(V.Y) * V.Y + static_cast<double>(V.Z) * V.Z);
    }

    float DistanceSquared(const FVector3f& A, const FVector3f& B)
    {
        return LengthSquared(Subtract(A, B));
    }

    float Distance(const FVector3f& A, const FVector3f& B)
    {
        return FMath::Sqrt(DistanceSquared(A, B));
    }

    FVector3f NormalizeOrUnitX(const FVector3f& V)
    {
        const float Length = FMath::Sqrt(LengthSquared(V));
        return Length > 0.0f ? Multiply(V, 1.0f / Length) : FVector3f(1.0f, 0.0f, 0.0f);
    }
}

bool FRedFactionOriginalAINavigationScene::Initialize(
    const TConstArrayView<FRedFactionNavigationPoint> SourcePoints, FString& OutError)
{
    ++InitializationEpoch;
    ++ScratchMutationEpoch;
    bInitialized = false;
    Nodes.Reset();
    Nodes.Reserve(SourcePoints.Num());
    for (const FRedFactionNavigationPoint& Source : SourcePoints)
    {
        FNode Node;
        Node.Original = FVector3f(static_cast<float>(Source.Position.X / 100.0),
            static_cast<float>(Source.Position.Z / 100.0), static_cast<float>(-Source.Position.Y / 100.0));
        Node.Working = Node.Original;
        Node.OriginalRadius = Node.Radius = Source.RawFloatAfterPosition;
        Node.Height = Source.RawFloatBeforePosition;
        Node.GroundExclusion = static_cast<uint32>(Source.RawPointValue);
        if (!RedFactionOriginalAIRoutePrivate::Finite(Node.Original) || !FMath::IsFinite(Node.Radius) || !FMath::IsFinite(Node.Height))
        {
            Nodes.Reset();
            OutError = TEXT("The imported navigation graph contains non-finite native values.");
            return false;
        }
        // 480E80 ignores invalid indices and admits each valid link once, in source order.
        for (const int32 Link : Source.LinkedPointIndices)
        {
            if (SourcePoints.IsValidIndex(Link) && !Node.Neighbors.Contains(Link))
            {
                Node.Neighbors.Add(Link);
            }
        }
        Nodes.Add(MoveTemp(Node));
    }
    bInitialized = true;
    OutError.Reset();
    return true;
}

bool FRedFactionOriginalAIRoute::Initialize(
    TSharedPtr<FRedFactionOriginalAINavigationScene> SourceScene,
    const float NativeLateral, const int32 InitialHint, const int32 InitialSecondHint,
    FString& OutError)
{
    ++MutationEpoch;
    bInitialized = false;
    NavigationScene.Reset();
    SceneInitializationEpoch = 0;
    Start = FNode();
    End = FNode();
    FirstHint = INDEX_NONE;
    SecondHint = INDEX_NONE;
    BoundOwner = 0;
    Target = FVector3f::ZeroVector;
    PreviousReference = FVector3f::ZeroVector;
    EndpointSnapshot = FVector3f::ZeroVector;
    bDimensionsInitialized = false;
    Reset();
    if (!SourceScene.IsValid() || !SourceScene->IsInitialized() ||
        !FMath::IsFinite(NativeLateral) ||
        (InitialHint != INDEX_NONE && !SourceScene->Nodes.IsValidIndex(InitialHint)) ||
        (InitialSecondHint != INDEX_NONE && !SourceScene->Nodes.IsValidIndex(InitialSecondHint)))
    {
        OutError = TEXT("Invalid native AI route initialization values.");
        return false;
    }
    NavigationScene = MoveTemp(SourceScene);
    SceneInitializationEpoch = NavigationScene->InitializationEpoch;
    Lateral = NativeLateral;
    FirstHint = InitialHint;
    SecondHint = InitialSecondHint;
    bNativeValuesInitialized = true;
    bInitialized = true;
    OutError.Reset();
    return true;
}

bool FRedFactionOriginalAIRoute::InitializeNativeValues(const uint64 OwnerToken, const float NativeLateral,
    const int32 InitialHint, const int32 InitialSecondHint, const float RadiusRF, const float HeightRF,
    FString& OutError)
{
    if (!OwnerToken || bNativeValuesInitialized || bInitialized || PendingDirectedBuild.IsValid() ||
        PendingDirectedUpdate.IsValid() || HasRoute() || !FMath::IsFinite(NativeLateral) ||
        !FMath::IsFinite(RadiusRF) || !FMath::IsFinite(HeightRF) || RadiusRF < 0 || HeightRF < 0 ||
        InitialHint < INDEX_NONE || InitialSecondHint < INDEX_NONE)
    { OutError = TEXT("The native route value initialization is invalid or already owned."); return false; }
    BoundOwner = OwnerToken;
    Lateral = NativeLateral;
    FirstHint = InitialHint;
    SecondHint = InitialSecondHint;
    Start.OriginalRadius = Start.Radius = End.OriginalRadius = End.Radius = RadiusRF;
    Start.Height = End.Height = HeightRF;
    bDimensionsInitialized = true;
    bNativeValuesInitialized = true;
    OutError.Reset();
    return true;
}

bool FRedFactionOriginalAIRoute::BindSourceScene(TSharedPtr<FRedFactionOriginalAINavigationScene> SourceScene,
    const float NativeLateral, const int32 InitialHint, const int32 InitialSecondHint,
    const uint64 ExpectedMutationEpoch, const uint64 ExpectedOwner, FString& OutError)
{
    if (MutationEpoch != ExpectedMutationEpoch || BoundOwner != ExpectedOwner || bInitialized || NavigationScene.IsValid() ||
        !SourceScene.IsValid() || !SourceScene->IsInitialized() || !FMath::IsFinite(NativeLateral) ||
        (InitialHint != INDEX_NONE && !SourceScene->Nodes.IsValidIndex(InitialHint)) ||
        (InitialSecondHint != INDEX_NONE && !SourceScene->Nodes.IsValidIndex(InitialSecondHint)))
    { OutError = TEXT("The first native route scene attachment is unavailable or was superseded."); return false; }
    NavigationScene = MoveTemp(SourceScene);
    SceneInitializationEpoch = NavigationScene->InitializationEpoch;
    if (!bNativeValuesInitialized)
    {
        Lateral = NativeLateral;
        FirstHint = InitialHint;
        SecondHint = InitialSecondHint;
        bNativeValuesInitialized = true;
    }
    bInitialized = true;
    OutError.Reset();
    return true;
}

void FRedFactionOriginalAIRoute::Retire()
{
    Reset();
    NavigationScene.Reset();
    SceneInitializationEpoch = 0;
    bInitialized = false;
    bNativeValuesInitialized = false;
    bDimensionsInitialized = false;
    BoundOwner = 0;
    Start = FNode();
    End = FNode();
}

void FRedFactionOriginalAIRoute::Reset()
{
    // 40DC00 resets the current route, not 4033C0's persistent hints/lateral.
    ++MutationEpoch;
    PendingDirectedBuild.Reset();
    PendingDirectedUpdate.Reset();
    bDirectedSyntheticSceneIndependent = false;
    Path.Reset();
    PreviousIndex = INDEX_NONE;
    CurrentIndex = INDEX_NONE;
    bAtFullSegment = true;
    bHostOperationInterrupted = false;
    NativeControls = FRedFactionOriginalAIRouteNativeControls();
    NativeResetFrontier = 3;
}

FRedFactionOriginalAIRouteResetResult FRedFactionOriginalAIRoute::ResetNative(
    TFunctionRef<ERedFactionOriginalAIRouteResult(int32&)> ReadNativeNow)
{
    FRedFactionOriginalAIRouteResetResult Result;
    Result.Receipt.Route = this;
    Result.Receipt.BeforeEpoch = MutationEpoch;
    Result.Receipt.OwnerToken = BoundOwner;
    ++MutationEpoch;
    PendingDirectedBuild.Reset();
    Path.Reset();
    PreviousIndex = CurrentIndex = INDEX_NONE;
    bHostOperationInterrupted = false;
    NativeControls.Opaque128 = 0;
    NativeControls.Opaque12C = 0;
    NativeControls.MoverWaitHandle144 = -1;
    const uint64 Epoch = MutationEpoch;
    Result.Receipt.AfterEpoch = Epoch;
    Result.Receipt.bReset = true;
    NativeResetFrontier = 0;
    return ResumeNativeReset(Result.Receipt, ReadNativeNow);
}

FRedFactionOriginalAIRouteResetResult FRedFactionOriginalAIRoute::ResumeNativeReset(
    const FRedFactionOriginalAIRouteResetReceipt& Receipt,
    TFunctionRef<ERedFactionOriginalAIRouteResult(int32&)> ReadNativeNow)
{
    FRedFactionOriginalAIRouteResetResult Result;
    Result.Receipt = Receipt;
    if (!AcceptOwnReset(Receipt, Receipt.BeforeEpoch, Receipt.OwnerToken))
    { Result.Status = ERedFactionOriginalAIRouteResult::OwnerChanged; return Result; }
    const uint64 Epoch = MutationEpoch;
    //55EF80 does not special-case delay0. Preserve the exact two separately
    //observable arms and suspend at an unavailable phase; never replay an arm.
    while (NativeResetFrontier < 2)
    {
        int32 Now = 0;
        const auto Status = ReadNativeNow(Now);
        if (MutationEpoch != Epoch || BoundOwner != Receipt.OwnerToken)
        { Result.Status = ERedFactionOriginalAIRouteResult::OwnerChanged; return Result; }
        if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged)
        { Result.Status = Status; return Result; }
        const bool Ready = Status == ERedFactionOriginalAIRouteResult::Following && FRedFactionNativeDeadline::IsValidNow(Now);
        bool& Known = NativeResetFrontier == 0 ? NativeControls.bDecisionDeadlineKnown : NativeControls.bWaitDeadlineKnown;
        if (!Ready)
        {
            Known = false;
            Result.Status = ERedFactionOriginalAIRouteResult::Unavailable;
            Result.Receipt.bEffectsComplete = false;
            Result.Diagnostic = TEXT("Native route reset is pending at its original process-clock arm.");
            return Result;
        }
        int32& Deadline = NativeResetFrontier == 0 ? NativeControls.DecisionDeadline11C : NativeControls.WaitDeadline134;
        Deadline = FRedFactionNativeDeadline::Arm(Now, 0);
        Known = true;
        ++NativeResetFrontier;
    }
    if (NativeResetFrontier == 2)
    {
        NativeControls.WaitingFacing138 = FVector3f::ZeroVector;
        bAtFullSegment = true;
        NativeControls.bOutput170 = false;
        NativeControls.Intermediate160 = 0.0f;
        NativeResetFrontier = 3;
    }
    Result.Receipt.bEffectsComplete = true;
    Result.Status = ERedFactionOriginalAIRouteResult::Following;
    return Result;
}

bool FRedFactionOriginalAIRoute::AcceptOwnReset(const FRedFactionOriginalAIRouteResetReceipt& Receipt,
    const uint64 ExpectedBeforeEpoch, const uint64 ExpectedOwner) const
{
    return Receipt.bReset && Receipt.Route == this && Receipt.BeforeEpoch == ExpectedBeforeEpoch &&
        Receipt.AfterEpoch == MutationEpoch && Receipt.AfterEpoch == Receipt.BeforeEpoch + 1 &&
        Receipt.OwnerToken == ExpectedOwner && BoundOwner == ExpectedOwner &&
        Path.IsEmpty() && CurrentIndex == INDEX_NONE && PreviousIndex == INDEX_NONE;
}

FRedFactionOriginalAIRoute::FNode* FRedFactionOriginalAIRoute::ResolveNode(const int32 Index)
{
    if (Index == StartNode) return &Start;
    if (Index == EndNode) return &End;
    return IsInitialized() && NavigationScene->Nodes.IsValidIndex(Index)
        ? &NavigationScene->Nodes[Index] : nullptr;
}

const FRedFactionOriginalAIRoute::FNode* FRedFactionOriginalAIRoute::ResolveNode(const int32 Index) const
{
    if (Index == StartNode) return &Start;
    if (Index == EndNode) return &End;
    return IsInitialized() && NavigationScene->Nodes.IsValidIndex(Index)
        ? &NavigationScene->Nodes[Index] : nullptr;
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::ReadBody(
    IRedFactionOriginalAIRouteBackend& Backend, FRedFactionOriginalAIRouteBody& OutBody,
    const uint64 ExpectedOwner) const
{
    const uint64 Epoch = MutationEpoch;
    if (!NavigationScene.IsValid() || !NavigationScene->IsInitialized() ||
        NavigationScene->InitializationEpoch != SceneInitializationEpoch)
    {
        return ERedFactionOriginalAIRouteResult::OwnerChanged;
    }
    if (!Backend.GetCurrentBody(OutBody) || MutationEpoch != Epoch || !OutBody.OwnerToken ||
        (ExpectedOwner && ExpectedOwner != OutBody.OwnerToken))
    {
        return ERedFactionOriginalAIRouteResult::OwnerChanged;
    }
    if (!NavigationScene.IsValid() || !NavigationScene->IsInitialized() ||
        NavigationScene->InitializationEpoch != SceneInitializationEpoch ||
        (!OutBody.bPanicMode && OutBody.AvoidMode != 7 && OutBody.AvoidMode != 12))
        return ERedFactionOriginalAIRouteResult::OwnerChanged;
    if (!OutBody.bOrdinaryGrounded) return ERedFactionOriginalAIRouteResult::Unsupported;
    if (!RedFactionOriginalAIRoutePrivate::Finite(OutBody.RawPosition) || !RedFactionOriginalAIRoutePrivate::Finite(OutBody.RawReferencePosition) ||
        !FMath::IsFinite(OutBody.Radius) || !FMath::IsFinite(OutBody.Height) ||
        OutBody.Radius < 0.0f || OutBody.Height < 0.0f ||
        !FMath::IsFinite(OutBody.NativeArrivalDistance) || OutBody.NativeArrivalDistance <= 0.0f)
    {
        return ERedFactionOriginalAIRouteResult::Unavailable;
    }
    return ERedFactionOriginalAIRouteResult::Following;
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::BuildPanicRoute(
    IRedFactionOriginalAIRouteBackend& Backend)
{
    if (!bInitialized) return ERedFactionOriginalAIRouteResult::Unavailable;
    ++MutationEpoch;
    FRedFactionOriginalAIRouteBody Body;
    const ERedFactionOriginalAIRouteResult Status = ReadBody(Backend, Body, BoundOwner);
    if (Status != ERedFactionOriginalAIRouteResult::Following) return Status;
    if (!Body.bPanicMode) return ERedFactionOriginalAIRouteResult::Unsupported;
    BoundOwner = Body.OwnerToken;
    bHostOperationInterrupted = false; // explicit new request, not automatic renewal
    const uint64 Epoch = MutationEpoch;
    const auto Result = Build(Backend, Body);
    if (MutationEpoch == Epoch && IsInitialized() && Result != ERedFactionOriginalAIRouteResult::Following &&
        Result != ERedFactionOriginalAIRouteResult::NoRoute) bHostOperationInterrupted = true;
    return Result;
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::Build(
    IRedFactionOriginalAIRouteBackend& Backend, const FRedFactionOriginalAIRouteBody& Body)
{
    const uint64 Epoch = MutationEpoch;
    // Keep storage alive if a host callback retires its last published owner.
    const TSharedPtr<FRedFactionOriginalAINavigationScene> ActiveScene = NavigationScene;
    // Sequential AI requests share native scratch. Host callback reentry must
    // not combine two partially evaluated requests. This epoch is not a route binding.
    const uint64 ScratchEpoch = ++ActiveScene->ScratchMutationEpoch;
    TArray<FNode>& Nodes = ActiveScene->Nodes;
    if (!bDimensionsInitialized)
    {
        // 4033C0 initializes both embedded nodes from the body's model dimensions.
        Start.OriginalRadius = Start.Radius = End.OriginalRadius = End.Radius = Body.Radius;
        Start.Height = End.Height = Body.Height;
        bDimensionsInitialized = true;
    }
    Start.Original = Start.Working = Body.RawPosition;
    Start.Neighbors.Reset();
    End.GroundExclusion = 0;
    End.Neighbors.Reset();
    if (Nodes.IsValidIndex(SecondHint)) End.Neighbors.Add(SecondHint);

    // 518210/5182C0: keep original and adjusted positions distinct.
    for (FNode& Node : Nodes)
    {
        Node.bBlocked = Node.GroundExclusion != 0 || Body.Radius > Node.Radius || Body.Height > Node.Height;
        if (!Node.bBlocked)
        {
            Node.Working = Node.Original;
            Node.Working.Y = static_cast<float>(static_cast<double>(Node.Original.Y) -
                static_cast<double>(Node.Height) * 0.5 + Body.Height);
        }
    }
    int32 Anchor = FirstHint;
    if (Nodes.IsValidIndex(FirstHint))
    {
        Start.Neighbors.Add(FirstHint);
        if (Nodes.IsValidIndex(SecondHint)) Start.Neighbors.Add(SecondHint);
    }
    else
    {
        // 518320: radius fifty in raw RF units, stable source-order ties,
        // retrying the next nearest candidate after a completed blocked sweep.
        for (FNode& Node : Nodes)
        {
            Node.bExcluded = Node.bBlocked;
            if (!Node.bBlocked)
            {
                Node.CachedDistanceSquared = RedFactionOriginalAIRoutePrivate::DistanceSquared(Start.Working, Node.Working);
                Node.bExcluded = Node.CachedDistanceSquared > 2500.0f;
            }
        }
        for (;;)
        {
            Anchor = INDEX_NONE;
            for (int32 Index = 0; Index < Nodes.Num(); ++Index)
            {
                if (!Nodes[Index].bExcluded && (Anchor == INDEX_NONE ||
                    Nodes[Index].CachedDistanceSquared < Nodes[Anchor].CachedDistanceSquared))
                {
                    Anchor = Index;
                }
            }
            if (Anchor == INDEX_NONE) return ERedFactionOriginalAIRouteResult::NoRoute;
            const FVector3f Working = Nodes[Anchor].Working;
            bool bClear = false;
            const bool bAvailable = Backend.SphereClearance(Working, Start.Working, Body.Radius, 0x45u, bClear);
            FRedFactionOriginalAIRouteBody CurrentBody;
            const ERedFactionOriginalAIRouteResult CurrentStatus = ReadBody(Backend, CurrentBody, Body.OwnerToken);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (ActiveScene->ScratchMutationEpoch != ScratchEpoch) return ERedFactionOriginalAIRouteResult::Unavailable;
            if (CurrentStatus != ERedFactionOriginalAIRouteResult::Following) return CurrentStatus;
            if (!bAvailable) return ERedFactionOriginalAIRouteResult::Unavailable;
            if (bClear) break;
            Nodes[Anchor].bExcluded = true;
        }
        Start.Neighbors.Add(Anchor);
    }
    TArray<int32> Choices;
    for (const int32 Neighbor : Nodes[Anchor].Neighbors)
    {
        if (!Nodes[Neighbor].bBlocked) Choices.Add(Neighbor);
    }
    const auto AfterRandom = [this, &Backend, &Body, &ActiveScene, Epoch, ScratchEpoch](const bool bAvailable)
    {
        if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
        // A successful draw remains consumed even if a later source query fails.
        // Never continue an old partially-mutated route after provider recovery.
        if (!bAvailable) bHostOperationInterrupted = true;
        if (ActiveScene->ScratchMutationEpoch != ScratchEpoch)
        {
            bHostOperationInterrupted = true;
            return ERedFactionOriginalAIRouteResult::Unavailable;
        }
        FRedFactionOriginalAIRouteBody CurrentBody;
        const auto Status = ReadBody(Backend, CurrentBody, Body.OwnerToken);
        if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
        if (ActiveScene->ScratchMutationEpoch != ScratchEpoch)
        {
            bHostOperationInterrupted = true;
            return ERedFactionOriginalAIRouteResult::Unavailable;
        }
        if (Status != ERedFactionOriginalAIRouteResult::Following)
        {
            bHostOperationInterrupted = true;
            return Status;
        }
        return bAvailable ? ERedFactionOriginalAIRouteResult::Following : ERedFactionOriginalAIRouteResult::Unavailable;
    };
    uint32 RawChoice = 0;
    auto RandomStatus = AfterRandom(Backend.RawRandom(RawChoice));
    if (RandomStatus != ERedFactionOriginalAIRouteResult::Following) return RandomStatus;
    const uint32 Choice = RawChoice % static_cast<uint32>(Choices.Num() + 1);
    const int32 Destination = Choice == static_cast<uint32>(Choices.Num()) ? Anchor : Choices[static_cast<int32>(Choice)];
    const FNode ChosenNode = Nodes[Destination];
    float Radial = 0.0f;
    RandomStatus = AfterRandom(Backend.RandomFloat(0.0f, ChosenNode.Radius - Body.Radius, Radial));
    if (RandomStatus != ERedFactionOriginalAIRouteResult::Following) return RandomStatus;
    float Angle = 0.0f;
    RandomStatus = AfterRandom(Backend.RandomFloat(0.0f, 6.283185482025146f, Angle));
    if (RandomStatus != ERedFactionOriginalAIRouteResult::Following) return RandomStatus;
    End.Working = FVector3f(
        static_cast<float>(static_cast<double>(FMath::Cos(Angle)) * Radial + ChosenNode.Original.X),
        ChosenNode.Working.Y,
        static_cast<float>(static_cast<double>(FMath::Sin(Angle)) * Radial + ChosenNode.Original.Z));
    if (!RedFactionOriginalAIRoutePrivate::Finite(End.Working)) return ERedFactionOriginalAIRouteResult::Unavailable;
    // 518D30 publishes the sampled working point into the endpoint's original point.
    End.Original = End.Working;
    End.Neighbors.Reset();
    End.Neighbors.Add(Destination);
    Path.Reset();
    Path.Add(StartNode);
    if (Choice != static_cast<uint32>(Choices.Num()))
    {
        Path.Add(Anchor);
        Path.Add(Destination);
    }
    Path.Add(EndNode);
    PreviousIndex = 0;
    CurrentIndex = 1;
    PreviousReference = Body.RawReferencePosition;
    EndpointSnapshot = End.Original;
    return ERedFactionOriginalAIRouteResult::Following;
}

int32 FRedFactionOriginalAIRoute::ClassifyPoint(
    const FRedFactionOriginalAIRouteBody& Body, FNode& Node, const bool bSharedNode)
{
    if (bSharedNode && NavigationScene.IsValid()) ++NavigationScene->ScratchMutationEpoch;
    // 40E830's half-height adjustment differs from 518210's full agent-height adjustment.
    const float HalfHeight = static_cast<float>(static_cast<double>(Node.Height) * 0.5);
    Node.Working = Node.Original;
    Node.Working.Y = static_cast<float>(static_cast<double>(Node.Original.Y) - HalfHeight +
        static_cast<double>(Body.Height) * 0.5);
    Node.CachedDistanceSquared = RedFactionOriginalAIRoutePrivate::DistanceSquared(Body.RawPosition, Node.Working);
    if (Body.RawPosition.Y > static_cast<double>(Node.Original.Y) + HalfHeight ||
        Body.RawPosition.Y < static_cast<double>(Node.Original.Y) - HalfHeight) return 2;
    const float NodeRadiusSquared = Node.Radius * Node.Radius;
    const float BodyRadiusSquared = Body.Radius * Body.Radius;
    FVector3f Horizontal = Node.Original;
    Horizontal.Y = Body.RawPosition.Y;
    const float HorizontalDistance = RedFactionOriginalAIRoutePrivate::DistanceSquared(Horizontal, Body.RawPosition);
    if (HorizontalDistance < static_cast<double>(NodeRadiusSquared) - BodyRadiusSquared) return 0;
    if (HorizontalDistance >= static_cast<double>(NodeRadiusSquared) + BodyRadiusSquared) return 2;
    return 1;
}

void FRedFactionOriginalAIRoute::UpdateHints()
{
    if (!Path.IsValidIndex(CurrentIndex)) return;
    if (Path[CurrentIndex] == EndNode)
    {
        if (End.Neighbors.Num() == 1 || End.Neighbors.Num() == 2)
        {
            FirstHint = End.Neighbors[0];
            SecondHint = End.Neighbors.Num() == 2 ? End.Neighbors[1] : INDEX_NONE;
        }
    }
    else
    {
        FirstHint = Path[PreviousIndex];
        SecondHint = Path[CurrentIndex];
    }
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::Update(
    IRedFactionOriginalAIRouteBackend& Backend, FVector3f& OutTarget)
{
    OutTarget = FVector3f::ZeroVector;
    if (!bInitialized || bHostOperationInterrupted) return ERedFactionOriginalAIRouteResult::Unavailable;
    if (!HasRoute()) return ERedFactionOriginalAIRouteResult::NoRoute;
    ++MutationEpoch;
    FRedFactionOriginalAIRouteBody Body;
    ERedFactionOriginalAIRouteResult Status = ReadBody(Backend, Body, BoundOwner);
    if (Status != ERedFactionOriginalAIRouteResult::Following) return Status;
    const uint64 Epoch = MutationEpoch;
    FNode* Current = ResolveNode(Path[CurrentIndex]);
    if (!Current) return ERedFactionOriginalAIRouteResult::Unavailable;
    FVector3f ReferenceAtNodeHeight = Body.RawReferencePosition;
    ReferenceAtNodeHeight.Y = Current->Original.Y;
    const float ArrivalDistance = Body.NativeArrivalDistance;
    const float NearDistance = FMath::Min(RedFactionOriginalAIRoutePrivate::Distance(Body.RawPosition, Target),
        RedFactionOriginalAIRoutePrivate::Distance(Current->Original, ReferenceAtNodeHeight));
    if (bAtFullSegment && (NearDistance < ArrivalDistance || ClassifyPoint(Body, *Current, Path[CurrentIndex] >= 0) == 0))
    {
        bAtFullSegment = false;
        if (Body.bMultiplayerOrSplit)
        {
            uint32 RawToggle = 0;
            const bool bRandomAvailable = Backend.RawRandom(RawToggle);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (!bRandomAvailable) bHostOperationInterrupted = true;
            Status = ReadBody(Backend, Body, BoundOwner);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (Status != ERedFactionOriginalAIRouteResult::Following)
            {
                bHostOperationInterrupted = true;
                return Status;
            }
            if (!bRandomAvailable) return ERedFactionOriginalAIRouteResult::Unavailable;
            if ((RawToggle % 2u) != 0) Backend.ToggleStrafe();
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            Status = ReadBody(Backend, Body, BoundOwner);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (Status != ERedFactionOriginalAIRouteResult::Following)
            {
                bHostOperationInterrupted = true;
                return Status;
            }
        }
        if (Body.AvoidMode == 7 || Body.AvoidMode == 12)
        {
            Status = ReplanAvoid(Backend, Body);
            if (Status != ERedFactionOriginalAIRouteResult::Following) return Status;
        }
        else if (CurrentIndex >= Path.Num() - 1)
        {
            if (Path.Last() == EndNode) UpdateHints();
            else { FirstHint = Path[CurrentIndex]; SecondHint = INDEX_NONE; }
            // Do not retain node references across the common arrival callback.
            bool bRenew = false;
            const bool bArrivalAvailable = Backend.OnArrival(bRenew);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (!bArrivalAvailable) bHostOperationInterrupted = true;
            Status = ReadBody(Backend, Body, BoundOwner);
            if (MutationEpoch != Epoch || !IsInitialized()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (Status != ERedFactionOriginalAIRouteResult::Following)
            {
                bHostOperationInterrupted = true;
                return Status;
            }
            if (!bArrivalAvailable) return ERedFactionOriginalAIRouteResult::Unavailable;
            if (!bRenew) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            Status = Build(Backend, Body);
            if (Status != ERedFactionOriginalAIRouteResult::Following)
            {
                if (MutationEpoch == Epoch && IsInitialized() && Status != ERedFactionOriginalAIRouteResult::NoRoute)
                    bHostOperationInterrupted = true;
                return Status;
            }
        }
        else
        {
            PreviousIndex = CurrentIndex;
            ++CurrentIndex;
            UpdateHints();
        }
    }
    // No hint yet: the body stands outside the route's first node and walks there,
    // see FRedFactionNativeDirectedRoute::Update.
    if (!HasRoute()) return ERedFactionOriginalAIRouteResult::NoRoute;
    Current = ResolveNode(Path[CurrentIndex]);
    const FNode* Previous = ResolveNode(Path[PreviousIndex]);
    if (!Current || !Previous) return ERedFactionOriginalAIRouteResult::Unavailable;
    const FVector3f Segment = RedFactionOriginalAIRoutePrivate::Subtract(Current->Original, Previous->Original);
    // (current - previous) cross RF up; 559300 uses unit X for a zero vector.
    const FVector3f LateralDirection = RedFactionOriginalAIRoutePrivate::NormalizeOrUnitX(FVector3f(-Segment.Z, 0.0f, Segment.X));
    const float Clearance = FMath::Max(0.0f, FMath::Min(Current->Radius, Previous->Radius) - Body.Radius);
    const FVector3f LateralOffset = RedFactionOriginalAIRoutePrivate::Multiply(LateralDirection, Clearance * Lateral);
    Target = RedFactionOriginalAIRoutePrivate::Add(Current->Original, LateralOffset);
    Target.Y = Body.RawReferencePosition.Y;
    if (!bAtFullSegment)
    {
        const float SegmentLength = RedFactionOriginalAIRoutePrivate::Distance(Current->Original, Previous->Original);
        if (SegmentLength > 0.0f)
        {
            const float PreviousClearance = FMath::Max(0.0f, Previous->Radius - Body.Radius);
            const float Alpha = FMath::Clamp(PreviousClearance / SegmentLength, 0.0f, 1.0f);
            Target = RedFactionOriginalAIRoutePrivate::Add(RedFactionOriginalAIRoutePrivate::Add(Previous->Original, RedFactionOriginalAIRoutePrivate::Multiply(Segment, Alpha)), LateralOffset);
            Target.Y = Body.RawReferencePosition.Y;
            const float NearInterpolation = FMath::Min(RedFactionOriginalAIRoutePrivate::Distance(Body.RawPosition, Target),
                RedFactionOriginalAIRoutePrivate::Distance(Body.RawReferencePosition, Target));
            if (ArrivalDistance > NearInterpolation)
            {
                Target = RedFactionOriginalAIRoutePrivate::Add(Current->Original, LateralOffset);
                Target.Y = Body.RawReferencePosition.Y;
                if (Body.AvoidMode == 7 || Body.AvoidMode == 12)
                {
                    FirstHint = Path[PreviousIndex];
                    SecondHint = Path[CurrentIndex];
                }
                bAtFullSegment = true;
            }
        }
    }
    if (!RedFactionOriginalAIRoutePrivate::Finite(Target)) return ERedFactionOriginalAIRouteResult::Unavailable;
    OutTarget = Target;
    return ERedFactionOriginalAIRouteResult::Following;
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::BuildAvoidRoute(IRedFactionOriginalAIRouteBackend& Backend)
{
    FRedFactionOriginalAIRouteBody Body;
    const auto Status = ReadBody(Backend, Body, BoundOwner);
    if (Status != ERedFactionOriginalAIRouteResult::Following) return Status;
    if (Body.AvoidMode != 7 && Body.AvoidMode != 12) return ERedFactionOriginalAIRouteResult::Unsupported;
    BoundOwner = Body.OwnerToken;
    return ReplanAvoid(Backend, Body, false);
}

ERedFactionOriginalAIRouteResult FRedFactionOriginalAIRoute::ReplanAvoid(
    IRedFactionOriginalAIRouteBackend& Backend, const FRedFactionOriginalAIRouteBody& Body, bool Reached)
{
    using E = ERedFactionOriginalAIRouteResult;
    // 40F320 uses the reached node as the sole new hint, never ordinary advance.
    if (Reached)
    {
        FirstHint = Path[CurrentIndex];
        SecondHint = INDEX_NONE;
    }
    const auto Scene = NavigationScene;
    uint64 Epoch = MutationEpoch;
    const auto Current = [&]() { return Epoch == MutationEpoch && IsInitialized() && NavigationScene == Scene; };
    FVector3f Avoid;
    float Threshold = 0;
    if (!Backend.ReadAvoidTarget(Avoid, Threshold) || !Current()) return E::Unavailable;
    const auto ReadNow = [&](int32& Now)
    { return Backend.ReadAvoidClock(Now) ? E::Following : E::Unavailable; };
    const auto ResetResult = ResetNative(ReadNow);
    if (ResetResult.Status != E::Following) return ResetResult.Status;
    Epoch = MutationEpoch;
    if (!Current()) return E::OwnerChanged;
    TArray<FVector3f> Points;
    TArray<int32> Ids;
    float Cost = 0;
    const auto Clearance = [&](const FVector3f& A,const FVector3f& B,float Radius,bool& Clear)
    { return Current() && Backend.SphereClearance(A,B,Radius,0x45u,Clear) && Current(); };
    const E Result = FRedFactionNativeAvoidGraph::Search(*Scene,Body.RawPosition,Avoid,
        Body.Radius,Body.Height,FirstHint,SecondHint,Threshold,Clearance,Points,Cost,&Ids);
    if (!Current()) return E::OwnerChanged;
    if (Result != E::Following && Result != E::NoRoute) return Result;
    if (Ids.Num() >= 2)
    {
        int32 Now = 0;
        if (!Backend.ReadAvoidClock(Now) || !Current()) return E::Unavailable;
        Start.Original = Start.Working = Body.RawPosition;
        Start.Radius = Start.OriginalRadius = Body.Radius;
        Start.Height = Body.Height;
        Path = MoveTemp(Ids);
        PreviousIndex = 0;
        CurrentIndex = 1;
        NativeControls.WaitDeadline134 = FRedFactionNativeDeadline::Arm(Now,0);
        NativeControls.bWaitDeadlineKnown = true;
        PreviousReference = Body.RawReferencePosition;
    }
    if (!Reached) return Path.Num() >= 2 ? E::Following : E::NoRoute;
    if (Path.Num() <= 2)
    {
        if (!Backend.ArmAvoidRetry() || !Current()) return E::Unavailable;
        const auto ShortReset = ResetNative(ReadNow);
        return ShortReset.Status == E::Following ? E::NoRoute : ShortReset.Status;
    }
    bAtFullSegment = false;
    PreviousIndex = 1;
    CurrentIndex = 2;
    return E::Following;
}
