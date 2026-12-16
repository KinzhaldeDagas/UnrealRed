#pragma once

#include "CoreMinimal.h"
#include "RedFactionMaterialPhysics.generated.h"

UENUM(BlueprintType)
enum class ERedFactionMaterialId : uint8
{
    Default = 0,
    Rock = 1,
    Metal = 2,
    Flesh = 3,
    Water = 4,
    Lava = 5,
    Solid = 6,
    Sand = 7,
    Ice = 8,
    Glass = 9,
};

inline constexpr int32 RedFactionMaterialCount = 10;
inline constexpr float RedFactionDebrisRestitutionDecay = 0.8f;
inline constexpr float RedFactionDebrisMinimumRestitution = 0.05f;
inline constexpr float RedFactionDebrisSleepLinearSpeedCentimeters = 50.0f;
inline constexpr float RedFactionDebrisSleepAngularSpeedRadians = 0.70710678118f;
inline constexpr float RedFactionDebrisMaximumAngularSpeedRadians = 15.0f;

USTRUCT(BlueprintType)
struct FRedFactionMaterialPhysics
{
    GENERATED_BODY()

    FRedFactionMaterialPhysics() = default;

    FRedFactionMaterialPhysics(
        const ERedFactionMaterialId InMaterialId,
        const FName InName,
        const float InElasticity,
        const float InFriction,
        const float InDensityKilogramsPerCubicMeter,
        const float InBuoyancy,
        const float InTraction)
        : MaterialId(InMaterialId)
        , Name(InName)
        , Elasticity(InElasticity)
        , Friction(InFriction)
        , DensityKilogramsPerCubicMeter(InDensityKilogramsPerCubicMeter)
        , Buoyancy(InBuoyancy)
        , Traction(InTraction)
    {
    }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    ERedFactionMaterialId MaterialId = ERedFactionMaterialId::Default;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    FName Name = TEXT("Default");

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    float Elasticity = 0.5f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    float Friction = 0.5f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    float DensityKilogramsPerCubicMeter = 2500.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    float Buoyancy = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Materials")
    float Traction = 1.0f;
};

UNREALRED_API bool IsRedFactionMaterialIdValid(ERedFactionMaterialId MaterialId);

UNREALRED_API const FRedFactionMaterialPhysics& GetRedFactionMaterialPhysics(
    ERedFactionMaterialId MaterialId);

// Mirrors RF.exe's fixed case-insensitive ten-name lookup. Unknown names use Default.
UNREALRED_API ERedFactionMaterialId ResolveRedFactionMaterialName(
    const FString& MaterialName);

// Mirrors RF.exe 0x486850: only the text before the first '_' is matched.
UNREALRED_API ERedFactionMaterialId ResolveRedFactionBitmapMaterialId(
    const FString& BitmapName);

UNREALRED_API float ResolveRedFactionGeomodDebrisSoundSizeFactor(
    float DebrisRadiusRfUnits);

UNREALRED_API int32 ResolveRedFactionMaterialHitSoundIndex(
    int32 SoundCount,
    float SizeFactor);
