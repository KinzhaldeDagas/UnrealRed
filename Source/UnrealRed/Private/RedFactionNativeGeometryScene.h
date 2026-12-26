#pragma once

#include "CoreMinimal.h"

// All coordinates, planes and tolerances in this private scene use raw RF
// axes and units. Vertex indices are identity, including coincident vertices.
struct FRedFactionNativeGeometryFace
{
    FVector3f Normal = FVector3f(0.0f);
    float Distance = 0.0f;
    FVector3f BoundsMin = FVector3f(0.0f);
    FVector3f BoundsMax = FVector3f(0.0f);
    TArray<int32> Vertices;
    uint32 Flags = 0;
    int32 PortalValue = 0;
    int32 RoomIndex = INDEX_NONE;
    int32 SourceFaceIndex = INDEX_NONE;
    int32 SpatialNodeIndex = INDEX_NONE;
    bool bActive = true;
    bool bGeneratedLiquid = false;
};

struct FRedFactionNativeGeometryRoom
{
    int32 RoomId = INDEX_NONE;
    FVector3f BoundsMin = FVector3f(0.0f);
    FVector3f BoundsMax = FVector3f(0.0f);
    TArray<int32> Faces;
    TArray<int32> References;
    int32 TreeRoot = INDEX_NONE;
    float LiquidDepth = 0.0f;
    bool bSky = false;
    bool bDetail = false;
    bool bLiquid = false;
};

struct FRedFactionNativeGeometryNode
{
    FVector3f BoundsMin = FVector3f(0.0f);
    FVector3f BoundsMax = FVector3f(0.0f);
    TArray<int32> Faces;
    int32 HighChild = INDEX_NONE;
    int32 LowChild = INDEX_NONE;
};

struct FRedFactionNativeGeometryPortal
{
    int32 RoomA = INDEX_NONE;
    int32 RoomB = INDEX_NONE;
};

struct FRedFactionNativeGeometryScene
{
    TArray<FVector3f> Vertices;
    TArray<FRedFactionNativeGeometryFace> Faces;
    TArray<int32> GlobalFaces;
    TArray<FRedFactionNativeGeometryRoom> Rooms;
    TArray<FRedFactionNativeGeometryPortal> Portals;
    TArray<FRedFactionNativeGeometryNode> Nodes;
    FVector3f BoundsMin = FVector3f(0.0f);
    FVector3f BoundsMax = FVector3f(0.0f);
    // Current host Boolean topology can be snapped/reconstructed; keep this
    // authority boundary explicit instead of labeling that data native rings.
    bool bUsesHostTopologyAdapter = false;
};

struct FRedFactionNativeGeometryTrace
{
    float Fraction = 1.0f;
    FVector3f Normal = FVector3f(0.0f);
    int32 FaceIndex = INDEX_NONE;
    bool bLiquid = false;
};

bool FinalizeRedFactionNativeGeometryFace(
    FRedFactionNativeGeometryScene& Scene, int32 FaceIndex);
void RemoveRedFactionNativeGeometryFace(
    FRedFactionNativeGeometryScene& Scene, int32 FaceIndex);
void AttachRedFactionNativeGeometryFace(
    FRedFactionNativeGeometryScene& Scene, int32 FaceIndex, int32 RoomIndex);
void BuildRedFactionNativeGeometryTrees(FRedFactionNativeGeometryScene& Scene);
int32 FindRedFactionNativeGeometryRoom(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Point);
//Availability is distinct from nativeNULL/INDEX_NONE; strict provider domain
//rejects nonfinite consumed arithmetic instead of publishing a false miss.
bool TryFindRedFactionNativeGeometryRoom(const FRedFactionNativeGeometryScene& Scene,
    const FVector3f& Point, int32& OutRoom);
bool DoesRedFactionNativeGeometryCrossRoom(
    const FRedFactionNativeGeometryScene& Scene,
    const FVector3f& Start, const FVector3f& End);
bool TraceRedFactionNativeGeometryParticle(
    const FRedFactionNativeGeometryScene& Scene, int32& RoomIndex,
    const FVector3f& Start, const FVector3f& End, bool bLiquidEligible,
    FRedFactionNativeGeometryTrace& OutHit, int32 Depth = 0);
bool RebuildRedFactionNativeGeometryLiquids(
    FRedFactionNativeGeometryScene& Scene, FString& OutError);
// RF world-solid sweep with fixed AI flags 0x45. Coordinates/radius are raw RF.
bool IsRedFactionNativeGeometryAISphereClear(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End, float Radius);

