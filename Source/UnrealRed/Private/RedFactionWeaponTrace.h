#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "RedFactionBrowserCharacter.h"

class ARedFactionImportedLevelActor;
class ARedFactionImportedMeshActor;
class UWorld;

enum class ERedFactionPiercingContactOutcome : uint8
{
    Stop,
    PenetrateCharacter,
    PenetrateClutter,
    PenetrateWorld,
    Ricochet,
};

struct FRedFactionPiercingContact
{
    FHitResult Hit;
    ARedFactionBrowserCharacter* HitCharacter = nullptr;
    ARedFactionImportedMeshActor* HitClutter = nullptr;
    ERedFactionPiercingContactOutcome Outcome = ERedFactionPiercingContactOutcome::Stop;
    FVector IncomingDirection = FVector::ZeroVector;
    FVector OutgoingDirection = FVector::ZeroVector;
    float DamageScale = 1.0f;
    float RemainingPowerBefore = 0.0f;
    float RemainingPowerAfter = 0.0f;
    bool bHitImportedLevel = false;
    bool bTerminal = true;
};

namespace RedFactionWeaponTrace
{
    bool TraceWeaponShot(
        UWorld* World,
        const FVector& TraceStart,
        const FVector& TraceEnd,
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const FCollisionQueryParams& BaseQueryParams,
        FHitResult& OutHit);

    bool TracePiercingShot(
        UWorld* World,
        ARedFactionImportedLevelActor* LevelActor,
        const FVector& TraceStart,
        const FVector& TraceDirection,
        float TraceDistance,
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        const FCollisionQueryParams& BaseQueryParams,
        TArray<FRedFactionPiercingContact>& OutContacts);
}
