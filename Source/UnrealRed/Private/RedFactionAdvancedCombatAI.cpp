#include "RedFactionAdvancedCombatAI.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>
#endif

namespace
{
    bool IsFiniteNonNegative(const float Value)
    {
        return FMath::IsFinite(Value) && Value >= 0.0f;
    }
}

FRedFactionAltAITargetSelection FRedFactionAltAITargetSelection::Select(
    const TConstArrayView<FRedFactionAltAITargetCandidate> Candidates,
    const float MaximumDistanceCentimeters,
    const float MemorySeconds)
{
    FRedFactionAltAITargetSelection Selection;
    if (!FMath::IsFinite(MaximumDistanceCentimeters) ||
        MaximumDistanceCentimeters <= 0.0f ||
        !FMath::IsFinite(MemorySeconds) ||
        MemorySeconds <= 0.0f)
    {
        return Selection;
    }

    TArray<FRedFactionAltAITargetSelection, TInlineAllocator<8>> ScoredCandidates;
    float MinimumCost = TNumericLimits<float>::Max();
    for (const FRedFactionAltAITargetCandidate& Candidate : Candidates)
    {
        if (!Candidate.bEligible ||
            Candidate.StableIdentifier == INDEX_NONE ||
            !IsFiniteNonNegative(Candidate.DistanceCentimeters) ||
            Candidate.DistanceCentimeters > MaximumDistanceCentimeters ||
            !FMath::IsFinite(Candidate.HealthFraction) ||
            !IsFiniteNonNegative(Candidate.ThreatStrength) ||
            !IsFiniteNonNegative(Candidate.SecondsSinceSensed))
        {
            continue;
        }

        const bool bRemembered = Candidate.SecondsSinceSensed <= MemorySeconds;
        if (!Candidate.bVisible &&
            !Candidate.bCurrentlySensed &&
            !Candidate.bCurrentTarget &&
            !bRemembered)
        {
            continue;
        }

        const float DistanceCost = FMath::Clamp(
            Candidate.DistanceCentimeters / MaximumDistanceCentimeters,
            0.0f,
            1.0f) * 0.55f;
        const float MemoryCost = FMath::Clamp(
            Candidate.SecondsSinceSensed / MemorySeconds,
            0.0f,
            1.0f) * 0.18f;
        const float VulnerabilityCost = FMath::Clamp(
            Candidate.HealthFraction,
            0.0f,
            1.0f) * 0.06f;
        const float VisibilityBonus = Candidate.bVisible ? 0.25f : 0.0f;
        const float SensedBonus = Candidate.bCurrentlySensed ? 0.10f : 0.0f;
        const float ContinuityBonus = Candidate.bCurrentTarget ? 0.18f : 0.0f;
        const float ThreatBonus = FMath::Clamp(
            Candidate.ThreatStrength,
            0.0f,
            1.0f) * 0.32f;
        const float UtilityCost = DistanceCost + MemoryCost + VulnerabilityCost -
            VisibilityBonus - SensedBonus - ContinuityBonus - ThreatBonus;

        if (!FMath::IsFinite(UtilityCost))
        {
            continue;
        }

        FRedFactionAltAITargetSelection& ScoredCandidate =
            ScoredCandidates.AddDefaulted_GetRef();
        ScoredCandidate.StableIdentifier = Candidate.StableIdentifier;
        ScoredCandidate.UtilityCost = UtilityCost;
        MinimumCost = FMath::Min(MinimumCost, UtilityCost);
    }

    // Anchor the epsilon band to the global minimum. Comparing a candidate to
    // the last accepted candidate makes fuzzy equality non-transitive and can
    // otherwise change the winner when perception iteration order changes.
    for (const FRedFactionAltAITargetSelection& ScoredCandidate :
         ScoredCandidates)
    {
        if (ScoredCandidate.UtilityCost >
                MinimumCost + KINDA_SMALL_NUMBER ||
            (Selection.StableIdentifier != INDEX_NONE &&
             ScoredCandidate.StableIdentifier >= Selection.StableIdentifier))
        {
            continue;
        }

        Selection = ScoredCandidate;
    }
    return Selection;
}

float FRedFactionAltAIThreatMemory::DecayAndAccumulateDamage(
    const float AccumulatedDamage,
    const float SecondsSincePreviousDamage,
    const float DecaySeconds,
    const float NewDamage)
{
    const float SafeAccumulatedDamage =
        FMath::IsFinite(AccumulatedDamage)
        ? FMath::Max(AccumulatedDamage, 0.0f)
        : 0.0f;
    const float SafeNewDamage = FMath::IsFinite(NewDamage)
        ? FMath::Max(NewDamage, 0.0f)
        : 0.0f;
    const float SafeElapsedSeconds = FMath::IsFinite(SecondsSincePreviousDamage)
        ? FMath::Max(SecondsSincePreviousDamage, 0.0f)
        : 0.0f;
    const float SafeDecaySeconds = FMath::IsFinite(DecaySeconds)
        ? FMath::Max(DecaySeconds, 0.1f)
        : 0.1f;
    return FMath::Clamp(
        SafeAccumulatedDamage *
            FMath::Exp(-SafeElapsedSeconds / SafeDecaySeconds) +
            SafeNewDamage,
        0.0f,
        250.0f);
}

FRedFactionAltAIWeaponSelection FRedFactionAltAIWeaponSelection::Select(
    const TConstArrayView<FRedFactionAltAIWeaponCandidate> Candidates,
    const float DistanceToTargetCentimeters)
{
    FRedFactionAltAIWeaponSelection Selection;
    if (!IsFiniteNonNegative(DistanceToTargetCentimeters))
    {
        return Selection;
    }

    TArray<FRedFactionAltAIWeaponSelection, TInlineAllocator<8>> ScoredCandidates;
    float MinimumCost = TNumericLimits<float>::Max();
    for (const FRedFactionAltAIWeaponCandidate& Candidate : Candidates)
    {
        if (!Candidate.bUsable ||
            (!Candidate.bCanFireNow && !Candidate.bCanReload) ||
            Candidate.StableIdentifier == INDEX_NONE ||
            !IsFiniteNonNegative(Candidate.EffectiveRangeCentimeters) ||
            Candidate.EffectiveRangeCentimeters <= KINDA_SMALL_NUMBER ||
            !IsFiniteNonNegative(Candidate.MinimumSafeRangeCentimeters) ||
            !IsFiniteNonNegative(Candidate.ExpectedDamagePerSecond) ||
            !FMath::IsFinite(Candidate.AmmoFraction) ||
            !IsFiniteNonNegative(Candidate.ReloadTimeSeconds))
        {
            continue;
        }

        const float EffectiveRange = Candidate.EffectiveRangeCentimeters;
        float UtilityCost = 0.0f;
        if (Candidate.bMeleeWeapon)
        {
            UtilityCost += DistanceToTargetCentimeters > EffectiveRange
                ? 0.8f + (DistanceToTargetCentimeters - EffectiveRange) /
                    EffectiveRange
                : DistanceToTargetCentimeters / EffectiveRange * 0.08f;
        }
        else
        {
            const float PreferredRange = EffectiveRange *
                (Candidate.bExplosiveWeapon ? 0.68f : 0.62f);
            UtilityCost += FMath::Abs(
                DistanceToTargetCentimeters - PreferredRange) /
                EffectiveRange * 0.34f;
            if (DistanceToTargetCentimeters > EffectiveRange)
            {
                UtilityCost += 0.65f +
                    (DistanceToTargetCentimeters - EffectiveRange) /
                    EffectiveRange;
            }
            if (Candidate.bExplosiveWeapon &&
                DistanceToTargetCentimeters <
                    Candidate.MinimumSafeRangeCentimeters)
            {
                UtilityCost += 2.5f;
            }
        }

        UtilityCost += (1.0f - FMath::Clamp(
            Candidate.AmmoFraction,
            0.0f,
            1.0f)) * 0.22f;
        UtilityCost -= FMath::Clamp(
            Candidate.ExpectedDamagePerSecond / 120.0f,
            0.0f,
            1.0f) * 0.24f;
        UtilityCost -= Candidate.bCurrentWeapon ? 0.14f : 0.0f;
        UtilityCost -= Candidate.Preference;
        if (!Candidate.bCanFireNow)
        {
            // Ready sidearms can bridge a reload, without making an unusable
            // short-range weapon win every distant engagement.
            UtilityCost += FMath::Min(
                0.35f + Candidate.ReloadTimeSeconds * 0.08f,
                0.65f);
        }

        if (!FMath::IsFinite(UtilityCost))
        {
            continue;
        }

        FRedFactionAltAIWeaponSelection& ScoredCandidate =
            ScoredCandidates.AddDefaulted_GetRef();
        ScoredCandidate.StableIdentifier = Candidate.StableIdentifier;
        ScoredCandidate.UtilityCost = UtilityCost;
        MinimumCost = FMath::Min(MinimumCost, UtilityCost);
    }

    for (const FRedFactionAltAIWeaponSelection& ScoredCandidate :
         ScoredCandidates)
    {
        if (ScoredCandidate.UtilityCost >
                MinimumCost + KINDA_SMALL_NUMBER ||
            (Selection.StableIdentifier != INDEX_NONE &&
             ScoredCandidate.StableIdentifier >= Selection.StableIdentifier))
        {
            continue;
        }
        Selection = ScoredCandidate;
    }
    return Selection;
}