struct FRedFactionNativeGeometrySphereContact
{
    FVector3f Position = FVector3f(0.0f);
    FVector3f Normal = FVector3f(0.0f);
    float Fraction = 1.0f;
    int32 HitCount = 0;
    int32 FaceIndex = INDEX_NONE;
    bool bEdge = false;
    //A process cache may return a face from a different retained solid.
    TSharedPtr<const FRedFactionNativeGeometryScene> FaceScene;
};

// 439220 -> 52F8D0, flags0x2000 and reset-maximum=true. Raw RF coordinates.
void TraceRedFactionNativeGeometryWeaponDropSphere(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End, float Radius, FRedFactionNativeGeometrySphereContact& OutContact);


//4D0220 publicmask1 ->query1 (world adds coordinatebit4). No alpha sampling,
//see-through/damage-specific filtering, sphere expansion or UE triangle trace.
bool IsRedFactionNativeGeometryPickupSegmentObstructed(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End);

//4D0220 publicmask3/internal0x21: sight ignores see-through face40, while
//damage face80 still obstructs. Inputs retain raw RF binary32 coordinates.
bool IsRedFactionNativeGeometrySightSegmentObstructed(
    const FRedFactionNativeGeometryScene& Scene, const FVector3f& Start,
    const FVector3f& End);

//569600 inclusive native segment/AABB primitive, also used by4D0220's
//current type9 common bounds before transformation to the solid-local frame.
bool DoesRedFactionNativeGeometrySegmentTouchBounds(const FVector3f& Minimum,
    const FVector3f& Maximum, const FVector3f& Start, const FVector3f& End);

//52F8D0 contact query, in the already-local solid coordinates used when bit4
//is set. Status is availability; HitCount is the completed native hit result.
enum class ERedFactionNativeGeometrySweepStatus : uint8
{
    Ready, Unavailable, OwnerChanged, Unsupported
};
struct FRedFactionNativeGeometrySphereQuery
{
    FVector3f Start = FVector3f::ZeroVector;
    FVector3f Delta = FVector3f::ZeroVector;
    float Radius = 0.0f;
    uint32 Flags = 4;
};
struct FRedFactionNativeGeometryCachedFace
{
    TSharedPtr<const FRedFactionNativeGeometryScene> Scene;
    int32 FaceIndex = INDEX_NONE;
};
//Shared by the represented query family. Strong scene frames retain the
//actual cached faces even when a later query names a different solid.
struct FRedFactionNativeGeometryFaceCache
{
    FRedFactionNativeGeometryFaceCache() = default;
    FRedFactionNativeGeometryFaceCache(const FRedFactionNativeGeometryFaceCache&) = delete;
    FRedFactionNativeGeometryFaceCache& operator=(const FRedFactionNativeGeometryFaceCache&) = delete;
    FRedFactionNativeGeometryFaceCache(FRedFactionNativeGeometryFaceCache&&) = delete;
    FRedFactionNativeGeometryFaceCache& operator=(FRedFactionNativeGeometryFaceCache&&) = delete;
    TArray<FRedFactionNativeGeometryCachedFace> Faces;
    bool bBypass = false;
    bool bRetired = false;
    uint64 Revision = 1;
    uint32 QuerySerial = 0;
};
class IRedFactionNativeGeometryAlphaSampler
{
public:
    virtual ~IRedFactionNativeGeometryAlphaSampler() = default;
    //Invoked only after accepted polygon-interior geometry and an actual
    //query80/100 + face40/80 branch. This endpoint owns native bitmap sign,
    //projected-fan UV and pixel availability; false-ready is never opaque.
    virtual ERedFactionNativeGeometrySweepStatus SampleAlpha(
        const FRedFactionNativeGeometryScene& Scene, int32 FaceIndex,
        const FVector3f& SurfacePoint, uint8& OutAlpha, FString& OutError) = 0;
};
ERedFactionNativeGeometrySweepStatus TraceRedFactionNativeGeometrySphere(
    const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene,
    const FRedFactionNativeGeometrySphereQuery& Query, bool bInitializeMaximum,
    FRedFactionNativeGeometryFaceCache& Cache,
    FRedFactionNativeGeometrySphereContact& InOutContact, FString& OutError,
    IRedFactionNativeGeometryAlphaSampler* Alpha = nullptr);
ERedFactionNativeGeometrySweepStatus BuildRedFactionNativeGeometryFaceCache(
    const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene,
    const FVector3f& Minimum, const FVector3f& Maximum,
    FRedFactionNativeGeometryFaceCache& Cache, FString& OutError);
void ClearRedFactionNativeGeometryFaceCache(FRedFactionNativeGeometryFaceCache& Cache);

bool QueryRedFactionMode12Cover(const TSharedPtr<const FRedFactionNativeGeometryScene>& Scene,
    const FVector3f& Start, const FVector3f& End, bool& Blocked, FString& Error, uint32 Mask = 17);
