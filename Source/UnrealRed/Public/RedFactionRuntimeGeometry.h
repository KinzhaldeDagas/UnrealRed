#pragma once

#include "CoreMinimal.h"

struct FRedFactionLevelGeometry;
struct FUnrealGeoTopologySnapshot;
struct FRedFactionNativeGeometryScene;

struct FRedFactionRuntimeGeometryHit
{
    FVector Normal = FVector::ZeroVector;
    float Fraction = 1.0f;
    bool bHit = false;
    bool bLiquid = false;
};

struct FRedFactionRuntimeGeometrySphereContact
{
    FVector Position = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    float Fraction = 1.0f;
    int32 HitCount = 0;
    int32 FaceIndex = INDEX_NONE;
    bool bEdge = false;
};

// Owns compact query data independently of releasable import diagnostics.
// The level actor supplies its current committed topology, never a staged one.
class UNREALRED_API FRedFactionRuntimeGeometry
{
public:
    FRedFactionRuntimeGeometry();
    ~FRedFactionRuntimeGeometry();
    FRedFactionRuntimeGeometry(FRedFactionRuntimeGeometry&&);
    FRedFactionRuntimeGeometry& operator=(FRedFactionRuntimeGeometry&&);
    FRedFactionRuntimeGeometry(const FRedFactionRuntimeGeometry&) = delete;
    FRedFactionRuntimeGeometry& operator=(const FRedFactionRuntimeGeometry&) = delete;

    bool Initialize(const FRedFactionLevelGeometry& Level,
        const FUnrealGeoTopologySnapshot& Baseline, FString& OutError);
    bool Refresh(const FRedFactionLevelGeometry& Level,
        const FUnrealGeoTopologySnapshot& Current, FString& OutError);
    void Reset();
    bool IsReady() const;
    bool UsesHostTopologyAdapter() const;
    int64 GetAllocatedSize() const;
    int32 FindRoom(const FVector& LocalPoint) const;
    bool QueryNativeRoomRF(const FVector3f& Point, int32& OutRoom) const;
    bool CaptureNativeScene(TSharedPtr<const FRedFactionNativeGeometryScene>& OutScene) const;
    int32 ResolveRoom(int32 PriorRoom, const FVector& PreviousLocalPoint,
        const FVector& LocalPoint) const;
    // Return value is query availability; OutHit distinguishes hit from miss.
    bool TraceParticle(int32& RoomIndex, const FVector& LocalStart,
        const FVector& LocalEnd, bool bLiquidEligible,
        FRedFactionRuntimeGeometryHit& OutHit) const;
    // Availability and clearance are distinct. Inputs use level-local UE cm.
    bool IsAISphereClear(const FVector& LocalStartCM, const FVector& LocalEndCM,
        float LocalRadiusCM, bool& OutClear) const;
    //4D0220 mask1 geometry-only point query; availability differs from obstruction.
    bool QueryPickupSegmentObstruction(const FVector& LocalStartCM, const FVector& LocalEndCM,
        bool& OutObstructed) const;
    //Raw RF input for402160->4D0220(publicmask3); no cm round-trip.
    bool QueryNativeAISightSegmentObstructionRF(const FVector3f& RawStart,
        const FVector3f& RawEnd, bool& OutObstructed) const;
    // Availability is separate from HitCount; inputs/output position use local UE cm.
    bool TraceWeaponDropSphere(const FVector& LocalStartCM, const FVector& LocalEndCM,
        float LocalRadiusCM, FRedFactionRuntimeGeometrySphereContact& OutContact) const;

private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
