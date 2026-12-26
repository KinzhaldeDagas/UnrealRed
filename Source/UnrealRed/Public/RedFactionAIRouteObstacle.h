#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NavAreas/NavArea.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Navigation/PathFollowingComponent.h"
#include "RedFactionAIRouteObstacle.generated.h"

class ACharacter;
class UBoxComponent;
class UPrimitiveComponent;

// Doors, lifts and most props are not part of the navigation mesh, so a route
// can lead straight through a closed door. Alt AI marks what it ran into with
// this area. Its cost is ordinary: only a filter that excludes it notices.
UCLASS()
class UNREALRED_API URedFactionNavAreaBlockedRoute : public UNavArea
{
    GENERATED_BODY()
};

UCLASS()
class UNREALRED_API URedFactionAltAINavigationFilter : public UNavigationQueryFilter
{
    GENERATED_BODY()

public:
    URedFactionAltAINavigationFilter();
};

// Shared by all Alt AI in the world. Retired early when the thing in the way
// moves, such as a door that someone opens.
UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionAIRouteObstacle : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionAIRouteObstacle();

    // Finds what stands between the body and the next point of its route.
    static ARedFactionAIRouteObstacle* Report(const ACharacter& Body, const FVector& NextRoutePoint);

    UPrimitiveComponent* GetBlocker() const { return Blocker.Get(); }
    virtual void Tick(float DeltaSeconds) override;

private:
    UPROPERTY() TObjectPtr<UBoxComponent> Box;
    TWeakObjectPtr<UPrimitiveComponent> Blocker;
    FTransform BlockerTransform = FTransform::Identity;
    bool bCoversBlocker = false;
};

UCLASS()
class UNREALRED_API URedFactionPathFollowingComponent : public UPathFollowingComponent
{
    GENERATED_BODY()

public:
    // Alt AI gives up on a blocked route after 1.5 s instead of the engine's 5 s.
    void SetAltAIBlockDetection(bool bEnabled);
    virtual void OnPathFinished(const FPathFollowingResult& Result) override;

private:
    bool bAltAIBlockDetection = false;
};
