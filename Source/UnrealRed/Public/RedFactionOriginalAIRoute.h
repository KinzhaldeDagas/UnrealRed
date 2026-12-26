#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

// All vectors below use raw RF coordinates and metres, not Unreal world coordinates.
struct FRedFactionOriginalAIRouteBody
{
    uint64 OwnerToken = 0;
    FVector3f RawPosition = FVector3f::ZeroVector;
    FVector3f RawReferencePosition = FVector3f::ZeroVector;
    float Radius = 0.0f;
    float Height = 0.0f;
    bool bOrdinaryGrounded = false;
    bool bPanicMode = false;
    int32 AvoidMode = INDEX_NONE;
    bool bMultiplayerOrSplit = false;
    float NativeArrivalDistance = 0.30000001192092896f;
};

enum class ERedFactionOriginalAIRouteResult : uint8
{
    Following,
    NoRoute,
    Unavailable,
    Unsupported,
    OwnerChanged
};

class FRedFactionOriginalAIRoute;
struct FRedFactionNativeDirectedRouteBuildContinuation;
struct FRedFactionNativeDirectedRouteUpdateContinuation;

// A receipt is accepted only for this value owner's exact single reset. It is
// not permission to adopt a callback's arbitrary later route publication.
struct FRedFactionOriginalAIRouteResetReceipt
{
    const FRedFactionOriginalAIRoute* Route = nullptr;
    uint64 BeforeEpoch = 0;
    uint64 AfterEpoch = 0;
    uint64 OwnerToken = 0;
    bool bReset = false;
    bool bEffectsComplete = false;
};

struct FRedFactionOriginalAIRouteNativeControls
{
    int32 DecisionDeadline11C = -1;
    int32 WaitDeadline134 = -1;
    bool bDecisionDeadlineKnown = false;
    bool bWaitDeadlineKnown = false;
    FVector3f WaitingFacing138 = FVector3f::ZeroVector;
    int32 MoverWaitHandle144 = -1;
    int32 Opaque128 = 0;
    int32 Opaque12C = 0;
    bool bOutput170 = false;
    float Intermediate160 = 0.0f;
};
struct FRedFactionOriginalAIRouteResetResult
{
    ERedFactionOriginalAIRouteResult Status = ERedFactionOriginalAIRouteResult::Unavailable;
    FRedFactionOriginalAIRouteResetReceipt Receipt;
    FString Diagnostic;
};

class IRedFactionOriginalAIRouteBackend
{
public:
    virtual ~IRedFactionOriginalAIRouteBackend() = default;
    virtual bool GetCurrentBody(FRedFactionOriginalAIRouteBody& OutBody) = 0;
    // Availability is separate from a completed blocked query. Native 518590 sweeps
    // from the node's working position to the body start with flags 0x45.
    virtual bool SphereClearance(const FVector3f& NodeWorking, const FVector3f& BodyStart,
        float Radius, uint32 Flags, bool& OutClear) = 0;
    // False is a host-provider interruption, never a fabricated random value.
    virtual bool RandomFloat(float Minimum, float Maximum, float& OutValue) = 0;
    virtual bool RawRandom(uint32& OutValue) = 0;
    virtual void ToggleStrafe() = 0;
    // Runs 409950's common prelude and any external callbacks, but not route renewal.
    // Availability is distinct from a completed decision not to renew.
    virtual bool OnArrival(bool& OutRenew) = 0;
    virtual bool ReadAvoidTarget(FVector3f&, float&) { return false; }
    virtual bool ReadAvoidClock(int32&) { return false; }
    virtual bool ArmAvoidRetry() { return false; }
};

