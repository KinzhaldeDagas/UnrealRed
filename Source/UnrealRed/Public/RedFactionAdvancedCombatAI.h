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
    float Preference = 0.0f;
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

// Places to check after a target was lost. Values describe the searcher's own
// view, route and squad; none may come from the target's live position.
struct UNREALRED_API FRedFactionAltAISearchCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float PathLengthCentimeters = 0.0f;
    float HeadingDot = 0.0f;
    float NearestSearchedDistanceCentimeters = TNumericLimits<float>::Max();
    float NearestPeerDistanceCentimeters = TNumericLimits<float>::Max();
    bool bAlreadyInView = false;
};

struct UNREALRED_API FRedFactionAltAISearchSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAISearchSelection Select(
        TConstArrayView<FRedFactionAltAISearchCandidate> Candidates,
        float MaximumPathLengthCentimeters);
};

// Places to run to when a live explosive is close by.
struct UNREALRED_API FRedFactionAltAIEvasionCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float PathLengthCentimeters = 0.0f;
    // Distance beyond the blast, or a large value behind solid cover.
    float BlastClearanceCentimeters = 0.0f;
    // How much closer to the explosive the way there leads.
    float ApproachCentimeters = 0.0f;
    float NearestPeerDistanceCentimeters = TNumericLimits<float>::Max();
};

struct UNREALRED_API FRedFactionAltAIEvasionSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAIEvasionSelection Select(
        TConstArrayView<FRedFactionAltAIEvasionCandidate> Candidates,
        float MaximumPathLengthCentimeters,
        float CurrentClearanceCentimeters);
};

// Places of the path grid to walk to while nothing else is going on.
struct UNREALRED_API FRedFactionAltAIPatrolCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float PathLengthCentimeters = 0.0f;
    float SecondsSinceVisit = TNumericLimits<float>::Max();
    float HeadingDot = 0.0f;
    float NearestPeerDistanceCentimeters = TNumericLimits<float>::Max();
    // 1 in the open, 0 in a corner.
    float Openness = 1.0f;
    // A small personal preference, so that not everybody walks the same way.
    float Bias = 0.0f;
};

struct UNREALRED_API FRedFactionAltAIPatrolSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float UtilityCost = TNumericLimits<float>::Max();

    static FRedFactionAltAIPatrolSelection Select(
        TConstArrayView<FRedFactionAltAIPatrolCandidate> Candidates,
        float PreferredPathLengthCentimeters,
        float MaximumPathLengthCentimeters);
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

    // Where to move when the decision found no reachable position.
    static FRedFactionAltAICombatDecision WithoutPosition(
        const FRedFactionAltAICombatDecision& Decision);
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
