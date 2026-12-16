#include "RedFactionAIShotPlan.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "RedFactionAdvancedCombatAI.h"
#include "RedFactionCombatMath.h"
#include "RedFactionImportedLevelActor.h"

float RedFactionAltAI::ResolveMeleeReachCentimeters(const FRedFactionWeaponRuntimeProfile& Profile)
{
    if (!FMath::IsFinite(Profile.AIAttackRange) || Profile.AIAttackRange < 0.0f)
    {
        return 0.0f;
    }
    return Profile.AIAttackRange > 0.0f ? Profile.AIAttackRange : 185.0f;
}

bool ARedFactionBrowserCharacter::TryPrepareAltAIWeaponShotPlan(
    const APawn* TargetPawn, const FVector& ObservedTargetLocation,
    const FVector& ObservedTargetVelocity, const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
    const bool bAltFire, FRedFactionAltAIShotPlan& OutPlan) const
{
    OutPlan = FRedFactionAltAIShotPlan();
    UWorld* World = GetWorld();
    if (!IsAltAICombatMovementAvailable() || !World || !IsValid(TargetPawn) ||
        ObservedTargetLocation.ContainsNaN() || ObservedTargetVelocity.ContainsNaN() ||
        !FMath::IsFinite(RuntimeProfile.AISpreadDegrees) || RuntimeProfile.AISpreadDegrees < 0.0f)
    {
        return false;
    }
    FRedFactionAltAIShotPlan Plan;
    Plan.Origin = ResolveAltAIWeaponFireOrigin(RuntimeProfile, bAltFire);
    if (Plan.Origin.ContainsNaN())
    {
        return false;
    }
    const bool bPhysical = RuntimeProfile.ImpactMode == ERedFactionWeaponImpactMode::TimedExplosiveProjectile;
    FVector AimPoint = ObservedTargetLocation;
    if (bPhysical)
    {
        if (!IsValid(PreviewEnemyLevelActor.Get()) ||
            !PreviewEnemyLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
            !FMath::IsFinite(RuntimeProfile.ProjectileCollisionRadius) || RuntimeProfile.ProjectileCollisionRadius <= 0.0f ||
            !FMath::IsFinite(RuntimeProfile.ProjectileSpeed) || RuntimeProfile.ProjectileSpeed <= 0.0f ||
            !FMath::IsFinite(RuntimeProfile.ProjectileLifetimeSeconds) || RuntimeProfile.ProjectileLifetimeSeconds <= 0.0f)
        {
            return false;
        }
        AimPoint = FRedFactionAltAIAim::SolveInterceptPoint(Plan.Origin,
            ObservedTargetLocation, ObservedTargetVelocity, RuntimeProfile.ProjectileSpeed,
            FRedFactionAIPipelineProfile::ForPipeline(AIPipeline).MaximumProjectileLeadSeconds);
    }
    const FVector AimDirection = (AimPoint - Plan.Origin).GetSafeNormal();
    if (AimPoint.ContainsNaN() || AimDirection.ContainsNaN() || AimDirection.IsNearlyZero())
    {
        return false;
    }

    if (RuntimeProfile.ImpactMode == ERedFactionWeaponImpactMode::MeleeStrike)
    {
        const float Reach = RedFactionAltAI::ResolveMeleeReachCentimeters(RuntimeProfile);
        FRedFactionAltAIPlannedShot& Shot = Plan.Shots.AddDefaulted_GetRef();
        Shot.Direction = AimDirection;
        FCollisionQueryParams MeleeQueryParams(TEXT("RedFactionAltAIMeleeContact"), true);
        MeleeQueryParams.bReturnFaceIndex = true;
        MeleeQueryParams.AddIgnoredActor(this);
        // Melee has its own collision owner, separate from the RF multiplayer
        // instant-fire adapter. Keep aiming at the observation; a silent move
        // can make the swing miss, but must never redirect it to the live body.
        Shot.bHasHit = Reach > KINDA_SMALL_NUMBER && World->LineTraceSingleByChannel(
            Shot.Hit, Plan.Origin, Plan.Origin + AimDirection * Reach,
            ECC_Visibility, MeleeQueryParams);
        const AActor* HitActor = Shot.Hit.GetActor();
        if (!Shot.bHasHit || !Shot.Hit.Component.IsValid() || !IsValid(HitActor) ||
            Shot.Hit.ImpactPoint.ContainsNaN() ||
            (HitActor != TargetPawn && HitActor->GetOwner() != TargetPawn))
        {
            return false;
        }
        OutPlan = MoveTemp(Plan);
        return true;
    }

    const bool bBlastRisk = FMath::IsFinite(RuntimeProfile.Radius) && RuntimeProfile.Radius > KINDA_SMALL_NUMBER &&
        (bPhysical || RuntimeProfile.ImpactMode == ERedFactionWeaponImpactMode::ExplosiveSphere);
    const auto IsUnsafeImpact = [&](const FHitResult& Hit)
    {
        if (Hit.ImpactPoint.ContainsNaN())
        {
            return true;
        }
        const ARedFactionBrowserCharacter* HitCharacter = Cast<ARedFactionBrowserCharacter>(Hit.GetActor());
        if (!HitCharacter && Hit.GetActor())
        {
            HitCharacter = Cast<ARedFactionBrowserCharacter>(Hit.GetActor()->GetOwner());
        }
        // Use actual contacts, including MP analytic bodies and secondary
        // penetration/ricochet hits. A living Deathmatch opponent intercepted
        // by the shot is not a protected squad member.
        if (IsValid(HitCharacter) && HitCharacter != this && HitCharacter != TargetPawn &&
            HitCharacter->bPreviewEnemy && !HitCharacter->IsCombatDead() &&
            !HitCharacter->bMultiplayerCorpsePresentation &&
            !RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(this,HitCharacter))
        {
            return true;
        }
        if (!bBlastRisk)
        {
            return false;
        }
        if (FVector::Dist(Hit.ImpactPoint, GetActorLocation()) <= RuntimeProfile.Radius +
            FMath::Max(GetRetailCollisionRadiusCentimeters(), 34.0f))
        {
            return true;
        }
        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
        {
            const ARedFactionBrowserCharacter* Candidate = *It;
            if (!IsValid(Candidate) || Candidate == this || Candidate == TargetPawn ||
                !Candidate->bPreviewEnemy || Candidate->IsCombatDead() || Candidate->bMultiplayerCorpsePresentation)
            {
                continue;
            }
            const bool bBothAuthored = bPreviewEnemyHasOriginalSourceEntity && Candidate->bPreviewEnemyHasOriginalSourceEntity;
            const bool bAlly = !RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(this,Candidate) &&
                (!bBothAuthored || (PreviewEnemyOriginalFriendlinessCode != 3 &&
                    PreviewEnemyOriginalFriendlinessCode == Candidate->PreviewEnemyOriginalFriendlinessCode));
            if (bAlly && FVector::Dist(Candidate->GetActorLocation() + FVector(0, 0, 40), Hit.ImpactPoint) <=
                RuntimeProfile.Radius + FMath::Max(Candidate->GetRetailCollisionRadiusCentimeters(), 34.0f))
            {
                return true;
            }
        }
        return false;
    };

    FCollisionQueryParams ShotQueryParams(TEXT("RedFactionPreviewEnemyFireTrace"), true);
    ShotQueryParams.AddIgnoredActor(this);
    const int32 ShotCount = bPhysical ? 1 : FMath::Max(RuntimeProfile.ProjectileCount, 1);
    Plan.Shots.Reserve(ShotCount);
    for (int32 Index = 0; Index < ShotCount; ++Index)
    {
        FRedFactionAltAIPlannedShot& Shot = Plan.Shots.AddDefaulted_GetRef();
        Shot.Direction = RedFactionCombat::SampleSpreadDirection(AimDirection, RuntimeProfile.AISpreadDegrees);
        if (Shot.Direction.ContainsNaN() || Shot.Direction.IsNearlyZero())
        {
            return false;
        }
        if (bPhysical)
        {
            // This is the existing initial straight-segment policy applied to
            // the executed direction. Gravity, homing, bounce and the complete
            // fuse lifetime still require a separate trajectory model.
            if (IsAltAIWeaponShotSegmentObstructed(TargetPawn, Plan.Origin,
                    Plan.Origin + Shot.Direction * FVector::Dist(Plan.Origin, AimPoint), RuntimeProfile))
            {
                return false;
            }
        }
        else if (RuntimeProfile.bPiercing && RuntimeProfile.PiercingPower > 0.0f)
        {
            // Cache the complete resolved chain. A second trace would reroll
            // ricochets or see geometry changed by an earlier pellet's damage.
            RedFactionWeaponTrace::TracePiercingShot(World, PreviewEnemyLevelActor.Get(), Plan.Origin,
                Shot.Direction, 20000.0f, RuntimeProfile, ShotQueryParams, Shot.PiercingContacts);
            for (const FRedFactionPiercingContact& Contact : Shot.PiercingContacts)
            {
                if (IsUnsafeImpact(Contact.Hit))
                {
                    return false;
                }
            }
        }
        else
        {
            Shot.bHasHit = RedFactionWeaponTrace::TraceWeaponShot(World, Plan.Origin,
                Plan.Origin + Shot.Direction * 20000.0f, RuntimeProfile, ShotQueryParams, Shot.Hit);
            if (Shot.bHasHit && IsUnsafeImpact(Shot.Hit))
            {
                return false;
            }
        }
    }
    OutPlan = MoveTemp(Plan);
    return true;
}
