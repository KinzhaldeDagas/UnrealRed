#pragma once

#include "CoreMinimal.h"

// What a level event told a character to do. An order runs in both AI
// pipelines on the ordinary movement of the host.
enum class ERedFactionMissionOrder : uint8 { None, GoToActor, Waypoints, LookAt, ShootAt, Attack };
enum class ERedFactionWaypointMethod : uint8 { OneWay, Loop, PingPong, Wander };

struct FRedFactionMissionOrder
{
    ERedFactionMissionOrder Kind = ERedFactionMissionOrder::None;
    // The destination, the thing to look at, or the victim.
    TWeakObjectPtr<AActor> Target;
    FVector Location = FVector::ZeroVector;
    bool bRun = true;
    bool bIgnoresCombat = false;
    ERedFactionWaypointMethod Method = ERedFactionWaypointMethod::OneWay;
    TArray<FVector> Points;
    int32 PointIndex = 0;
    int32 PointStep = 1;
    float AgeSeconds = 0.0f;
    float RepathSeconds = 0.0f;
    float ShotSeconds = 0.0f;
    float BlockedSeconds = 0.0f;
    float ClosestDistance = TNumericLimits<float>::Max();

    bool IsActive() const { return Kind != ERedFactionMissionOrder::None; }
    // A fight interrupts an errand. It does not interrupt an ordered attack.
    bool PrecedesCombat() const
    {
        return Kind == ERedFactionMissionOrder::Attack || Kind == ERedFactionMissionOrder::ShootAt ||
            (IsActive() && bIgnoresCombat);
    }
    void SelectNextPoint();
};

struct FRedFactionMissionOrderStep
{
    bool bMove = false;
    bool bRun = false;
    bool bShoot = false;
    FVector Destination = FVector::ZeroVector;
    FVector LookPoint = FVector::ZeroVector;
};