FRedFactionAltAIFireModeSelection FRedFactionAltAIFireModeSelection::Select(
    const TConstArrayView<FRedFactionAltAIFireModeCandidate> Candidates,
    const float DistanceToTargetCentimeters,
    const int32 LockedModeIdentifier)
{
    FRedFactionAltAIFireModeSelection Selection;
    if (!IsFiniteNonNegative(DistanceToTargetCentimeters) ||
        (LockedModeIdentifier != INDEX_NONE &&
         LockedModeIdentifier != 0 && LockedModeIdentifier != 1))
    {
        return Selection;
    }

    TArray<TPair<int32, float>, TInlineAllocator<2>> Scores;
    float MinimumCost = TNumericLimits<float>::Max();
    for (const FRedFactionAltAIFireModeCandidate& Candidate : Candidates)
    {
        if (!Candidate.bAvailable || Candidate.bObstructed ||
            (Candidate.ModeIdentifier != 0 && Candidate.ModeIdentifier != 1) ||
            (LockedModeIdentifier != INDEX_NONE &&
             Candidate.ModeIdentifier != LockedModeIdentifier) ||
            !IsFiniteNonNegative(Candidate.EffectiveRangeCentimeters) ||
            Candidate.EffectiveRangeCentimeters <= KINDA_SMALL_NUMBER ||
            !IsFiniteNonNegative(Candidate.MinimumSafeRangeCentimeters) ||
            !IsFiniteNonNegative(Candidate.ExpectedDamagePerSecond) ||
            !FMath::IsFinite(Candidate.AmmoFraction) ||
            DistanceToTargetCentimeters > Candidate.EffectiveRangeCentimeters ||
            (Candidate.bExplosiveWeapon &&
             DistanceToTargetCentimeters < Candidate.MinimumSafeRangeCentimeters))
        {
            continue;
        }

        const float PreferredRange = Candidate.EffectiveRangeCentimeters *
            (Candidate.bExplosiveWeapon ? 0.68f : 0.62f);
        const float Cost = FMath::Abs(DistanceToTargetCentimeters - PreferredRange) /
                Candidate.EffectiveRangeCentimeters * 0.34f +
            (1.0f - FMath::Clamp(Candidate.AmmoFraction, 0.0f, 1.0f)) * 0.22f -
            FMath::Clamp(Candidate.ExpectedDamagePerSecond / 120.0f, 0.0f, 1.0f) * 0.24f;
        if (FMath::IsFinite(Cost))
        {
            Scores.Emplace(Candidate.ModeIdentifier, Cost);
            MinimumCost = FMath::Min(MinimumCost, Cost);
        }
    }

    for (const TPair<int32, float>& Score : Scores)
    {
        if (Score.Value <= MinimumCost + KINDA_SMALL_NUMBER &&
            (Selection.ModeIdentifier == INDEX_NONE ||
             Score.Key < Selection.ModeIdentifier))
        {
            Selection.ModeIdentifier = Score.Key;
        }
    }
    return Selection;
}

FRedFactionAltAIScavengeSelection FRedFactionAltAIScavengeSelection::Select(
    const TConstArrayView<FRedFactionAltAIScavengeCandidate> Candidates,
    const float MaximumPathLengthCentimeters,
    const float MaximumObservationAgeSeconds)
{
    FRedFactionAltAIScavengeSelection Selection;
    if (!FMath::IsFinite(MaximumPathLengthCentimeters) ||
        MaximumPathLengthCentimeters <= 0.0f ||
        !FMath::IsFinite(MaximumObservationAgeSeconds) ||
        MaximumObservationAgeSeconds <= 0.0f)
    {
        return Selection;
    }
    TArray<FRedFactionAltAIScavengeSelection, TInlineAllocator<4>> Scores;
    float MinimumCost = TNumericLimits<float>::Max();
    for (const FRedFactionAltAIScavengeCandidate& Candidate : Candidates)
    {
        if (!Candidate.bEligible || Candidate.StableIdentifier == INDEX_NONE ||
            !FMath::IsFinite(Candidate.UpgradeUtilityGain) ||
            Candidate.UpgradeUtilityGain < 0.10f ||
            !IsFiniteNonNegative(Candidate.PathLengthCentimeters) ||
            Candidate.PathLengthCentimeters > MaximumPathLengthCentimeters ||
            !IsFiniteNonNegative(Candidate.ObservationAgeSeconds) ||
            Candidate.ObservationAgeSeconds > MaximumObservationAgeSeconds)
        {
            continue;
        }
        FRedFactionAltAIScavengeSelection& Score = Scores.AddDefaulted_GetRef();
        Score.StableIdentifier = Candidate.StableIdentifier;
        Score.UtilityCost = Candidate.PathLengthCentimeters / MaximumPathLengthCentimeters * 0.35f +
            Candidate.ObservationAgeSeconds / MaximumObservationAgeSeconds * 0.15f -
            FMath::Clamp(Candidate.UpgradeUtilityGain, 0.0f, 2.0f) * 0.60f;
        MinimumCost = FMath::Min(MinimumCost, Score.UtilityCost);
    }
    // Use one global tie band so overlap/path iteration order cannot change
    // the selected item. A held lease is retained outside this policy.
    for (const FRedFactionAltAIScavengeSelection& Score : Scores)
    {
        if (Score.UtilityCost <= MinimumCost + KINDA_SMALL_NUMBER &&
            (Selection.StableIdentifier == INDEX_NONE ||
             Score.StableIdentifier < Selection.StableIdentifier))
        {
            Selection = Score;
        }
    }
    return Selection;
}

