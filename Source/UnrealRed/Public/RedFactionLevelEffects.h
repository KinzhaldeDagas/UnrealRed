#pragma once

#include "CoreMinimal.h"

// Authored effects and cameras of a level, as they stand in the file. Lengths
// are source units (meters) unless noted; positions are Unreal centimeters.

struct FRedFactionLevelParticleEmitter
{
    int64 Uid = 0;
    FVector Position = FVector::ZeroVector;
    FVector Direction = FVector::ForwardVector;
    float SpawnRadius = 0.0f;
    FString TextureName;
    // Each pair is a value and how far it varies to both sides.
    FVector2f SpawnDelay = FVector2f::ZeroVector;
    FVector2f Velocity = FVector2f::ZeroVector;
    FVector2f Life = FVector2f::ZeroVector;
    FVector2f ParticleRadius = FVector2f::ZeroVector;
    float Acceleration = 0.0f;
    float Growth = 0.0f;
    float GravityScale = 0.0f;
    float RandomDirectionDegrees = 0.0f;
    FColor Color = FColor::White;
    FColor DestinationColor = FColor::White;
    uint32 EmitterFlags = 0;
    uint32 ParticleFlags = 0;
    bool bInitiallyOn = false;
    FVector2f OnTime = FVector2f::ZeroVector;
    FVector2f OffTime = FVector2f::ZeroVector;
};

struct FRedFactionLevelBoltEmitter
{
    int64 Uid = 0;
    FVector Position = FVector::ZeroVector;
    FVector Direction = FVector::ForwardVector;
    int64 TargetUid = 0;
    float SourceControlDistance = 0.0f;
    float TargetControlDistance = 0.0f;
    float Thickness = 0.0f;
    float Jitter = 0.0f;
    int32 Segments = 1;
    FVector2f SpawnDelay = FVector2f::ZeroVector;
    FVector2f Life = FVector2f::ZeroVector;
    FColor Color = FColor::White;
    FString TextureName;
    uint32 Flags = 0;
    bool bInitiallyOn = false;

    bool Fades() const { return (Flags & 2) != 0; }
    bool Glows() const { return (Flags & 4) != 0; }
};

struct FRedFactionCutsceneCamera
{
    int64 Uid = 0;
    FVector Position = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
};

struct FRedFactionCutscenePath
{
    FString Name;
    // Four control points of one cubic curve.
    TArray<FVector> Points;
};

struct FRedFactionCutsceneShot
{
    int64 CameraUid = 0;
    float WaitBefore = 0.0f;
    float PathSeconds = 0.0f;
    float WaitAfter = 0.0f;
    int64 LookAtUid = -1;
    int64 TriggerUid = -1;
    FString PathName;

    float GetSeconds() const { return WaitBefore + PathSeconds + WaitAfter; }
};

struct FRedFactionCutscene
{
    int64 Uid = 0; // The Cutscene event has the same one.
    bool bHidePlayer = false;
    float FieldOfView = 90.0f;
    TArray<FRedFactionCutsceneShot> Shots;
};

struct FRedFactionLevelEffects
{
    TArray<FRedFactionLevelParticleEmitter> Particles;
    TArray<FRedFactionLevelBoltEmitter> Bolts;
    TArray<FRedFactionCutsceneCamera> Cameras;
    TArray<FRedFactionCutscenePath> Paths;
    TArray<FRedFactionCutscene> Cutscenes;

    bool Owns(const int64 Uid) const
    {
        return Uid != 0 && (Particles.ContainsByPredicate([Uid](const auto& Record) { return Record.Uid == Uid; }) ||
            Bolts.ContainsByPredicate([Uid](const auto& Record) { return Record.Uid == Uid; }));
    }
};
