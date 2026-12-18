#pragma once
#include "RedFactionOriginalAIRoute.h"

// Native40E030/518BE0 operate on the same embedded route as panic. This
// request adds no second persistent route, hint list or navigation owner.
struct FRedFactionNativeDirectedRouteInputs
{
    int32 NativeMode = 10;
    int32 NativeSecondary = 12;
    //40FD80/40E5B0 compare runtime allocation addresses to visit each edge.
    //The host has no RF heap addresses. This explicit stable source-node
    //ordering adapter preserves deterministic edge orientation and ties.
    bool bUseStableHostNodeOrder = false;
};
enum class ERedFactionNativeDirectedRoutePhase : uint32
{
    Cleanup = 1u, EndStored = 2u, Inputs = 4u, RequestPrepared = 8u,
    EndpointResolved = 16u, PathInstalled = 32u, WaitArmed = 64u, ReferenceCopied = 128u
};
struct FRedFactionNativeDirectedRouteResult
{
    ERedFactionOriginalAIRouteResult Status = ERedFactionOriginalAIRouteResult::Unavailable;
    FString Diagnostic;
    // Native bool admission is separate from incomplete host effects. Known
    // accepted paths still let the caller perform its independent mode writes.
    bool bNativeResultKnown = false;
    bool bNativeAccepted = false;
    bool bEffectsComplete = false;
    uint32 CompletedPhases = 0;
    float ParentCostSum = 0.0f;
    bool bHasParentCostSum = false;
    bool bUsedStableHostNodeOrder = false;
};
class IRedFactionNativeDirectedRouteBackend : public IRedFactionOriginalAIRouteBackend
{
public:
    // These operations require the current body/source owner, not a navigation
    // scene, pose, live movement tick, or host startup-unpaused condition.
    virtual ERedFactionOriginalAIRouteResult CaptureDirectedOwner(uint64& OutOwner) = 0;
    virtual ERedFactionOriginalAIRouteResult CheckDirectedOwner(uint64 ExpectedOwner) = 0;
    virtual bool ReadDirectedInputs(FRedFactionNativeDirectedRouteInputs& Out) = 0;
    virtual bool ReadDirectedBuildBody(FRedFactionOriginalAIRouteBody& OutBody) = 0;
    virtual bool ReadDirectedOwnerPosition(FVector3f& OutRawPoint) = 0;
    virtual bool ReadDirectedReferencePosition(FVector3f& OutRawPoint) = 0;
    virtual bool ReadDirectedAttackRange(float& OutRangeRF) = 0;
    virtual bool EnsureDirectedSourceScene() = 0;
    // Only mode3 resolves an entity for the direct-route endpoint dimensions.
    // Known NULL returns true with0/0; unavailable resolution returns false.
    virtual bool ReadDirectedTargetDimensions(float& OutRadiusRF, float& OutHeightRF) = 0;
    virtual bool ReadDirectedNativeNow(int32& OutMilliseconds) = 0;
    virtual bool ClearDirectedScriptedAnimationContext() = 0; //40BCF0, before admission.
    virtual bool ReadDirectedDestination(FVector3f& OutRawPoint) = 0;
    //40FD80's fallback4D0650 query: node working→requested target,2.5,mask1.
    //Availability is separate from the native blocked boolean.
    virtual bool DirectedPointObstruction(const FVector3f& Start, const FVector3f& End,
        float FilterRadiusRF, uint32 PublicMask, bool& OutBlocked) = 0;
    //40F320 mode10 failures write secondary12 then arm1000. The backend owns
    //those AI fields/timestamps; the core then resets the same route.
    virtual bool CommitDirectedRetry() = 0;
    //409950's common prefix then case10 secondary0, no random panic renewal.
    virtual bool CommitDirectedArrival(FRedFactionOriginalAIRouteResetReceipt& OutReset) = 0;
};
//Pointer identity distinguishes two legitimate commands with identical values.
//The opaque strong ticket cannot be rebound to a later request at the same slot.
struct FRedFactionNativeDirectedRouteBuildTicket
{
    TSharedPtr<const FRedFactionNativeDirectedRouteBuildContinuation> Request;
    bool IsSet() const { return Request.IsValid(); }
};
class FRedFactionNativeDirectedRoute
{
public:
    //518510: threshold is already squared; a closest point equal to Start
    //admits escape even when Start lies inside the exclusion distance.
    static bool EvaluateAvoidSegment(const FVector3f& Avoid, const FVector3f& Start,
        const FVector3f& End, float SquaredThreshold, bool& OutAdmitted);
    static FRedFactionNativeDirectedRouteResult BeginBuild(FRedFactionOriginalAIRoute& Route,
        IRedFactionNativeDirectedRouteBackend& Backend, const FVector3f& Destination,
        FRedFactionNativeDirectedRouteBuildTicket& OutTicket);
    static FRedFactionNativeDirectedRouteResult ContinueBuild(FRedFactionOriginalAIRoute& Route,
        IRedFactionNativeDirectedRouteBackend& Backend, const FRedFactionNativeDirectedRouteBuildTicket& Ticket);
    //Compatibility entry: this is explicitly a NEW request, never an implicit
    //retry of a suspended attempt. Owned Goto uses Begin/Continue and a ticket.
    static FRedFactionNativeDirectedRouteResult Build(FRedFactionOriginalAIRoute& Route,
        IRedFactionNativeDirectedRouteBackend& Backend, const FVector3f& Destination);
    static ERedFactionOriginalAIRouteResult Update(FRedFactionOriginalAIRoute& Route,
        IRedFactionNativeDirectedRouteBackend& Backend, FVector3f& OutTarget, FString& OutError);
private:
    static FRedFactionNativeDirectedRouteResult BeginBuildInternal(FRedFactionOriginalAIRoute& Route,
        IRedFactionNativeDirectedRouteBackend& Backend, const FVector3f& Destination,
        FRedFactionNativeDirectedRouteBuildTicket& OutTicket, bool PreserveUpdate);
    using FNode = FRedFactionOriginalAINavigationScene::FNode;
    static constexpr int32 StartNode = -2;
    static constexpr int32 EndNode = -3;
    static FNode* Node(FRedFactionOriginalAIRoute& Route, int32 Id);
    static int32 Classify(FNode& Node, const FVector3f& Point, float Radius, float Height);
    static int32 Corridor(const FNode& A, const FNode& B, const FVector3f& Point,
        float Radius, float& OutDistanceSquared);
    static bool TraceParents(FRedFactionOriginalAIRoute& Route, int32 Goal,
        float& OutCost, FString& OutError);
};