class UNREALRED_API FRedFactionOriginalAINavigationScene
{
public:
    bool Initialize(TConstArrayView<FRedFactionNavigationPoint> SourcePoints, FString& OutError);
    bool IsInitialized() const { return bInitialized; }
    // Enable_Navpoint. A radius of zero closes the point to new routes.
    void SetPointRadius(int32 PointIndex, float Radius)
    {
        if (Nodes.IsValidIndex(PointIndex)) Nodes[PointIndex].OriginalRadius = Nodes[PointIndex].Radius = Radius;
    }

private:
    friend class FRedFactionOriginalAIRoute;
    friend class FRedFactionNativeDirectedRoute;
    friend class FRedFactionNativeAvoidGraph;
    friend struct FRedFactionNativeDirectedRouteBuildContinuation;
    friend struct FRedFactionNativeDirectedRouteUpdateContinuation;
    struct FNode
    {
        FVector3f Original = FVector3f::ZeroVector;
        FVector3f Working = FVector3f::ZeroVector;
        float OriginalRadius = 0.0f;
        float Radius = 0.0f;
        float Height = 0.0f;
        float CachedDistanceSquared = 0.0f;
        uint32 GroundExclusion = 0;
        TArray<int32> Neighbors;
        bool bBlocked = false;
        bool bExcluded = false;
        // Native graph search scratch: parent+60 and queued byte54. Popping
        // an open node does not clear queued or mark that node closed.
        int32 SearchParent = INDEX_NONE;
        bool bSearchQueued = false;
    };
    TArray<FNode> Nodes;
    uint64 InitializationEpoch = 0;
    uint64 ScratchMutationEpoch = 0;
    bool bInitialized = false;
};

class UNREALRED_API FRedFactionOriginalAIRoute
{
public:
    FRedFactionOriginalAIRoute() = default;
    FRedFactionOriginalAIRoute(const FRedFactionOriginalAIRoute&) = delete;
    FRedFactionOriginalAIRoute& operator=(const FRedFactionOriginalAIRoute&) = delete;
    FRedFactionOriginalAIRoute(FRedFactionOriginalAIRoute&&) = delete;
    FRedFactionOriginalAIRoute& operator=(FRedFactionOriginalAIRoute&&) = delete;
    // Native hints are source indices. INDEX_NONE means the native null pointer.
    // The caller supplies retained AI initialization values, never a new per-panic draw.
    bool Initialize(TSharedPtr<FRedFactionOriginalAINavigationScene> SourceScene, float NativeLateral,
        int32 InitialHint, int32 InitialSecondHint, FString& OutError);
    //4033C0's retained value initialization is independent of graph readiness.
    bool InitializeNativeValues(uint64 OwnerToken, float NativeLateral, int32 InitialHint,
        int32 InitialSecondHint, float RadiusRF, float HeightRF, FString& OutError);
    bool HasNativeValueInitialization() const { return bNativeValuesInitialized; }
    //First host scene attachment preserves an already committed native entry
    //prefix. It is not Route.Initialize/Reset or a new native attempt.
    bool BindSourceScene(TSharedPtr<FRedFactionOriginalAINavigationScene> SourceScene, float NativeLateral,
        int32 InitialHint, int32 InitialSecondHint, uint64 ExpectedMutationEpoch,
        uint64 ExpectedOwner, FString& OutError);
    void Reset();
    //40DC00's two Arm(0) calls each read the process clock. A missing host
    //sample retains the ordered frontier; Resume never repeats a completed arm.
    FRedFactionOriginalAIRouteResetResult ResetNative(
        TFunctionRef<ERedFactionOriginalAIRouteResult(int32&)> ReadNativeNow);
    FRedFactionOriginalAIRouteResetResult ResumeNativeReset(
        const FRedFactionOriginalAIRouteResetReceipt& Receipt,
        TFunctionRef<ERedFactionOriginalAIRouteResult(int32&)> ReadNativeNow);
    bool AcceptOwnReset(const FRedFactionOriginalAIRouteResetReceipt& Receipt,
        uint64 ExpectedBeforeEpoch, uint64 ExpectedOwner) const;
    uint64 GetMutationEpoch() const { return MutationEpoch; }
    FRedFactionOriginalAIRouteNativeControls GetNativeControls() const { return NativeControls; }
    // Host lifetime retirement releases the shared scene; unlike native Reset.
    void Retire();
    ERedFactionOriginalAIRouteResult BuildAvoidRoute(IRedFactionOriginalAIRouteBackend& Backend);
    ERedFactionOriginalAIRouteResult BuildPanicRoute(IRedFactionOriginalAIRouteBackend& Backend);
    ERedFactionOriginalAIRouteResult Update(IRedFactionOriginalAIRouteBackend& Backend, FVector3f& OutTarget);
    bool IsInitialized() const
    {
        return bInitialized && NavigationScene.IsValid() && NavigationScene->IsInitialized() &&
            NavigationScene->InitializationEpoch == SceneInitializationEpoch;
    }
    bool HasPendingDirectedUpdate() const { return PendingDirectedUpdate.IsValid(); }
    bool HasSceneIndependentDirectedRoute() const { return bDirectedSyntheticSceneIndependent && HasRoute(); }
    bool HasRoute() const { return Path.IsValidIndex(CurrentIndex) && Path.IsValidIndex(PreviousIndex); }
    int32 GetCurrentIndex() const { return CurrentIndex; }
    int32 GetPreviousIndex() const { return PreviousIndex; }
    int32 GetPathCount() const { return Path.Num(); }
    int32 GetFirstHint() const { return FirstHint; }
    int32 GetSecondHint() const { return SecondHint; }
    FVector3f GetTarget() const { return Target; }

private:
    friend class FRedFactionNativeDirectedRoute;
    friend class FRedFactionNativeAvoidGraph;
    friend struct FRedFactionNativeDirectedRouteBuildContinuation;
    friend struct FRedFactionNativeDirectedRouteUpdateContinuation;
    using FNode = FRedFactionOriginalAINavigationScene::FNode;
    static constexpr int32 StartNode = -2;
    static constexpr int32 EndNode = -3;
    FNode* ResolveNode(int32 Index);
    const FNode* ResolveNode(int32 Index) const;
    ERedFactionOriginalAIRouteResult ReadBody(IRedFactionOriginalAIRouteBackend& Backend,
        FRedFactionOriginalAIRouteBody& OutBody, uint64 ExpectedOwner = 0) const;
    ERedFactionOriginalAIRouteResult Build(IRedFactionOriginalAIRouteBackend& Backend,
        const FRedFactionOriginalAIRouteBody& Body);
    int32 ClassifyPoint(const FRedFactionOriginalAIRouteBody& Body, FNode& Node, bool bSharedNode = true);
    void UpdateHints();
    ERedFactionOriginalAIRouteResult ReplanAvoid(IRedFactionOriginalAIRouteBackend& Backend,
        const FRedFactionOriginalAIRouteBody& Body, bool Reached = true);

