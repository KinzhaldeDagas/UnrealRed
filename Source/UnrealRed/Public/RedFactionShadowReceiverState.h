#pragma once

#include "CoreMinimal.h"

class USceneComponent;
struct FUnrealGeoTopologySnapshot;

// Cache identity follows the live solid instance, independently of its movers.
// Never retain a topology pointer in a character's cache across level teardown.
struct FRedFactionShadowReceiverState
{
    TWeakObjectPtr<USceneComponent> Component;
    FTransform WorldTransform = FTransform::Identity;
};

struct FRedFactionShadowReceiverView
{
    FRedFactionShadowReceiverState State;
    const FUnrealGeoTopologySnapshot* Topology = nullptr;
};