FRedFactionAltAISearchSelection FRedFactionAltAISearchSelection::Select(
    const TConstArrayView<FRedFactionAltAISearchCandidate> Candidates,
    const float MaximumPathLengthCentimeters)
{
    constexpr float SearchedRadius = 300.0f;
    constexpr float PeerSpacing = 600.0f;
    FRedFactionAltAISearchSelection Selection;
    if (!FMath::IsFinite(MaximumPathLengthCentimeters) || MaximumPathLengthCentimeters <= 0.0f)
    {
        return Selection;
    }
    for (const FRedFactionAltAISearchCandidate& Candidate : Candidates)
    {
        if (Candidate.StableIdentifier == INDEX_NONE ||
            !IsFiniteNonNegative(Candidate.PathLengthCentimeters) ||
            Candidate.PathLengthCentimeters > MaximumPathLengthCentimeters ||
            !FMath::IsFinite(Candidate.HeadingDot) ||
            !IsFiniteNonNegative(Candidate.NearestSearchedDistanceCentimeters) ||
            Candidate.NearestSearchedDistanceCentimeters < SearchedRadius ||
            !IsFiniteNonNegative(Candidate.NearestPeerDistanceCentimeters))
        {
            continue;
        }
        const float Cost =
            Candidate.PathLengthCentimeters / MaximumPathLengthCentimeters * 0.8f -
            FMath::Clamp(Candidate.HeadingDot, -1.0f, 1.0f) * 0.7f +
            (Candidate.bAlreadyInView ? 0.9f : 0.0f) +
            FMath::Max(1.0f - Candidate.NearestPeerDistanceCentimeters / PeerSpacing, 0.0f) * 1.5f;
        if (Cost < Selection.UtilityCost ||
            (Cost == Selection.UtilityCost && Candidate.StableIdentifier < Selection.StableIdentifier))
        {
            Selection.StableIdentifier = Candidate.StableIdentifier;
            Selection.UtilityCost = Cost;
        }
    }
    return Selection;
}

FRedFactionAltAIPatrolSelection FRedFactionAltAIPatrolSelection::Select(
    const TConstArrayView<FRedFactionAltAIPatrolCandidate> Candidates,
    const float PreferredPathLengthCentimeters,
    const float MaximumPathLengthCentimeters)
{
    constexpr float ForgottenSeconds = 120.0f;
    constexpr float PeerSpacing = 1200.0f;
    FRedFactionAltAIPatrolSelection Selection;
    if (!FMath::IsFinite(MaximumPathLengthCentimeters) || MaximumPathLengthCentimeters <= 0.0f ||
        !IsFiniteNonNegative(PreferredPathLengthCentimeters))
    {
        return Selection;
    }
    for (const FRedFactionAltAIPatrolCandidate& Candidate : Candidates)
    {
        if (Candidate.StableIdentifier == INDEX_NONE ||
            !IsFiniteNonNegative(Candidate.PathLengthCentimeters) ||
            Candidate.PathLengthCentimeters > MaximumPathLengthCentimeters ||
            !IsFiniteNonNegative(Candidate.SecondsSinceVisit) ||
            !FMath::IsFinite(Candidate.HeadingDot) ||
            !IsFiniteNonNegative(Candidate.NearestPeerDistanceCentimeters) ||
            !FMath::IsFinite(Candidate.Openness) || !FMath::IsFinite(Candidate.Bias))
        {
            continue;
        }
        const float Cost =
            FMath::Abs(Candidate.PathLengthCentimeters - PreferredPathLengthCentimeters) / MaximumPathLengthCentimeters * 0.8f -
            FMath::Min(Candidate.SecondsSinceVisit / ForgottenSeconds, 1.0f) * 1.6f -
            FMath::Clamp(Candidate.HeadingDot, -1.0f, 1.0f) * 0.35f -
            FMath::Clamp(Candidate.Openness, 0.0f, 1.0f) * 0.25f +
            FMath::Max(1.0f - Candidate.NearestPeerDistanceCentimeters / PeerSpacing, 0.0f) +
            Candidate.Bias;
        if (Cost < Selection.UtilityCost ||
            (Cost == Selection.UtilityCost && Candidate.StableIdentifier < Selection.StableIdentifier))
        {
            Selection.StableIdentifier = Candidate.StableIdentifier;
            Selection.UtilityCost = Cost;
        }
    }
    return Selection;
}

FRedFactionAltAIEvasionSelection FRedFactionAltAIEvasionSelection::Select(
    const TConstArrayView<FRedFactionAltAIEvasionCandidate> Candidates,
    const float MaximumPathLengthCentimeters,
    const float CurrentClearanceCentimeters)
{
    constexpr float PeerSpacing = 200.0f;
    constexpr float MinimumImprovement = 100.0f;
    FRedFactionAltAIEvasionSelection Selection;
    if (!FMath::IsFinite(MaximumPathLengthCentimeters) || MaximumPathLengthCentimeters <= 0.0f ||
        !FMath::IsFinite(CurrentClearanceCentimeters))
    {
        return Selection;
    }
    for (const FRedFactionAltAIEvasionCandidate& Candidate : Candidates)
    {
        const bool bSafe = Candidate.BlastClearanceCentimeters >= 0.0f;
        if (Candidate.StableIdentifier == INDEX_NONE ||
            !IsFiniteNonNegative(Candidate.PathLengthCentimeters) ||
            Candidate.PathLengthCentimeters > MaximumPathLengthCentimeters ||
            !FMath::IsFinite(Candidate.BlastClearanceCentimeters) ||
            !IsFiniteNonNegative(Candidate.ApproachCentimeters) ||
            !IsFiniteNonNegative(Candidate.NearestPeerDistanceCentimeters) ||
            (!bSafe && Candidate.BlastClearanceCentimeters < CurrentClearanceCentimeters + MinimumImprovement))
        {
            continue;
        }
        // Any safe place beats every unsafe one. Farther out hurts less, so an
        // unsafe place is only worth its distance from the explosive.
        const float Cost =
            Candidate.PathLengthCentimeters / MaximumPathLengthCentimeters +
            Candidate.ApproachCentimeters / 200.0f +
            FMath::Max(1.0f - Candidate.NearestPeerDistanceCentimeters / PeerSpacing, 0.0f) * 0.3f +
            (bSafe ? 0.0f : 1000.0f - Candidate.BlastClearanceCentimeters / 50.0f);
        if (Cost < Selection.UtilityCost ||
            (Cost == Selection.UtilityCost && Candidate.StableIdentifier < Selection.StableIdentifier))
        {
            Selection.StableIdentifier = Candidate.StableIdentifier;
            Selection.UtilityCost = Cost;
        }
    }
    return Selection;
}

