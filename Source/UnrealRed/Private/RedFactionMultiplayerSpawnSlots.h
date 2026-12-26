#pragma once

#include "CoreMinimal.h"

class ARedFactionBrowserCharacter;
class UWorld;

// Retail multiplayer levels author far fewer respawn points than the retail
// player maximum (dm02 has eight). This host placement step keeps the authored
// point whenever it is free and otherwise walks outward over connected floor.
namespace RedFactionMultiplayerSpawnSlots
{
    struct FSlot
    {
        // Same convention as an authored respawn position: the body center is
        // placed one capsule half height plus 8 cm above this.
        FVector Foot = FVector::ZeroVector;
        // Index into Anchors of the authored point this slot grew from.
        int32 Anchor = INDEX_NONE;
    };

    // Returns up to Count slots whose capsules clear the level, every living
    // body and each other. Anchors are served in turn so bodies spread across
    // the map. Reserved positions are treated as already occupied.
    TArray<FSlot> Find(UWorld* World, TConstArrayView<FVector> Anchors, int32 Count,
        const ARedFactionBrowserCharacter* Ignore = nullptr,
        TConstArrayView<FVector> Reserved = TConstArrayView<FVector>());
}
