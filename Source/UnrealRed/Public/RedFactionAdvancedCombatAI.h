#pragma once

#include "CoreMinimal.h"

// Alt AI deliberately keeps its tactical policy independent from RF's decoded
// Original AI state machine. World queries are performed by the controller;
// these value-only policies stay deterministic and automation-testable.
enum class ERedFactionAltAITacticalIntent : uint8
{
    Hold = 0,
    Advance,
    Retreat,
    FlankLeft,
    FlankRight,
    TakeCover,
    Investigate,
};

struct UNREALRED_API FRedFactionAltAITargetCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float DistanceCentimeters = 0.0f;
    float HealthFraction = 1.0f;
    float ThreatStrength = 0.0f;
    float SecondsSinceSensed = TNumericLimits<float>::Max();
    bool bEligible = false;
    bool bVisible = false;
    bool bCurrentlySensed = false;
    bool bCurrentTarget = false;
};

struct UNREALRED_API FRedFactionAltAITargetSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAITargetSelection Select(
        TConstArrayView<FRedFactionAltAITargetCandidate> Candidates,
        float MaximumDistanceCentimeters,
        float MemorySeconds);
};

struct UNREALRED_API FRedFactionAltAIThreatMemory
{
    static float DecayAndAccumulateDamage(
        float AccumulatedDamage,
        float SecondsSincePreviousDamage,
        float DecaySeconds,
        float NewDamage);
};

struct UNREALRED_API FRedFactionAltAIWeaponCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float EffectiveRangeCentimeters = 0.0f;
    float MinimumSafeRangeCentimeters = 0.0f;
    float ExpectedDamagePerSecond = 0.0f;
    float AmmoFraction = 1.0f;
    float ReloadTimeSeconds = 0.0f;
    bool bUsable = false;
    bool bCanFireNow = true;
    bool bCanReload = false;
    bool bCurrentWeapon = false;
    bool bMeleeWeapon = false;
    bool bExplosiveWeapon = false;
};

struct UNREALRED_API FRedFactionAltAIWeaponSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAIWeaponSelection Select(
        TConstArrayView<FRedFactionAltAIWeaponCandidate> Candidates,
        float DistanceToTargetCentimeters);
};

// Launch modes are evaluated before their ammunition is consumed. Non-launch
// alternate actions (zoom, scanner, detonator) are not available candidates.
struct UNREALRED_API FRedFactionAltAIFireModeCandidate
{
    int32 ModeIdentifier = INDEX_NONE;
    float EffectiveRangeCentimeters = 0.0f;
    float MinimumSafeRangeCentimeters = 0.0f;
    float ExpectedDamagePerSecond = 0.0f;
    float AmmoFraction = 1.0f;
    bool bAvailable = false;
    bool bExplosiveWeapon = false;
    bool bObstructed = false;
};

struct UNREALRED_API FRedFactionAltAIFireModeSelection
{
    int32 ModeIdentifier = INDEX_NONE;

    static FRedFactionAltAIFireModeSelection Select(
        TConstArrayView<FRedFactionAltAIFireModeCandidate> Candidates,
        float DistanceToTargetCentimeters,
        int32 LockedModeIdentifier = INDEX_NONE);
};

// Recovery candidates are observed world pickups whose complete routes have
// already been checked by the controller. Inventory benefit is supplied by the
// same weapon utility used for owned equipment; this policy never grants items.
struct UNREALRED_API FRedFactionAltAIScavengeCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float UpgradeUtilityGain = 0.0f;
    float PathLengthCentimeters = 0.0f;
    float ObservationAgeSeconds = 0.0f;
    bool bEligible = false;
};

struct UNREALRED_API FRedFactionAltAIScavengeSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAIScavengeSelection Select(
        TConstArrayView<FRedFactionAltAIScavengeCandidate> Candidates,
        float MaximumPathLengthCentimeters,
        float MaximumObservationAgeSeconds);
};

struct UNREALRED_API FRedFactionAltAICombatContext
{
    float DistanceToTargetCentimeters = 0.0f;
    float PreferredRangeCentimeters = 0.0f;
    float MinimumRangeCentimeters = 0.0f;
    float FireRangeCentimeters = 0.0f;
    float HealthFraction = 1.0f;
    int32 PreferredLateralDirection = 1;
    float CoverHealthFractionThreshold = 0.30f;
    bool bHasTarget = false;
    bool bHasLineOfSight = false;
    bool bMeleeWeapon = false;
    bool bExplosiveWeapon = false;
    bool bTargetMoving = false;
    bool bUnderRecentFire = false;
    bool bBurstActive = false;
    bool bReloading = false;
};

struct UNREALRED_API FRedFactionAltAICombatDecision
{
    ERedFactionAltAITacticalIntent Intent = ERedFactionAltAITacticalIntent::Hold;
    float PreferredRangeCentimeters = 0.0f;
    float MovementSpeedScale = 0.0f;
    int32 LateralDirection = 1;
    bool bPreferCover = false;
    bool bMayFire = false;

    static FRedFactionAltAICombatDecision Evaluate(
        const FRedFactionAltAICombatContext& Context);
};

struct UNREALRED_API FRedFactionAltAIFireContext
{
    float DistanceToTargetCentimeters = 0.0f;
    float MinimumSafeRangeCentimeters = 0.0f;
    float FireRangeCentimeters = 0.0f;
    float FacingDot = -1.0f;
    bool bHasWeapon = false;
    bool bWeaponReady = false;
    bool bHasLineOfSight = false;
    bool bHolstered = false;
    bool bFlinchLocked = false;
    bool bCooldownReady = false;
    bool bFriendlyFireObstructed = false;
    bool bExplosiveWeapon = false;
};

struct UNREALRED_API FRedFactionAltAIFireDecision
{
    static bool ShouldFire(const FRedFactionAltAIFireContext& Context);
};

struct UNREALRED_API FRedFactionAltAIAim
{
    static FVector SolveInterceptPoint(
        const FVector& FireOrigin,
        const FVector& TargetLocation,
        const FVector& TargetVelocity,
        float ProjectileSpeedCentimetersPerSecond,
        float MaximumLeadSeconds);
};