FRedFactionAltAICombatDecision FRedFactionAltAICombatDecision::Evaluate(
    const FRedFactionAltAICombatContext& Context)
{
    FRedFactionAltAICombatDecision Decision;
    Decision.LateralDirection = Context.PreferredLateralDirection < 0 ? -1 : 1;

    if (!Context.bHasTarget ||
        !IsFiniteNonNegative(Context.DistanceToTargetCentimeters) ||
        !IsFiniteNonNegative(Context.PreferredRangeCentimeters) ||
        !IsFiniteNonNegative(Context.MinimumRangeCentimeters) ||
        !IsFiniteNonNegative(Context.FireRangeCentimeters) ||
        !FMath::IsFinite(Context.HealthFraction) ||
        !FMath::IsFinite(Context.CoverHealthFractionThreshold))
    {
        return Decision;
    }

    const float MinimumRange = FMath::Max(Context.MinimumRangeCentimeters, 0.0f);
    const float PreferredRange = FMath::Max(
        Context.PreferredRangeCentimeters,
        MinimumRange + (Context.bMeleeWeapon ? 0.0f : 100.0f));
    Decision.PreferredRangeCentimeters = PreferredRange;
    Decision.bMayFire = Context.bHasLineOfSight && !Context.bReloading &&
        Context.DistanceToTargetCentimeters <= Context.FireRangeCentimeters &&
        (!Context.bExplosiveWeapon ||
         Context.DistanceToTargetCentimeters >= MinimumRange);

    if (!Context.bHasLineOfSight)
    {
        Decision.Intent = ERedFactionAltAITacticalIntent::Investigate;
        Decision.MovementSpeedScale = 1.0f;
        Decision.bMayFire = false;
        return Decision;
    }

    if (Context.bMeleeWeapon)
    {
        // A movement tolerance cannot create a stationary band beyond the
        // authored swing reach, where fire admission would always reject.
        const float HoldThreshold = FMath::Min(
            PreferredRange + 35.0f, Context.FireRangeCentimeters);
        if (Context.DistanceToTargetCentimeters > HoldThreshold)
        {
            Decision.Intent = ERedFactionAltAITacticalIntent::Advance;
            Decision.MovementSpeedScale = 1.08f;
        }
        return Decision;
    }

    const float HealthFraction = FMath::Clamp(Context.HealthFraction, 0.0f, 1.0f);
    if (HealthFraction <= FMath::Clamp(Context.CoverHealthFractionThreshold, 0.0f, 1.0f) &&
        (Context.bUnderRecentFire || Context.DistanceToTargetCentimeters < PreferredRange * 1.15f))
    {
        Decision.Intent = ERedFactionAltAITacticalIntent::TakeCover;
        Decision.MovementSpeedScale = 0.92f;
        Decision.bPreferCover = true;
        return Decision;
    }

    if (Context.DistanceToTargetCentimeters < MinimumRange)
    {
        Decision.Intent = ERedFactionAltAITacticalIntent::Retreat;
        Decision.MovementSpeedScale = Context.bExplosiveWeapon ? 1.08f : 0.84f;
        Decision.bPreferCover = Context.bUnderRecentFire;
        Decision.bMayFire = false;
        return Decision;
    }

    if (Context.bReloading)
    {
        // A pending ranged reload cannot support an advance or burst. Keep
        // the close-range retreat above, then seek genuinely occluding cover.
        Decision.Intent = ERedFactionAltAITacticalIntent::TakeCover;
        Decision.MovementSpeedScale = 1.0f;
        Decision.bPreferCover = true;
        return Decision;
    }

    const float ApproachSlack = Context.bExplosiveWeapon ? 240.0f : 170.0f;
    if (Context.DistanceToTargetCentimeters > PreferredRange + ApproachSlack)
    {
        Decision.Intent = ERedFactionAltAITacticalIntent::Advance;
        Decision.MovementSpeedScale = 1.0f;
        return Decision;
    }

    if (Context.bBurstActive)
    {
        // Preserve burst accuracy and avoid repeatedly invalidating an active
        // path while the weapon cadence owns the next few frames.
        Decision.MovementSpeedScale = 0.72f;
        return Decision;
    }

    Decision.Intent = Decision.LateralDirection < 0
        ? ERedFactionAltAITacticalIntent::FlankLeft
        : ERedFactionAltAITacticalIntent::FlankRight;
    Decision.MovementSpeedScale = Context.bTargetMoving ? 0.78f : 0.66f;
    Decision.bPreferCover = Context.bUnderRecentFire;
    return Decision;
}

FRedFactionAltAICombatDecision FRedFactionAltAICombatDecision::WithoutPosition(
    const FRedFactionAltAICombatDecision& Decision)
{
    FRedFactionAltAICombatDecision Fallback = Decision;
    switch (Decision.Intent)
    {
        case ERedFactionAltAITacticalIntent::TakeCover:
        case ERedFactionAltAITacticalIntent::Retreat:
            Fallback.LateralDirection = Decision.LateralDirection < 0 ? -1 : 1;
            break;
        case ERedFactionAltAITacticalIntent::FlankLeft:
        case ERedFactionAltAITacticalIntent::FlankRight:
            Fallback.LateralDirection =
                Decision.Intent == ERedFactionAltAITacticalIntent::FlankLeft ? 1 : -1;
            break;
        default:
            return Fallback;
    }
    Fallback.Intent = Fallback.LateralDirection < 0
        ? ERedFactionAltAITacticalIntent::FlankLeft
        : ERedFactionAltAITacticalIntent::FlankRight;
    return Fallback;
}

bool FRedFactionAltAIFireDecision::ShouldFire(
    const FRedFactionAltAIFireContext& Context)
{
    if (!Context.bHasWeapon ||
        !Context.bWeaponReady ||
        !Context.bHasLineOfSight ||
        Context.bHolstered ||
        Context.bFlinchLocked ||
        !Context.bCooldownReady ||
        Context.bFriendlyFireObstructed ||
        !IsFiniteNonNegative(Context.DistanceToTargetCentimeters) ||
        !IsFiniteNonNegative(Context.MinimumSafeRangeCentimeters) ||
        !IsFiniteNonNegative(Context.FireRangeCentimeters) ||
        !FMath::IsFinite(Context.FacingDot) ||
        Context.DistanceToTargetCentimeters > Context.FireRangeCentimeters ||
        Context.FacingDot <= 0.62f)
    {
        return false;
    }

    return !Context.bExplosiveWeapon ||
        Context.DistanceToTargetCentimeters >= Context.MinimumSafeRangeCentimeters;
}