    TSharedPtr<FRedFactionOriginalAINavigationScene> NavigationScene;
    uint64 SceneInitializationEpoch = 0;
    TArray<int32> Path;
    FNode Start;
    FNode End;
    int32 PreviousIndex = INDEX_NONE;
    int32 CurrentIndex = INDEX_NONE;
    int32 FirstHint = INDEX_NONE;
    int32 SecondHint = INDEX_NONE;
    float Lateral = 0.0f;
    FVector3f Target = FVector3f::ZeroVector;
    FVector3f PreviousReference = FVector3f::ZeroVector;
    FVector3f EndpointSnapshot = FVector3f::ZeroVector;
    uint64 BoundOwner = 0;
    uint64 MutationEpoch = 0;
    FRedFactionOriginalAIRouteNativeControls NativeControls;
    uint8 NativeResetFrontier = 3;
    TSharedPtr<FRedFactionNativeDirectedRouteBuildContinuation> PendingDirectedBuild;
    TSharedPtr<FRedFactionNativeDirectedRouteUpdateContinuation> PendingDirectedUpdate;
    // Native RNG cannot fail. Once its host provider interrupts an operation,
    // retain the committed prefix until explicit Reset/new BuildPanicRoute.
    bool bHostOperationInterrupted = false;
    bool bDirectedSyntheticSceneIndependent = false;
    bool bNativeValuesInitialized = false;
    bool bAtFullSegment = true;
    bool bDimensionsInitialized = false;
    bool bInitialized = false;
};
