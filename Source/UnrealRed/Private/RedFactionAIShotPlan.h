#pragma once

#include "CoreMinimal.h"
#include "RedFactionWeaponTrace.h"

namespace RedFactionAltAI
{
    // AI reach is authored independently of the player's melee trace length.
    float ResolveMeleeReachCentimeters(const FRedFactionWeaponRuntimeProfile& Profile);
}

// One synchronous Alt AI firing decision. All pellet directions and weapon
// contacts are admitted before inventory or presentation can mutate the world.
struct FRedFactionAltAIPlannedShot
{
    FVector Direction = FVector::ZeroVector;
    FHitResult Hit;
    TArray<FRedFactionPiercingContact> PiercingContacts;
    bool bHasHit = false;
};

struct FRedFactionAltAIShotPlan
{
    FVector Origin = FVector::ZeroVector;
    TArray<FRedFactionAltAIPlannedShot> Shots;
};