FVector FRedFactionAltAIAim::SolveInterceptPoint(
    const FVector& FireOrigin,
    const FVector& TargetLocation,
    const FVector& TargetVelocity,
    const float ProjectileSpeedCentimetersPerSecond,
    const float MaximumLeadSeconds)
{
    if (FireOrigin.ContainsNaN() ||
        TargetLocation.ContainsNaN() ||
        TargetVelocity.ContainsNaN() ||
        !FMath::IsFinite(ProjectileSpeedCentimetersPerSecond) ||
        ProjectileSpeedCentimetersPerSecond <= KINDA_SMALL_NUMBER ||
        !FMath::IsFinite(MaximumLeadSeconds) ||
        MaximumLeadSeconds <= 0.0f)
    {
        return TargetLocation;
    }

    const FVector RelativeLocation = TargetLocation - FireOrigin;
    const double ProjectileSpeed = ProjectileSpeedCentimetersPerSecond;
    const double A = TargetVelocity.SizeSquared() - ProjectileSpeed * ProjectileSpeed;
    const double B = 2.0 * FVector::DotProduct(RelativeLocation, TargetVelocity);
    const double C = RelativeLocation.SizeSquared();
    double InterceptSeconds = -1.0;

    if (FMath::Abs(A) <= UE_DOUBLE_SMALL_NUMBER)
    {
        if (FMath::Abs(B) > UE_DOUBLE_SMALL_NUMBER)
        {
            const double LinearRoot = -C / B;
            if (LinearRoot > 0.0)
            {
                InterceptSeconds = LinearRoot;
            }
        }
    }
    else
    {
        const double Discriminant = B * B - 4.0 * A * C;
        if (Discriminant >= 0.0)
        {
            const double RootScale = FMath::Sqrt(Discriminant);
            const double FirstRoot = (-B - RootScale) / (2.0 * A);
            const double SecondRoot = (-B + RootScale) / (2.0 * A);
            if (FirstRoot > 0.0 && SecondRoot > 0.0)
            {
                InterceptSeconds = FMath::Min(FirstRoot, SecondRoot);
            }
            else
            {
                InterceptSeconds = FMath::Max(FirstRoot, SecondRoot);
            }
        }
    }

    if (!FMath::IsFinite(InterceptSeconds) || InterceptSeconds <= 0.0)
    {
        InterceptSeconds = RelativeLocation.Size() / ProjectileSpeed;
    }
    InterceptSeconds = FMath::Clamp(
        InterceptSeconds,
        0.0,
        static_cast<double>(MaximumLeadSeconds));
    return TargetLocation + TargetVelocity * InterceptSeconds;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAITargetUtilityTest,
    "UnrealRed.AI.Alt.TargetUtility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAITargetUtilityTest::RunTest(const FString& Parameters)
{
    TArray<FRedFactionAltAITargetCandidate> Candidates;
    FRedFactionAltAITargetCandidate NearVisible;
    NearVisible.StableIdentifier = 10;
    NearVisible.DistanceCentimeters = 900.0f;
    NearVisible.SecondsSinceSensed = 0.0f;
    NearVisible.bEligible = true;
    NearVisible.bVisible = true;
    NearVisible.bCurrentlySensed = true;
    Candidates.Add(NearVisible);

    FRedFactionAltAITargetCandidate Aggressor = NearVisible;
    Aggressor.StableIdentifier = 20;
    Aggressor.DistanceCentimeters = 1300.0f;
    Aggressor.ThreatStrength = 1.0f;
    Candidates.Add(Aggressor);

    TestEqual(
        TEXT("A recent damaging aggressor can outrank the merely nearest player"),
        FRedFactionAltAITargetSelection::Select(Candidates, 4000.0f, 8.0f).StableIdentifier,
        20);

    Candidates[1].ThreatStrength = 0.0f;
    Candidates[1].DistanceCentimeters = Candidates[0].DistanceCentimeters;
    Candidates[1].StableIdentifier = 5;
    TestEqual(
        TEXT("Equal utility uses the stable identifier rather than iteration order"),
        FRedFactionAltAITargetSelection::Select(Candidates, 4000.0f, 8.0f).StableIdentifier,
        5);

    Candidates[0] = NearVisible;
    Candidates[0].DistanceCentimeters = 1000.0f;
    Candidates[0].bCurrentTarget = true;
    Candidates[1] = NearVisible;
    Candidates[1].StableIdentifier = 5;
    Candidates[1].DistanceCentimeters = 900.0f;
    TestEqual(
        TEXT("Target hysteresis resists a marginally nearer challenger"),
        FRedFactionAltAITargetSelection::Select(Candidates, 4000.0f, 8.0f).StableIdentifier,
        10);

    Candidates[0].bVisible = false;
    Candidates[0].bCurrentlySensed = false;
    Candidates[0].bCurrentTarget = false;
    Candidates[0].SecondsSinceSensed = 9.0f;
    Candidates[1] = Candidates[0];
    Candidates[1].StableIdentifier = 5;
    TestEqual(
        TEXT("Expired unseen targets are rejected"),
        FRedFactionAltAITargetSelection::Select(Candidates, 4000.0f, 8.0f).StableIdentifier,
        INDEX_NONE);

    FRedFactionAltAITargetCandidate GlobalBest = NearVisible;
    GlobalBest.StableIdentifier = 30;
    GlobalBest.DistanceCentimeters = 1000.0f;
    FRedFactionAltAITargetCandidate NearTie = GlobalBest;
    NearTie.StableIdentifier = 20;
    NearTie.DistanceCentimeters = 1000.4f;
    FRedFactionAltAITargetCandidate OutsideGlobalTieBand = GlobalBest;
    OutsideGlobalTieBand.StableIdentifier = 10;
    OutsideGlobalTieBand.DistanceCentimeters = 1000.8f;
    const TArray<FRedFactionAltAITargetCandidate> ForwardNearTies = {
        GlobalBest,
        NearTie,
        OutsideGlobalTieBand,
    };
    const TArray<FRedFactionAltAITargetCandidate> ReverseNearTies = {
        OutsideGlobalTieBand,
        NearTie,
        GlobalBest,
    };
    const FRedFactionAltAITargetSelection ForwardSelection =
        FRedFactionAltAITargetSelection::Select(
            ForwardNearTies,
            4000.0f,
            8.0f);
    const FRedFactionAltAITargetSelection ReverseSelection =
        FRedFactionAltAITargetSelection::Select(
            ReverseNearTies,
            4000.0f,
            8.0f);
    TestEqual(
        TEXT("Near-equal target chains are anchored to the global minimum"),
        ForwardSelection.StableIdentifier,
        20);
    TestEqual(
        TEXT("Target selection is invariant to perception iteration order"),
        ReverseSelection.StableIdentifier,
        ForwardSelection.StableIdentifier);
    TestTrue(
        TEXT("Reordered target selection retains the same exact utility"),
        FMath::IsNearlyEqual(
            ReverseSelection.UtilityCost,
            ForwardSelection.UtilityCost,
            UE_SMALL_NUMBER));

    const float DecayedDamage =
        FRedFactionAltAIThreatMemory::DecayAndAccumulateDamage(
            100.0f,
            5.0f,
            5.0f,
            1.0f);
    TestTrue(
        TEXT("A later chip hit does not revive the full historical damage threat"),
        DecayedDamage < 40.0f);
    TestTrue(
        TEXT("Damage threat decays before the new hit is accumulated"),
        FMath::IsNearlyEqual(
            DecayedDamage,
            100.0f * FMath::Exp(-1.0f) + 1.0f,
            UE_SMALL_NUMBER));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAITacticalPolicyTest,
    "UnrealRed.AI.Alt.TacticalPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAITacticalPolicyTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAICombatContext Context;
    Context.bHasTarget = true;
    Context.PreferredRangeCentimeters = 1000.0f;
    Context.MinimumRangeCentimeters = 500.0f;
    Context.FireRangeCentimeters = 2200.0f;
    Context.DistanceToTargetCentimeters = 1400.0f;
    Context.HealthFraction = 1.0f;

    TestEqual(
        TEXT("A remembered target is investigated instead of fired upon"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::Investigate);

    Context.bHasLineOfSight = true;
    TestEqual(
        TEXT("A distant ranged target is approached"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::Advance);

    Context.DistanceToTargetCentimeters = 300.0f;
    Context.bExplosiveWeapon = true;
    TestEqual(
        TEXT("Explosive users retreat outside their blast-safety radius"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::Retreat);
    TestFalse(
        TEXT("Explosive users withhold unsafe close-range fire"),
        FRedFactionAltAICombatDecision::Evaluate(Context).bMayFire);

    Context.bExplosiveWeapon = false;
    Context.DistanceToTargetCentimeters = 850.0f;
    Context.HealthFraction = 0.2f;
    Context.bUnderRecentFire = true;
    const FRedFactionAltAICombatDecision CoverDecision =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(
        TEXT("A wounded combatant under fire seeks cover"),
        CoverDecision.Intent,
        ERedFactionAltAITacticalIntent::TakeCover);
    TestTrue(TEXT("The wounded decision requests occluding cover"), CoverDecision.bPreferCover);

    Context.HealthFraction = 1.0f;
    Context.bUnderRecentFire = false;
    Context.PreferredLateralDirection = -1;
    TestEqual(
        TEXT("A healthy ranged combatant inside its range band flanks"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::FlankLeft);

    Context.bBurstActive = true;
    const FRedFactionAltAICombatDecision BurstDecision =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(
        TEXT("An active burst keeps the current tactical intent stable"),
        BurstDecision.Intent,
        ERedFactionAltAITacticalIntent::Hold);
    TestTrue(
        TEXT("An active burst preserves a nonzero path-following speed"),
        BurstDecision.MovementSpeedScale > 0.0f);
    TestTrue(
        TEXT("An aligned active burst may continue firing"),
        BurstDecision.bMayFire);

    Context.bReloading = true;
    Context.DistanceToTargetCentimeters = 1400.0f;
    const FRedFactionAltAICombatDecision ReloadDecision =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("A healthy ranged reload seeks cover before advancing or continuing a burst"),
        ReloadDecision.Intent, ERedFactionAltAITacticalIntent::TakeCover);
    TestTrue(TEXT("Reload cover must provide occlusion and permit movement"),
        ReloadDecision.bPreferCover && ReloadDecision.MovementSpeedScale > 0.0f);
    TestFalse(TEXT("A pending reload cannot authorize fire even with a retained burst flag"), ReloadDecision.bMayFire);
    Context.bHasLineOfSight = false;
    TestEqual(TEXT("Reloading does not turn a remembered target into visible combat"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent, ERedFactionAltAITacticalIntent::Investigate);
    Context.bHasLineOfSight = true;
    Context.bExplosiveWeapon = true;
    Context.DistanceToTargetCentimeters = 300.0f;
    TestEqual(TEXT("A reloading explosive user retains the urgent close-range retreat"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent, ERedFactionAltAITacticalIntent::Retreat);
    Context.bHasTarget = false;
    TestEqual(TEXT("A reload alone cannot manufacture a tactical target"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent, ERedFactionAltAITacticalIntent::Hold);
    Context.bHasTarget = true;
    Context.bExplosiveWeapon = false;
    Context.bReloading = false;
    Context.DistanceToTargetCentimeters = 1400.0f;
    TestEqual(TEXT("Ending the reload restores the ordinary range decision"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent, ERedFactionAltAITacticalIntent::Advance);

    Context.bBurstActive = false;
    Context.bMeleeWeapon = true;
    Context.DistanceToTargetCentimeters = 700.0f;
    Context.PreferredRangeCentimeters = 185.0f;
    Context.MinimumRangeCentimeters = 0.0f;
    TestEqual(
        TEXT("Melee combatants close directly"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::Advance);

    Context.FireRangeCentimeters = 260.0f;
    Context.PreferredRangeCentimeters = 260.0f;
    Context.DistanceToTargetCentimeters = 280.0f;
    const FRedFactionAltAICombatDecision OutsideMeleeReach =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("Melee cannot hold in the former 260-to-295 cm non-firing band"),
        OutsideMeleeReach.Intent, ERedFactionAltAITacticalIntent::Advance);
    TestFalse(TEXT("Closing that band does not extend the authored 260 cm fire reach"),
        OutsideMeleeReach.bMayFire);

    Context.PreferredRangeCentimeters = 260.0f * 0.75f;
    Context.DistanceToTargetCentimeters = 230.0f;
    const FRedFactionAltAICombatDecision NearMeleeHold =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("A normal melee approach retains its in-range hold tolerance"),
        NearMeleeHold.Intent, ERedFactionAltAITacticalIntent::Hold);
    TestTrue(TEXT("The normal melee hold remains within fire admission"), NearMeleeHold.bMayFire);
    Context.DistanceToTargetCentimeters = 230.01f;
    TestEqual(TEXT("Melee resumes approach just beyond its preferred hold tolerance"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent,
        ERedFactionAltAITacticalIntent::Advance);

    Context.FireRangeCentimeters = 100.0f;
    Context.PreferredRangeCentimeters = 100.0f * 0.75f;
    Context.DistanceToTargetCentimeters = 105.0f;
    const FRedFactionAltAICombatDecision NarrowMeleeReach =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("A short melee reach caps the 35 cm slack before it creates another dead zone"),
        NarrowMeleeReach.Intent, ERedFactionAltAITacticalIntent::Advance);
    TestFalse(TEXT("A short melee approach does not authorize a swing beyond its reach"),
        NarrowMeleeReach.bMayFire);
    Context.DistanceToTargetCentimeters = 100.0f;
    const FRedFactionAltAICombatDecision ExactMeleeReach =
        FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("The exact authored melee range remains an allowed hold boundary"),
        ExactMeleeReach.Intent, ERedFactionAltAITacticalIntent::Hold);
    TestTrue(TEXT("The exact range remains eligible for the separate contact check"),
        ExactMeleeReach.bMayFire);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIWeaponUtilityTest,
    "UnrealRed.AI.Alt.WeaponUtility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIWeaponUtilityTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAIWeaponCandidate Melee;
    Melee.StableIdentifier = 0;
    Melee.EffectiveRangeCentimeters = 200.0f;
    Melee.ExpectedDamagePerSecond = 55.0f;
    Melee.bUsable = true;
    Melee.bCurrentWeapon = true;
    Melee.bMeleeWeapon = true;

    FRedFactionAltAIWeaponCandidate Rifle;
    Rifle.StableIdentifier = 1;
    Rifle.EffectiveRangeCentimeters = 2400.0f;
    Rifle.ExpectedDamagePerSecond = 42.0f;
    Rifle.bUsable = true;

    FRedFactionAltAIWeaponCandidate Rocket = Rifle;
    Rocket.StableIdentifier = 2;
    Rocket.EffectiveRangeCentimeters = 2100.0f;
    Rocket.MinimumSafeRangeCentimeters = 700.0f;
    Rocket.ExpectedDamagePerSecond = 90.0f;
    Rocket.bExplosiveWeapon = true;

    const TArray<FRedFactionAltAIWeaponCandidate> Candidates = {
        Melee,
        Rifle,
        Rocket,
    };
    TestEqual(
        TEXT("Long-range combat switches away from a current melee weapon"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 1800.0f).StableIdentifier,
        2);
    TestEqual(
        TEXT("Blast safety prefers a rifle over an unsafe rocket"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 350.0f).StableIdentifier,
        1);

    TArray<FRedFactionAltAIWeaponCandidate> Exhausted = Candidates;
    Exhausted[1].bUsable = false;
    Exhausted[2].bUsable = false;
    TestEqual(
        TEXT("Melee remains a deterministic no-ammo fallback"),
        FRedFactionAltAIWeaponSelection::Select(Exhausted, 350.0f).StableIdentifier,
        0);

    FRedFactionAltAIWeaponCandidate GlobalBest = Rifle;
    GlobalBest.StableIdentifier = 30;
    GlobalBest.ExpectedDamagePerSecond = 40.00f;
    FRedFactionAltAIWeaponCandidate NearTie = GlobalBest;
    NearTie.StableIdentifier = 20;
    NearTie.ExpectedDamagePerSecond = 39.97f;
    FRedFactionAltAIWeaponCandidate OutsideGlobalTieBand = GlobalBest;
    OutsideGlobalTieBand.StableIdentifier = 10;
    OutsideGlobalTieBand.ExpectedDamagePerSecond = 39.94f;
    const TArray<FRedFactionAltAIWeaponCandidate> ForwardNearTies = {
        GlobalBest,
        NearTie,
        OutsideGlobalTieBand,
    };
    const TArray<FRedFactionAltAIWeaponCandidate> ReverseNearTies = {
        OutsideGlobalTieBand,
        NearTie,
        GlobalBest,
    };
    const FRedFactionAltAIWeaponSelection ForwardSelection =
        FRedFactionAltAIWeaponSelection::Select(
            ForwardNearTies,
            1000.0f);
    const FRedFactionAltAIWeaponSelection ReverseSelection =
        FRedFactionAltAIWeaponSelection::Select(
            ReverseNearTies,
            1000.0f);
    TestEqual(
        TEXT("Near-equal weapon chains are anchored to the global minimum"),
        ForwardSelection.StableIdentifier,
        20);
    TestEqual(
        TEXT("Weapon selection is invariant to inventory iteration order"),
        ReverseSelection.StableIdentifier,
        ForwardSelection.StableIdentifier);
    TestTrue(
        TEXT("Reordered weapon selection retains the same exact utility"),
        FMath::IsNearlyEqual(
            ReverseSelection.UtilityCost,
            ForwardSelection.UtilityCost,
            UE_SMALL_NUMBER));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIWeaponReadinessPolicyTest,
    "UnrealRed.AI.Alt.WeaponReadinessPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIWeaponReadinessPolicyTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAIWeaponCandidate EmptyRifle;
    EmptyRifle.StableIdentifier = 0;
    EmptyRifle.EffectiveRangeCentimeters = 2400.0f;
    EmptyRifle.ExpectedDamagePerSecond = 70.0f;
    EmptyRifle.bUsable = true;
    EmptyRifle.bCurrentWeapon = true;
    EmptyRifle.bCanFireNow = false;
    EmptyRifle.bCanReload = true;
    EmptyRifle.ReloadTimeSeconds = 2.0f;
    FRedFactionAltAIWeaponCandidate Sidearm = EmptyRifle;
    Sidearm.StableIdentifier = 1;
    Sidearm.EffectiveRangeCentimeters = 1400.0f;
    Sidearm.ExpectedDamagePerSecond = 35.0f;
    Sidearm.bCurrentWeapon = false;
    Sidearm.bCanFireNow = true;
    Sidearm.ReloadTimeSeconds = 0.0f;
    TArray<FRedFactionAltAIWeaponCandidate> Candidates = {EmptyRifle, Sidearm};
    TestEqual(TEXT("A loaded sidearm bridges an empty rifle at useful range"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 800.0f).StableIdentifier, 1);
    TestEqual(TEXT("An appropriate reloadable rifle remains useful at distance"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 2300.0f).StableIdentifier, 0);
    Candidates[0].bCanFireNow = true;
    TestEqual(TEXT("A loaded suitable current weapon retains continuity"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 800.0f).StableIdentifier, 0);
    Candidates[0].bCanFireNow = false;
    Candidates[0].bCanReload = false;
    Candidates[1].bUsable = false;
    TestEqual(TEXT("Eventual usability alone cannot admit an exhausted weapon"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 800.0f).StableIdentifier, INDEX_NONE);
    Candidates[0].bCanReload = true;
    Candidates[0].ReloadTimeSeconds = std::numeric_limits<float>::infinity();
    TestEqual(TEXT("Invalid reload estimates are rejected"),
        FRedFactionAltAIWeaponSelection::Select(Candidates, 800.0f).StableIdentifier, INDEX_NONE);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIFireModePolicyTest,
    "UnrealRed.AI.Alt.FireModePolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIFireModePolicyTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAIFireModeCandidate Primary;
    Primary.ModeIdentifier = 0;
    Primary.EffectiveRangeCentimeters = 2000.0f;
    Primary.ExpectedDamagePerSecond = 35.0f;
    Primary.bAvailable = true;
    FRedFactionAltAIFireModeCandidate Alternate = Primary;
    Alternate.ModeIdentifier = 1;
    Alternate.ExpectedDamagePerSecond = 90.0f;
    Alternate.MinimumSafeRangeCentimeters = 650.0f;
    Alternate.bExplosiveWeapon = true;
    TArray<FRedFactionAltAIFireModeCandidate> Modes = {Primary, Alternate};
    TestEqual(TEXT("A safe effective alternate mode is selected by utility"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 1);
    TestEqual(TEXT("An unsafe explosive alternate never replaces safe primary fire"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 300.0f).ModeIdentifier, 0);
    Modes[1].bObstructed = true;
    TestEqual(TEXT("An ally near alternate impact vetoes only that mode"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 0);
    Modes[1].bObstructed = false;
    Modes[1].bAvailable = false;
    TestEqual(TEXT("Insufficient ammunition or mode cooldown excludes alternate fire"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 0);
    Modes[1].bAvailable = true;
    TestEqual(TEXT("An active primary burst retains its launch mode"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f, 0).ModeIdentifier, 0);
    TestEqual(TEXT("An unsafe active alternate burst waits instead of switching modes"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 300.0f, 1).ModeIdentifier, INDEX_NONE);
    Modes[0].bAvailable = false;
    TestEqual(TEXT("A valid alternate remains available when primary cannot launch"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 1);
    TestEqual(TEXT("Neither mode fires beyond authored range"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 2000.1f).ModeIdentifier, INDEX_NONE);
    TestEqual(TEXT("Malformed target distance cannot launch a mode"),
        FRedFactionAltAIFireModeSelection::Select(Modes, std::numeric_limits<float>::infinity()).ModeIdentifier, INDEX_NONE);
    TestEqual(TEXT("Malformed burst mode cannot silently choose another mode"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f, 2).ModeIdentifier, INDEX_NONE);

    Modes[0] = Primary;
    Modes[1] = Primary;
    Modes[1].ModeIdentifier = 1;
    TestEqual(TEXT("Equivalent launch modes prefer primary deterministically"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 0);
    Swap(Modes[0], Modes[1]);
    TestEqual(TEXT("Mode selection is independent of candidate ordering"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, 0);
    Modes[0].ExpectedDamagePerSecond = std::numeric_limits<float>::infinity();
    Modes[1].EffectiveRangeCentimeters = -1.0f;
    TestEqual(TEXT("Malformed mode data fails closed"),
        FRedFactionAltAIFireModeSelection::Select(Modes, 1200.0f).ModeIdentifier, INDEX_NONE);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIScavengePolicyTest,
    "UnrealRed.AI.Alt.WeaponScavengePolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIScavengePolicyTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAIScavengeCandidate Nearby;
    Nearby.StableIdentifier = 12;
    Nearby.UpgradeUtilityGain = 0.30f;
    Nearby.PathLengthCentimeters = 200.0f;
    Nearby.bEligible = true;
    FRedFactionAltAIScavengeCandidate Distant = Nearby;
    Distant.StableIdentifier = 7;
    Distant.PathLengthCentimeters = 1400.0f;
    TArray<FRedFactionAltAIScavengeCandidate> Candidates = {Nearby, Distant};
    const auto Select = [&Candidates]() -> int32
    {
        return FRedFactionAltAIScavengeSelection::Select(Candidates, 1600.0f, 2.0f).StableIdentifier;
    };
    TestEqual(TEXT("Equivalent upgrades prefer the shorter complete route"), Select(), 12);
    Candidates[1].UpgradeUtilityGain = 1.0f;
    TestEqual(TEXT("A material equipment improvement can justify a longer route"), Select(), 7);
    Candidates[1].ObservationAgeSeconds = 2.01f;
    TestEqual(TEXT("An expired observation cannot win by weapon utility"), Select(), 12);
    Candidates[1].ObservationAgeSeconds = 0.0f;
    Candidates[1].PathLengthCentimeters = 1600.01f;
    TestEqual(TEXT("An over-budget route cannot win by weapon utility"), Select(), 12);
    Candidates[1] = Nearby;
    Candidates[1].StableIdentifier = 7;
    TestEqual(TEXT("Equal observed upgrades have a stable identity tie break"), Select(), 7);
    Swap(Candidates[0], Candidates[1]);
    TestEqual(TEXT("Overlap ordering cannot change equal-utility selection"), Select(), 7);
    Candidates[0].UpgradeUtilityGain = 0.099f;
    Candidates[1].bEligible = false;
    TestEqual(TEXT("Unavailable or negligible upgrades cannot reserve an item"), Select(), INDEX_NONE);
    Candidates[0].UpgradeUtilityGain = std::numeric_limits<float>::infinity();
    TestEqual(TEXT("Nonfinite weapon utility fails closed"), Select(), INDEX_NONE);
    Candidates[0] = Nearby;
    Candidates[0].ObservationAgeSeconds = -1.0f;
    TestEqual(TEXT("Future observations fail closed"), Select(), INDEX_NONE);
    Candidates[0].ObservationAgeSeconds = 0.0f;
    Candidates[0].PathLengthCentimeters = std::numeric_limits<float>::quiet_NaN();
    TestEqual(TEXT("Malformed route lengths fail closed"), Select(), INDEX_NONE);
    Candidates[0] = Nearby;
    TestEqual(TEXT("A zero route budget rejects the query"),
        FRedFactionAltAIScavengeSelection::Select(Candidates, 0.0f, 2.0f).StableIdentifier, INDEX_NONE);
    TestEqual(TEXT("An invalid observation budget rejects the query"),
        FRedFactionAltAIScavengeSelection::Select(Candidates, 1600.0f,
            std::numeric_limits<float>::infinity()).StableIdentifier, INDEX_NONE);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAISearchPolicyTest,
    "UnrealRed.AI.Alt.SearchPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAISearchPolicyTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionAltAISearchCandidate Ahead;
    Ahead.StableIdentifier = 1;
    Ahead.PathLengthCentimeters = 900.0f;
    Ahead.HeadingDot = 1.0f;
    FRedFactionAltAISearchCandidate Behind = Ahead;
    Behind.StableIdentifier = 0;
    Behind.PathLengthCentimeters = 450.0f;
    Behind.HeadingDot = -1.0f;
    const TArray<FRedFactionAltAISearchCandidate> Initial = {Behind, Ahead};
    TArray<FRedFactionAltAISearchCandidate> Candidates = Initial;
    const auto Select = [&Candidates]()
    {
        return FRedFactionAltAISearchSelection::Select(Candidates, 2400.0f).StableIdentifier;
    };
    TestEqual(TEXT("The heading of the lost target is searched first"), Select(), 1);
    Candidates[0].HeadingDot = 0.0f;
    Candidates[1].bAlreadyInView = true;
    TestEqual(TEXT("A hidden place beats one already in view"), Select(), 0);
    Candidates = Initial;
    Candidates[1].NearestSearchedDistanceCentimeters = 299.0f;
    TestEqual(TEXT("A searched place is not visited again"), Select(), 0);
    Candidates = Initial;
    Candidates[1].NearestPeerDistanceCentimeters = 0.0f;
    TestEqual(TEXT("A place covered by a squad mate is left to them"), Select(), 0);
    Candidates = Initial;
    Candidates[1].PathLengthCentimeters = 2400.01f;
    TestEqual(TEXT("A long detour is not searched"), Select(), 0);
    Candidates = {Ahead, Ahead};
    Candidates[0].StableIdentifier = 5;
    TestEqual(TEXT("Equal places have a stable order"), Select(), 1);
    Candidates = {Ahead};
    Candidates[0].HeadingDot = std::numeric_limits<float>::quiet_NaN();
    TestEqual(TEXT("Nonfinite input is rejected"), Select(), INDEX_NONE);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIEvasionPolicyTest,
    "UnrealRed.AI.Alt.EvasionPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIEvasionPolicyTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionAltAIEvasionCandidate Near;
    Near.StableIdentifier = 0;
    Near.PathLengthCentimeters = 300.0f;
    Near.BlastClearanceCentimeters = 10.0f;
    FRedFactionAltAIEvasionCandidate Far = Near;
    Far.StableIdentifier = 1;
    Far.PathLengthCentimeters = 900.0f;
    Far.BlastClearanceCentimeters = 400.0f;
    const TArray<FRedFactionAltAIEvasionCandidate> Initial = {Near, Far};
    TArray<FRedFactionAltAIEvasionCandidate> Candidates = Initial;
    const auto Select = [&Candidates]()
    {
        return FRedFactionAltAIEvasionSelection::Select(Candidates, 1800.0f, -400.0f).StableIdentifier;
    };
    TestEqual(TEXT("The quickest safe place wins"), Select(), 0);
    Candidates[0].BlastClearanceCentimeters = -50.0f;
    TestEqual(TEXT("A safe place beats a closer unsafe one"), Select(), 1);
    Candidates[1].PathLengthCentimeters = 1801.0f;
    TestEqual(TEXT("With no safe place, distance from the blast still helps"), Select(), 0);
    Candidates[0].BlastClearanceCentimeters = -350.0f;
    TestEqual(TEXT("A move that barely helps is not worth making"), Select(), INDEX_NONE);
    Candidates = Initial;
    Candidates[0].ApproachCentimeters = 300.0f;
    TestEqual(TEXT("Nobody runs past the explosive when another way is open"), Select(), 1);
    Candidates = {Near, Near};
    Candidates[0].StableIdentifier = 5;
    TestEqual(TEXT("Equal places have a stable order"), Select(), 0);
    Candidates[1].NearestPeerDistanceCentimeters = 0.0f;
    TestEqual(TEXT("Squad mates do not crowd one place"), Select(), 5);
    Candidates = {Near};
    Candidates[0].BlastClearanceCentimeters = std::numeric_limits<float>::quiet_NaN();
    TestEqual(TEXT("Nonfinite input is rejected"), Select(), INDEX_NONE);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAltAIFireAndAimPolicyTest,
    "UnrealRed.AI.Alt.FireAndAimPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIFireAndAimPolicyTest::RunTest(const FString& Parameters)
{
    FRedFactionAltAIFireContext FireContext;
    FireContext.DistanceToTargetCentimeters = 1000.0f;
    FireContext.MinimumSafeRangeCentimeters = 500.0f;
    FireContext.FireRangeCentimeters = 2200.0f;
    FireContext.FacingDot = 0.9f;
    FireContext.bHasWeapon = true;
    FireContext.bWeaponReady = true;
    FireContext.bHasLineOfSight = true;
    FireContext.bCooldownReady = true;
    TestTrue(
        TEXT("A ready, clear and aligned shot is admitted"),
        FRedFactionAltAIFireDecision::ShouldFire(FireContext));

    FRedFactionAltAIFireContext RejectedContext = FireContext;
    RejectedContext.bHasWeapon = false;
    TestFalse(TEXT("A missing weapon vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.bWeaponReady = false;
    TestFalse(TEXT("Weapon readiness vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.bHasLineOfSight = false;
    TestFalse(TEXT("Lost sight vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.bHolstered = true;
    TestFalse(TEXT("Holster state vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.bFlinchLocked = true;
    TestFalse(TEXT("A damage flinch vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.bCooldownReady = false;
    TestFalse(TEXT("Weapon cooldown vetoes fire"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.FacingDot = 0.62f;
    TestFalse(TEXT("The facing boundary remains strict"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));
    RejectedContext = FireContext;
    RejectedContext.DistanceToTargetCentimeters =
        RejectedContext.FireRangeCentimeters + 0.01f;
    TestFalse(TEXT("Past-range fire is vetoed"), FRedFactionAltAIFireDecision::ShouldFire(RejectedContext));

    FireContext.bFriendlyFireObstructed = true;
    TestFalse(
        TEXT("Friendly-fire obstruction vetoes an otherwise valid shot"),
        FRedFactionAltAIFireDecision::ShouldFire(FireContext));
    FireContext.bFriendlyFireObstructed = false;
    FireContext.bExplosiveWeapon = true;
    FireContext.DistanceToTargetCentimeters = 300.0f;
    TestFalse(
        TEXT("Blast safety vetoes close explosive fire"),
        FRedFactionAltAIFireDecision::ShouldFire(FireContext));

    const FVector Intercept = FRedFactionAltAIAim::SolveInterceptPoint(
        FVector::ZeroVector,
        FVector(1000.0f, 0.0f, 0.0f),
        FVector(0.0f, 100.0f, 0.0f),
        1000.0f,
        2.0f);
    TestTrue(TEXT("Projectile aim leads lateral motion"), Intercept.Y > 99.0f);
    TestTrue(TEXT("Projectile aim does not alter the target range axis"), FMath::IsNearlyEqual(Intercept.X, 1000.0f));
    TestEqual(
        TEXT("Hitscan and invalid projectile speeds retain the observed point"),
        FRedFactionAltAIAim::SolveInterceptPoint(
            FVector::ZeroVector,
            FVector(1000.0f, 0.0f, 0.0f),
            FVector(0.0f, 100.0f, 0.0f),
            0.0f,
            2.0f),
        FVector(1000.0f, 0.0f, 0.0f));
    return true;
}
#endif
