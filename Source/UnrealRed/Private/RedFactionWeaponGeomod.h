#pragma once

#include "CoreMinimal.h"

class ARedFactionImportedLevelActor;
class ARedFactionBrowserCharacter;
enum class ERedFactionWeaponGeomodMode : uint8;

struct FRedFactionGeomodImpactIdentity
{
    int32 SourceRoomId = INDEX_NONE;
    int32 SourceRoomIndex = INDEX_NONE;
    FString SurfaceTextureName;
    bool bOriginalWorldSurface = false;
    bool bAuthoritative = false;

    bool IsValid() const
    {
        return bAuthoritative && SourceRoomId != INDEX_NONE;
    }
};

enum class ERedFactionWeaponGeomodApplyResult : uint8
{
    NotRequested,
    Applied,
    DuplicateSuppressed,
    OwnerLimitSuppressed,
    Rejected,
};

namespace RedFactionWeaponGeomod
{
    bool ResolveImpactIdentity(
        const ARedFactionImportedLevelActor* LevelActor,
        const FHitResult& ImpactResult,
        FRedFactionGeomodImpactIdentity& OutIdentity);

    bool ResolveSpatialIdentity(
        const ARedFactionImportedLevelActor* LevelActor,
        const FVector& WorldPosition,
        FRedFactionGeomodImpactIdentity& OutIdentity);

    bool ShouldRouteAuthoritativeImpact(
        ERedFactionWeaponGeomodMode Mode,
        float Damage);

    ERedFactionWeaponGeomodApplyResult ApplyImpact(
        ARedFactionImportedLevelActor* LevelActor,
        ERedFactionWeaponGeomodMode Mode,
        float GeomodRadius,
        float TunnelStepDistance,
        int32 TunnelMaxSteps,
        float ImpulseStrength,
        const FVector& WorldOrigin,
        const FVector& WorldDirection,
        FString& OutError,
        const FRedFactionGeomodImpactIdentity* ImpactIdentity = nullptr,
        ARedFactionBrowserCharacter* GeomodOwner = nullptr);

    const TCHAR* DescribeMode(ERedFactionWeaponGeomodMode Mode);
}
