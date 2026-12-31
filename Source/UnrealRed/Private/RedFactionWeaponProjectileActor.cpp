#include "RedFactionWeaponProjectileActor.h"
#include "RedFactionRealLevelTestFixture.h"

#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlassPhysics.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionWeaponImpactDecalActor.h"
#include "RedFactionWeaponImpactRouting.h"
#include "RedFactionWeaponGeomod.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "Sound/SoundWaveProcedural.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionPBRMaterialLibrary.h"
#include <cmath>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionWeaponProjectile, Log, All);

namespace
{
    bool IsLocalMultiplayerProjectileGameplayActive(const UWorld* World)
    {
        const auto* State = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
        return !State || State->IsLocalMultiplayerGameplayActive();
    }

    constexpr float RetailProjectileReferenceFrameSeconds = 1.0f / 30.0f;
    constexpr float RetailHomingScanIntervalSeconds = 0.2f;
    constexpr float RetailMinimumHomingTargetRadiusCentimeters = 50.0f;
    constexpr float RetailHomingOvershootDistanceCentimeters = 300.0f;
    constexpr float RetailHomingOvershootAlignment = 0.9f;
    constexpr float RetailDynamicLightBrightnessToUnrealIntensity = 3600.0f;
    constexpr float RetailProjectileInitialLife = 10.0f;
    // RF radial_damage (0x004BAA46) admits only radius > the widened 0.1f
    // constant at 0x00630FC0. Authored RF float radii convert to centimeters.
    constexpr float RetailMinimumRadialDamageRadiusCentimeters = 0.1f * 100.0f;
    // A replicated property is durable, unlike an unreliable multicast, but
    // the actor still needs to survive long enough for a connection to open
    // or update its channel after a same-frame high-speed impact.
    constexpr float RetailProjectileImpactReplicationLingerSeconds = 1.0f;
    constexpr double RetailProjectileContactPresentationLifetimeSeconds = 1.0;
    constexpr double ProjectilePresentationAudioRetryIntervalSeconds = 0.1;
    constexpr float RetailProjectileGlowFlickerSamplesPerSecond = 15.0f;
    constexpr int32 RetailProjectileGlowFlickerSampleCount = 15;

    // RF.exe 0x006615FC, selected only when weapon flags 0x8 (flickers)
    // and 0x10 (thruster) are both set.
    constexpr float RetailProjectileGlowThrusterFlickerCurve[
        RetailProjectileGlowFlickerSampleCount] = {
        0.46822500228881836f,
        0.16876499354839325f,
        0.3189449906349182f,
        0.2928659915924072f,
        0.5533570051193237f,
        0.46822500228881836f,
        0.1804559975862503f,
        0.4184649884700775f,
        0.4899579882621765f,
        1.0f,
        0.46822500228881836f,
        0.5998200178146362f,
        0.664717972278595f,
        0.29421499371528625f,
        0.0f,
    };

    // RF.exe 0x00661638, selected when flickers is set without thruster.
    constexpr float RetailProjectileGlowFlickerCurve[
        RetailProjectileGlowFlickerSampleCount] = {
        0.7682250142097473f,
        0.9687650203704834f,
        0.8189449906349182f,
        0.8928660154342651f,
        0.8533570170402527f,
        0.9682250022888184f,
        0.780456006526947f,
        0.818464994430542f,
        0.9899579882621765f,
        1.0f,
        0.7682250142097473f,
        0.9998199939727783f,
        0.664717972278595f,
        0.7942150235176086f,
        0.800000011920929f,
    };

    struct FRfProjectileGlowFlickerSample
    {
        float Phase = 0.0f;
        float RadiusScale = 1.0f;
        int32 SampleIndex = INDEX_NONE;
    };

    FRfProjectileGlowFlickerSample AdvanceRfProjectileGlowFlicker(
        const float CurrentPhase,
        const float DeltaSeconds,
        const bool bFlickers,
        const bool bUsesThrusterCurve)
    {
        FRfProjectileGlowFlickerSample Result;
        Result.Phase = FMath::IsFinite(CurrentPhase)
            ? FMath::Max(CurrentPhase, 0.0f)
            : 0.0f;
        if (!bFlickers)
        {
            return Result;
        }

        if (FMath::IsFinite(DeltaSeconds) && DeltaSeconds > 0.0f)
        {
            Result.Phase +=
                DeltaSeconds * RetailProjectileGlowFlickerSamplesPerSecond;
        }
        // rf_projectile_postphysics_update resets to zero rather than carrying
        // frame overshoot once the 15-sample phase reaches the table end.
        if (!FMath::IsFinite(Result.Phase) ||
            Result.Phase >=
                static_cast<float>(RetailProjectileGlowFlickerSampleCount))
        {
            Result.Phase = 0.0f;
        }

        Result.SampleIndex = FMath::Clamp(
            FMath::TruncToInt(Result.Phase),
            0,
            RetailProjectileGlowFlickerSampleCount - 1);
        Result.RadiusScale = bUsesThrusterCurve
            ? RetailProjectileGlowThrusterFlickerCurve[Result.SampleIndex]
            : RetailProjectileGlowFlickerCurve[Result.SampleIndex];
        return Result;
    }

    float ResolveRfOriginalProjectileGlowOuterRadius(
        const float AuthoredOuterRadius,
        const float Phase,
        const bool bFlickers,
        const bool bUsesThrusterCurve)
    {
        if (!FMath::IsFinite(AuthoredOuterRadius) ||
            AuthoredOuterRadius <= 0.0f)
        {
            return 0.0f;
        }
        return AuthoredOuterRadius * AdvanceRfProjectileGlowFlicker(
            Phase,
            0.0f,
            bFlickers,
            bUsesThrusterCurve).RadiusScale;
    }

    float ResolveProjectileGlowPresentationOuterRadius(
        const float AuthoredOuterRadius,
        const float Phase,
        const bool bFlickers,
        const bool bUsesThrusterCurve,
        const bool bUseOriginalGraphicsPipeline)
    {
        return bUseOriginalGraphicsPipeline
            ? ResolveRfOriginalProjectileGlowOuterRadius(
                AuthoredOuterRadius,
                Phase,
                bFlickers,
                bUsesThrusterCurve)
            : FMath::Max(AuthoredOuterRadius, 0.0f);
    }

    bool ShouldAdvanceProjectileLifetime(const bool bRemoteCharge)
    {
        // projectile_update (0x0050D850) skips the lifetime decrement whenever
        // the source weapon carries RF's remote_charge flag (0x40).
        return !bRemoteCharge;
    }

    bool ShouldExplodeRetailProjectile(
        const float RemainingLifetimeSeconds,
        const float CurrentLife)
    {
        // projectile_update (0x0050D850) enters the common explosion path when
        // either the lifetime or common-object life field reaches zero.
        return RemainingLifetimeSeconds <= 0.0f || CurrentLife <= 0.0f;
    }

    bool ShouldApplyRetailProjectileContactDamage(
        const float BaseDamage,
        const float DamageRadius)
    {
        // projectile/object contact (0x0050C340) dispatches the direct hit
        // before radial_damage (0x004BAA30); a positive radius is not a gate.
        (void)DamageRadius;
        return FMath::IsFinite(BaseDamage) && BaseDamage > 0.0f;
    }

    float ResolveRetailExplosionDamageAlpha(
        const float Distance,
        const float DamageRadius)
    {
        if (DamageRadius <= KINDA_SMALL_NUMBER)
        {
            return 0.0f;
        }
        // radial_damage_visitor (0x004BAD10) scales the weapon's base damage
        // linearly from full damage at the origin to zero at the radius.
        return FMath::Clamp(1.0f - FMath::Max(Distance, 0.0f) / DamageRadius, 0.0f, 1.0f);
    }

    bool IsRetailRadialDamageOccluded(
        UWorld* World,
        const FVector& Origin,
        const FVector& Target,
        FCollisionQueryParams QueryParams)
    {
        // RF 0x4BAD44 calls 0x4D0220 with flags 5. That query sweeps the
        // type-9 solid list and world geometry, not character, clutter or
        // projectile object collision. Keep UE geometry/Visibility behavior,
        // but continue past these known RF object families to find real cover.
        FHitResult Hit;
        while (World->LineTraceSingleByChannel(
            Hit, Origin, Target, ECC_Visibility, QueryParams))
        {
            AActor* HitActor = Hit.GetActor();
            if (!HitActor ||
                (!HitActor->IsA<ARedFactionBrowserCharacter>() &&
                 !HitActor->IsA<ARedFactionImportedMeshActor>() &&
                 !HitActor->IsA<ARedFactionWeaponProjectileActor>()))
            {
                return true;
            }
            // Each rejected hit excludes its whole actor, so later objects
            // and a wall behind an intervening object remain queryable.
            QueryParams.AddIgnoredActor(HitActor);
        }
        return false;
    }

    float ResolveRetailProjectileLifeAfterExplosion(
        const float CurrentLife,
        const float ExplosionDamage,
        const float Distance,
        const float DamageRadius)
    {
        return CurrentLife - FMath::Max(ExplosionDamage, 0.0f) *
            ResolveRetailExplosionDamageAlpha(Distance, DamageRadius);
    }

    FVector ApplyRetailProjectileHomingVelocity(
        const FVector& CurrentVelocity,
        const FVector& DirectionToTarget,
        const float TurnTime,
        const float DeltaSeconds)
    {
        const float Speed = CurrentVelocity.Size();
        const FVector TargetDirection = DirectionToTarget.GetSafeNormal();
        if (Speed <= KINDA_SMALL_NUMBER ||
            TargetDirection.IsNearlyZero() ||
            TurnTime <= KINDA_SMALL_NUMBER ||
            DeltaSeconds <= 0.0f)
        {
            return CurrentVelocity;
        }

        // projectile_steer (0x0050E020) adds a target-facing vector with
        // magnitude speed / turn_time * (dt / 1/30), then restores old speed.
        const float SteeringMagnitude =
            (Speed / TurnTime) * (DeltaSeconds / RetailProjectileReferenceFrameSeconds);
        const FVector SteeredDirection =
            (CurrentVelocity + TargetDirection * SteeringMagnitude).GetSafeNormal();
        return SteeredDirection.IsNearlyZero()
            ? CurrentVelocity
            : SteeredDirection * Speed;
    }

    bool ShouldApplyRetailProjectileHoming(
        const bool bHoming,
        const float ElapsedSeconds,
        const float WakeupTimeSeconds)
    {
        return bHoming && ElapsedSeconds + KINDA_SMALL_NUMBER >= WakeupTimeSeconds;
    }

    bool IsRetailAutonomousHomingCandidateGeometry(
        const FVector& ProjectileLocation,
        const FVector& ProjectileForward,
        const FVector& CandidateAimPoint,
        const float CandidateCollisionRadius,
        const float ScanRange,
        const float ViewConeDegrees,
        float& OutDistance)
    {
        OutDistance = FVector::Distance(ProjectileLocation, CandidateAimPoint);
        if (CandidateCollisionRadius < RetailMinimumHomingTargetRadiusCentimeters ||
            ScanRange <= KINDA_SMALL_NUMBER ||
            OutDistance <= KINDA_SMALL_NUMBER ||
            OutDistance >= ScanRange)
        {
            return false;
        }

        const FVector DirectionToCandidate =
            (CandidateAimPoint - ProjectileLocation).GetSafeNormal();
        const FVector SafeForward = ProjectileForward.GetSafeNormal();
        if (DirectionToCandidate.IsNearlyZero() || SafeForward.IsNearlyZero())
        {
            return false;
        }

        // projectile_cone_test (0x0050DF90) treats +View Cone as a full
        // angle and compares against cos(view_cone / 2).
        const float MinimumAlignment = FMath::Cos(
            FMath::DegreesToRadians(FMath::Max(ViewConeDegrees, 0.0f) * 0.5f));
        return FVector::DotProduct(SafeForward, DirectionToCandidate) >= MinimumAlignment;
    }

    bool ShouldTerminateRetailHomingClosePass(
        const float DistanceToTarget,
        const float ForwardAlignment,
        const FString& DamageTypeName)
    {
        // projectile_update (0x0050D850) kills guided projectiles that have
        // crossed their target inside three meters. Damage type index 5 is
        // energy, which exempts Capek Cane from this termination path.
        return
            DistanceToTarget <= RetailHomingOvershootDistanceCentimeters &&
            ForwardAlignment < RetailHomingOvershootAlignment &&
            !DamageTypeName.Equals(TEXT("energy"), ESearchCase::IgnoreCase);
    }

    FRedFactionProjectilePresentationSnapshot BuildProjectilePresentationSnapshot(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        ARedFactionImportedLevelActor* LevelActor)
    {
        FRedFactionProjectilePresentationSnapshot Snapshot;
        Snapshot.LevelActor = LevelActor;
        Snapshot.LevelGeneration = LevelActor
            ? LevelActor->GetImportedLevelGeneration()
            : 0;
        Snapshot.WeaponName = WeaponProfile.WeaponName;
        Snapshot.ProjectileMeshFileName = WeaponProfile.ProjectileMeshFileName;
        Snapshot.TrailEmitterName = WeaponProfile.TrailEmitterName;
        Snapshot.FlySoundFileName = WeaponProfile.FlySoundFileName;
        Snapshot.FlySoundMinimumDistance = WeaponProfile.FlySoundMinimumDistance;
        Snapshot.FlySoundVolume = WeaponProfile.FlySoundVolume;
        Snapshot.GlowInnerRadius = WeaponProfile.ProjectileGlowInnerRadius;
        Snapshot.GlowOuterRadius = WeaponProfile.ProjectileGlowOuterRadius;
        Snapshot.GlowBrightness = WeaponProfile.ProjectileGlowBrightness;
        Snapshot.GlowColor = WeaponProfile.ProjectileGlowColor;
        Snapshot.bGlowFlickers = WeaponProfile.bProjectileGlowFlickers;
        Snapshot.bGlowUsesThrusterCurve =
            WeaponProfile.bProjectileGlowUsesThrusterCurve;
        WeaponProfile.ImpactSoundSetNamesByMaterial.GenerateKeyArray(
            Snapshot.ImpactSoundMaterialNames);
        Snapshot.ImpactSoundMaterialNames.Sort();
        Snapshot.ImpactSoundSetNames.Reserve(
            Snapshot.ImpactSoundMaterialNames.Num());
        for (const FString& MaterialName : Snapshot.ImpactSoundMaterialNames)
        {
            Snapshot.ImpactSoundSetNames.Add(
                WeaponProfile.ImpactSoundSetNamesByMaterial.FindRef(MaterialName));
        }
        Snapshot.ImpactVclipNames = WeaponProfile.ImpactVclipNames;
        Snapshot.ImpactVclipRadii = WeaponProfile.ImpactVclipRadii;
        Snapshot.ScorchBitmapName = WeaponProfile.ScorchBitmapName;
        Snapshot.ScorchSize = WeaponProfile.ScorchSize;
        Snapshot.GlassDecalBitmapName = WeaponProfile.GlassDecalBitmapName;
        Snapshot.GlassDecalSize = WeaponProfile.GlassDecalSize;
        Snapshot.RicochetBitmapName = WeaponProfile.RicochetBitmapName;
        Snapshot.RicochetSize = WeaponProfile.RicochetSize;
        Snapshot.ProjectileCollisionRadius = WeaponProfile.ProjectileCollisionRadius;
        Snapshot.bGlow = WeaponProfile.bProjectileGlow;
        Snapshot.bConfigured = true;
        return Snapshot;
    }

    bool IsProjectileLevelGenerationCurrent(
        const bool bLevelValid,
        const bool bLevelReady,
        const int64 BoundGeneration,
        const int64 CurrentGeneration)
    {
        return bLevelValid &&
            bLevelReady &&
            BoundGeneration > 0 &&
            BoundGeneration == CurrentGeneration;
    }

    bool IsProjectileLevelGenerationStale(
        const int64 BoundGeneration,
        const int64 CurrentGeneration)
    {
        return BoundGeneration > 0 && CurrentGeneration > BoundGeneration;
    }

    double ResolveProjectilePresentationServerTimeSeconds(const AActor* ProjectileActor)
    {
        const UWorld* World = ProjectileActor ? ProjectileActor->GetWorld() : nullptr;
        if (!World)
        {
            return 0.0;
        }
        if (const AGameStateBase* GameState = World->GetGameState())
        {
            return GameState->GetServerWorldTimeSeconds();
        }
        return World->GetTimeSeconds();
    }

    bool IsProjectileContactPresentationFresh(
        const FRedFactionProjectileImpactPresentationSnapshot& Snapshot,
        const double CurrentServerWorldTimeSeconds)
    {
        if (!Snapshot.bPresentContact || Snapshot.ContactSequence == 0u)
        {
            return false;
        }

        // A small negative age can occur while GameState's replicated server
        // delta converges. Clamp it to zero instead of discarding a new event.
        const double ContactAgeSeconds = FMath::Max(
            CurrentServerWorldTimeSeconds - Snapshot.ContactServerWorldTimeSeconds,
            0.0);
        return ContactAgeSeconds <= RetailProjectileContactPresentationLifetimeSeconds;
    }

    FRedFactionProjectileImpactPresentationSnapshot BuildProjectileImpactPresentationSnapshot(
        const FRedFactionProjectileImpactPresentationSnapshot& PreviousSnapshot,
        const FVector& ImpactLocation,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        const FString& SurfaceTextureName,
        const bool bHasWorldImpact,
        const bool bLiquidWorldImpact,
        const bool bIncludeContact,
        const bool bIncludeLiquidContact,
        const bool bIncludeExplosion,
        const double ServerWorldTimeSeconds,
        const bool bPreserveOriginalWorldGlowThroughContactFrame = false)
    {
        FRedFactionProjectileImpactPresentationSnapshot Snapshot;
        Snapshot.ImpactLocation = ImpactLocation;
        Snapshot.SurfaceNormal = SurfaceNormal.GetSafeNormal();
        if (Snapshot.SurfaceNormal.IsNearlyZero())
        {
            Snapshot.SurfaceNormal = FVector::UpVector;
        }
        Snapshot.ForwardDirection = ForwardDirection.GetSafeNormal();
        if (Snapshot.ForwardDirection.IsNearlyZero())
        {
            Snapshot.ForwardDirection = FVector::ForwardVector;
        }
        Snapshot.SurfaceTextureName = SurfaceTextureName;
        Snapshot.Sequence = PreviousSnapshot.Sequence == MAX_uint32
            ? 1u
            : PreviousSnapshot.Sequence + 1u;
        Snapshot.bHasWorldImpact = bHasWorldImpact;
        Snapshot.bLiquidWorldImpact = bLiquidWorldImpact;
        Snapshot.bPresentContact = bIncludeContact;
        Snapshot.bPresentLiquidContact =
            bIncludeContact && bIncludeLiquidContact && bLiquidWorldImpact;
        if (bIncludeContact)
        {
            Snapshot.ContactLocation = ImpactLocation;
            Snapshot.ContactSurfaceNormal = Snapshot.SurfaceNormal;
            Snapshot.ContactForwardDirection = Snapshot.ForwardDirection;
            Snapshot.ContactSurfaceTextureName = SurfaceTextureName;
            Snapshot.ContactSequence = Snapshot.Sequence;
            Snapshot.ContactServerWorldTimeSeconds = ServerWorldTimeSeconds;
            Snapshot.bContactHasWorldImpact = bHasWorldImpact;
            Snapshot.bContactLiquidWorldImpact = bLiquidWorldImpact;
        }
        else if (bIncludeExplosion &&
            PreviousSnapshot.bTriggered &&
            IsProjectileContactPresentationFresh(
                PreviousSnapshot,
                ServerWorldTimeSeconds))
        {
            // Replication coalesces repeated writes to one property. Carry the
            // current preceding contact payload into a terminal event so a
            // same-frame sticky detonation cannot erase an as-yet-unsent
            // contact. Old sticky contacts are deliberately not resurrected.
            Snapshot.ContactLocation = PreviousSnapshot.ContactLocation;
            Snapshot.ContactSurfaceNormal = PreviousSnapshot.ContactSurfaceNormal;
            Snapshot.ContactForwardDirection = PreviousSnapshot.ContactForwardDirection;
            Snapshot.ContactSurfaceTextureName = PreviousSnapshot.ContactSurfaceTextureName;
            Snapshot.ContactSequence = PreviousSnapshot.ContactSequence;
            Snapshot.ContactServerWorldTimeSeconds =
                PreviousSnapshot.ContactServerWorldTimeSeconds;
            Snapshot.bContactHasWorldImpact = PreviousSnapshot.bContactHasWorldImpact;
            Snapshot.bContactLiquidWorldImpact = PreviousSnapshot.bContactLiquidWorldImpact;
            Snapshot.bPresentContact = true;
            Snapshot.bPresentLiquidContact = PreviousSnapshot.bPresentLiquidContact;
        }
        Snapshot.bPresentExplosion = bIncludeExplosion;
        Snapshot.bPreserveOriginalWorldGlowThroughContactFrame =
            bIncludeExplosion &&
            bPreserveOriginalWorldGlowThroughContactFrame;
        Snapshot.bTerminal = bIncludeExplosion;
        Snapshot.bTriggered = true;
        return Snapshot;
    }

    bool ShouldPresentProjectileImpactSnapshot(
        const FRedFactionProjectileImpactPresentationSnapshot& Snapshot,
        const uint32 LastPresentedSequence,
        const bool bHasPresentationConfiguration)
    {
        return
            bHasPresentationConfiguration &&
            Snapshot.bTriggered &&
            Snapshot.Sequence != 0u &&
            Snapshot.Sequence != LastPresentedSequence;
    }

    bool ShouldPresentProjectileImpactContact(
        const FRedFactionProjectileImpactPresentationSnapshot& Snapshot,
        const uint32 LastPresentedContactSequence,
        const double CurrentServerWorldTimeSeconds)
    {
        return
            Snapshot.bPresentContact &&
            Snapshot.ContactSequence != 0u &&
            Snapshot.ContactSequence != LastPresentedContactSequence &&
            (Snapshot.bTerminal || IsProjectileContactPresentationFresh(
                Snapshot,
                CurrentServerWorldTimeSeconds));
    }

    struct FProjectileImpactPresentationActions
    {
        bool bImpactVisualEventDue = false;
        bool bContactVisualEventDue = false;
        bool bPresentImpactVisuals = false;
        bool bPresentContactVisuals = false;
        bool bImpactFoleyEventDue = false;
        bool bContactFoleyEventDue = false;
        bool bImpactFoleyRequested = false;
        bool bContactFoleyRequested = false;
        bool bPresentImpactFoley = false;
        bool bPresentContactFoley = false;
        bool bContactExpired = false;
        bool bFoleyDeferred = false;
    };

    FProjectileImpactPresentationActions ResolveProjectileImpactPresentationActions(
        const FRedFactionProjectileImpactPresentationSnapshot& ImpactSnapshot,
        const FRedFactionProjectilePresentationSnapshot& PresentationSnapshot,
        const uint32 LastPresentedImpactSequence,
        const uint32 LastPresentedContactSequence,
        const uint32 LastPresentedImpactFoleySequence,
        const uint32 LastPresentedContactFoleySequence,
        const double CurrentServerWorldTimeSeconds,
        const bool bHasCharacterAudioHost,
        const bool bDedicatedServer)
    {
        FProjectileImpactPresentationActions Actions;
        if (!PresentationSnapshot.bConfigured ||
            !ImpactSnapshot.bTriggered ||
            ImpactSnapshot.Sequence == 0u)
        {
            return Actions;
        }

        Actions.bImpactVisualEventDue = ShouldPresentProjectileImpactSnapshot(
            ImpactSnapshot,
            LastPresentedImpactSequence,
            true);
        Actions.bContactVisualEventDue =
            ImpactSnapshot.bPresentContact &&
            ImpactSnapshot.ContactSequence != 0u &&
            ImpactSnapshot.ContactSequence != LastPresentedContactSequence;
        Actions.bPresentImpactVisuals = Actions.bImpactVisualEventDue;
        Actions.bPresentContactVisuals = ShouldPresentProjectileImpactContact(
            ImpactSnapshot,
            LastPresentedContactSequence,
            CurrentServerWorldTimeSeconds);
        Actions.bContactExpired =
            Actions.bContactVisualEventDue &&
            !ImpactSnapshot.bTerminal &&
            !IsProjectileContactPresentationFresh(
                ImpactSnapshot,
                CurrentServerWorldTimeSeconds);

        Actions.bImpactFoleyEventDue =
            ImpactSnapshot.Sequence != LastPresentedImpactFoleySequence;
        Actions.bContactFoleyEventDue =
            ImpactSnapshot.bPresentContact &&
            ImpactSnapshot.ContactSequence != 0u &&
            ImpactSnapshot.ContactSequence != LastPresentedContactFoleySequence;
        const bool bContactIsCurrent =
            ImpactSnapshot.bTerminal ||
            IsProjectileContactPresentationFresh(
                ImpactSnapshot,
                CurrentServerWorldTimeSeconds);
        Actions.bContactFoleyRequested =
            Actions.bContactFoleyEventDue &&
            bContactIsCurrent &&
            ((ImpactSnapshot.bContactHasWorldImpact &&
                PresentationSnapshot.ImpactSoundSetNames.Num() > 0) ||
             ImpactSnapshot.bPresentLiquidContact);
        Actions.bImpactFoleyRequested =
            Actions.bImpactFoleyEventDue &&
            ImpactSnapshot.bPresentExplosion &&
            PresentationSnapshot.ImpactVclipNames.Num() > 0;

        if (bDedicatedServer)
        {
            return Actions;
        }

        Actions.bPresentContactFoley =
            Actions.bContactFoleyRequested && bHasCharacterAudioHost;
        Actions.bPresentImpactFoley =
            Actions.bImpactFoleyRequested && bHasCharacterAudioHost;
        Actions.bFoleyDeferred =
            !bHasCharacterAudioHost &&
            (Actions.bContactFoleyRequested || Actions.bImpactFoleyRequested);
        return Actions;
    }

    bool ShouldWaitForProjectilePresentationAudioOwner(
        const bool bAudioRequested,
        const bool bHasCharacterOwner,
        const bool bDedicatedServer)
    {
        return bAudioRequested && !bHasCharacterOwner && !bDedicatedServer;
    }

    bool ShouldRetryProjectilePresentationAudio(
        const bool bFlightAudioPending,
        const bool bImpactFoleyPending,
        const bool bHasCharacterAudioHost,
        const bool bDedicatedServer)
    {
        return
            !bDedicatedServer &&
            bHasCharacterAudioHost &&
            (bFlightAudioPending || bImpactFoleyPending);
    }

    ARedFactionBrowserCharacter* ResolveProjectileAudioCharacter(AActor* ProjectileActor)
    {
        if (!ProjectileActor)
        {
            return nullptr;
        }
        if (ARedFactionBrowserCharacter* SourceCharacter =
                Cast<ARedFactionBrowserCharacter>(ProjectileActor->GetOwner()))
        {
            return SourceCharacter;
        }

        // Stream/decode helpers use the character as a world/cache host, not
        // as the spatial sound source. An always-relevant terminal carrier can
        // arrive while its distant owner pawn remains irrelevant, so prefer a
        // locally controlled character and then any mapped character.
        UWorld* World = ProjectileActor->GetWorld();
        ARedFactionBrowserCharacter* FirstMappedCharacter = nullptr;
        if (!World)
        {
            return nullptr;
        }
        for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(World);
             CharacterIterator;
             ++CharacterIterator)
        {
            ARedFactionBrowserCharacter* Candidate = *CharacterIterator;
            if (!IsValid(Candidate))
            {
                continue;
            }
            if (Candidate->IsLocallyControlled())
            {
                return Candidate;
            }
            if (!FirstMappedCharacter)
            {
                FirstMappedCharacter = Candidate;
            }
        }
        return FirstMappedCharacter;
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileMaterialOnlyPipelineTransitionTest,
    "UnrealRed.Graphics.ProjectileMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileMaterialOnlyPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    TStrongObjectPtr<URedFactionPBRMaterialLibrary> Library(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary")));
    if (!TestNotNull(TEXT("The projectile transition can load the shipped PBR library"), Library.Get()) ||
        !TestTrue(TEXT("The shipped PBR library has a projectile fixture"), Library->Entries.Num() > 0))
    {
        return false;
    }

    const FString LogicalName = Library->Entries[0].LogicalName;
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    UTexture2D* OriginalTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The projectile transition primes isolated pipeline texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                LogicalName,
                OriginalTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    ARedFactionWeaponProjectileActor* Projectile =
        NewObject<ARedFactionWeaponProjectileActor>(
            GetTransientPackage(),
            NAME_None,
            RF_Transient);
    if (!TestNotNull(TEXT("The projectile transition fixture is available"), Projectile))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FRedFactionMeshSection SourceSection;
    SourceSection.TextureName = LogicalName;
    SourceSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(60.0, 0.0, 0.0),
        FVector(0.0, 60.0, 0.0),
    };
    SourceSection.Indices = {0, 1, 2};
    SourceSection.Normals.Init(FVector::UpVector, 3);
    SourceSection.UV0 = {
        FVector2D(0.0, 0.0),
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0),
    };
    SourceSection.VertexColors.Init(FLinearColor::White, 3);
    Projectile->ProjectileVisualSections = {SourceSection};

    FString BuildError;
    if (!TestTrue(
            TEXT("The Original projectile fixture builds"),
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                Projectile,
                Projectile->ProjectileMeshComponent,
                Projectile->ProjectileVisualSections,
                false,
                BuildError,
                ERedFactionGraphicsPipeline::Original)))
    {
        AddError(BuildError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    UMaterialInterface* OriginalMaterial =
        Projectile->ProjectileMeshComponent->GetMaterial(0);
    const TArray<FVector> LiveVertices = {
        FVector(17.0, 4.0, 8.0),
        FVector(77.0, 4.0, 8.0),
        FVector(17.0, 64.0, 8.0),
    };
    const TArray<FVector2D> EmptyUVs;
    const TArray<FProcMeshTangent> EmptyTangents;
    Projectile->ProjectileMeshComponent->UpdateMeshSection_LinearColor(
        0,
        LiveVertices,
        SourceSection.Normals,
        SourceSection.UV0,
        EmptyUVs,
        EmptyUVs,
        EmptyUVs,
        SourceSection.VertexColors,
        EmptyTangents);

    const FRotator LiveRotation(5.0, 91.0, -4.0);
    const FVector LiveVelocity(2100.0, -350.0, 125.0);
    Projectile->ProjectileMeshComponent->SetRelativeRotation(LiveRotation);
    Projectile->ProjectileMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Projectile->ProjectileMovementComponent->Velocity = LiveVelocity;
    Projectile->RemainingLifetimeSeconds = 3.75f;
    Projectile->HomingElapsedSeconds = 0.625f;
    Projectile->bConfigured = true;
    Projectile->bMovementPaused = false;

    Projectile->RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* LiveSection =
        Projectile->ProjectileMeshComponent->GetProcMeshSection(0);
    if (TestNotNull(TEXT("The projectile keeps its live procedural section"), LiveSection))
    {
        TestEqual(
            TEXT("The projectile keeps its live vertex count"),
            LiveSection->ProcVertexBuffer.Num(),
            LiveVertices.Num());
        for (int32 VertexIndex = 0; VertexIndex < LiveVertices.Num(); ++VertexIndex)
        {
            TestTrue(
                TEXT("The projectile transition preserves each live vertex"),
                LiveSection->ProcVertexBuffer[VertexIndex].Position.Equals(
                    LiveVertices[VertexIndex],
                    0.01));
        }
    }

    UMaterialInstanceDynamic* UnrealMaterial = Cast<UMaterialInstanceDynamic>(
        Projectile->ProjectileMeshComponent->GetMaterial(0));
    TestNotNull(TEXT("The projectile receives an Unreal material instance"), UnrealMaterial);
    if (UnrealMaterial)
    {
        TestTrue(TEXT("The projectile replaces its Original material"), UnrealMaterial != OriginalMaterial);
        TestTrue(
            TEXT("The projectile enables the shipped PBR response"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(TEXT("PreviewPBREnabled")),
                1.0f));
    }
    TestTrue(
        TEXT("The projectile preserves its authored VFX orientation"),
        Projectile->ProjectileMeshComponent->GetRelativeRotation().Equals(
            LiveRotation,
            0.01));
    TestEqual(
        TEXT("The projectile preserves mesh collision policy"),
        Projectile->ProjectileMeshComponent->GetCollisionEnabled(),
        ECollisionEnabled::NoCollision);
    TestTrue(
        TEXT("The projectile preserves flight velocity"),
        Projectile->ProjectileMovementComponent->Velocity.Equals(
            LiveVelocity,
            0.01));
    TestTrue(
        TEXT("The projectile preserves lifetime and homing clocks"),
        FMath::IsNearlyEqual(Projectile->RemainingLifetimeSeconds, 3.75f) &&
            FMath::IsNearlyEqual(Projectile->HomingElapsedSeconds, 0.625f));
    TestTrue(
        TEXT("The Unreal projectile uses dynamic mesh shadows"),
        Projectile->ProjectileMeshComponent->CastShadow);

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRemoteChargeLifetimeTest,
    "UnrealRed.Weapon.RemoteChargeLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRemoteChargeLifetimeTest::RunTest(const FString& Parameters)
{
    TestTrue(TEXT("Ordinary timed projectiles age"), ShouldAdvanceProjectileLifetime(false));
    return TestFalse(TEXT("Live Remote Charges do not age before detonation"), ShouldAdvanceProjectileLifetime(true));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileContactDamageTest,
    "UnrealRed.Weapon.ProjectileContactDamage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileContactDamageTest::RunTest(const FString& Parameters)
{
    TestTrue(
        TEXT("A zero-radius projectile applies its direct contact damage"),
        ShouldApplyRetailProjectileContactDamage(100.0f, 0.0f));
    TestTrue(
        TEXT("An explosive projectile applies direct contact damage before radial damage"),
        ShouldApplyRetailProjectileContactDamage(100.0f, 500.0f));
    TestFalse(
        TEXT("A zero-damage projectile has no direct contact mutation"),
        ShouldApplyRetailProjectileContactDamage(0.0f, 500.0f));
    return TestFalse(
        TEXT("Non-finite contact damage is rejected"),
        ShouldApplyRetailProjectileContactDamage(
            std::numeric_limits<float>::quiet_NaN(),
            500.0f));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileExplosionFalloffTest,
    "UnrealRed.Weapon.ProjectileExplosionFalloff",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileExplosionFalloffTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("An explosion applies full damage at its origin"),
        ResolveRetailExplosionDamageAlpha(0.0f, 500.0f), 1.0f);
    TestEqual(TEXT("An explosion applies half damage halfway to its radius"),
        ResolveRetailExplosionDamageAlpha(250.0f, 500.0f), 0.5f);
    TestEqual(TEXT("An explosion reaches zero damage at its radius"),
        ResolveRetailExplosionDamageAlpha(500.0f, 500.0f), 0.0f);
    TestEqual(TEXT("An explosion cannot apply negative damage beyond its radius"),
        ResolveRetailExplosionDamageAlpha(750.0f, 500.0f), 0.0f);
    return TestEqual(TEXT("A zero-radius weapon has no radial damage"),
        ResolveRetailExplosionDamageAlpha(0.0f, 0.0f), 0.0f);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRadialEntryRuntimeTest,
    "UnrealRed.Weapon.RadialEntryRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRadialEntryRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("RadialEntryRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedRadialWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedRadialWorld()
        {
            if (World) { World->EndPlay(EEndPlayReason::Quit); }
            if (Instance) { Instance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_radial_entry_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    UWorld* World = Fixture.World;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("The radial-entry runtime world failed to initialize.") : Error);
        return false;
    }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    World->TimeSeconds = 100.0;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FVector Origin(0, 0, 96);
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(Origin, FRotator::ZeroRotator, Spawn);
    auto* Emitter = World->SpawnActor<ARedFactionWeaponProjectileActor>(Spawn);
    if (!Target || !Emitter)
    {
        AddError(TEXT("The radial-entry actors failed to spawn."));
        return false;
    }
    if (!TestTrue(TEXT("Selected-install body initialization establishes a real live damage target"),
        Target->HasActorBegunPlay() && Target->IsAltAICombatTargetAvailable())) { return false; }
    Target->SetActorTickEnabled(false);
    Target->GetCharacterMovement()->SetComponentTickEnabled(false);
    Target->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Target->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Target->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    Target->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    // Multiplayer damage rules keep this fixture independent of the chosen
    // character class's authored damage factors. The source is not the target.
    Target->SetWeaponMultiplayerRules(true);
    Emitter->SetActorTickEnabled(false);
    Emitter->CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Emitter->ProjectileMovementComponent->SetComponentTickEnabled(false);
    const auto ResetVitals = [&]()
    {
        Target->CurrentLife = Target->MaximumLife = 1000.0f;
        Target->CurrentArmor = Target->MaximumArmor = 0.0f;
    };
    const auto ApplyRadial = [&](const float Radius)
    {
        ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(
            World, Emitter, nullptr, Origin, Radius, 20.0f, TEXT("explosive"), 1.0f, 0.0f);
    };

    // These are adjacent representable UE floats, not a loose epsilon test.
    // The authored RF 0.1f boundary converts to exactly 10.0f centimeters.
    const float Boundary = 0.1f * 100.0f;
    const float BelowBoundary = std::nextafter(Boundary, 0.0f);
    const float AboveBoundary = std::nextafter(Boundary, std::numeric_limits<float>::infinity());
    TestEqual(TEXT("The authored radial boundary converts to ten centimeters"), Boundary, 10.0f);
    TestEqual(TEXT("The next RF radius float maps to the next centimeter float at this boundary"),
        std::nextafter(0.1f, std::numeric_limits<float>::infinity()) * 100.0f, AboveBoundary);
    for (const float Radius : {0.0f, 5.0f, BelowBoundary, Boundary})
    {
        ResetVitals();
        ApplyRadial(Radius);
        TestEqual(FString::Printf(TEXT("Radial entry rejects radius %.9f cm without life mutation"), Radius),
            Target->CurrentLife, 1000.0f);
        TestEqual(TEXT("Rejected radial entry preserves armor"), Target->CurrentArmor, 0.0f);
    }
    ResetVitals();
    ApplyRadial(AboveBoundary);
    TestEqual(TEXT("The first representable radius above the boundary reaches actual character damage"),
        Target->CurrentLife, 980.0f);

    ResetVitals();
    Target->SetMissionInactive(true);
    ApplyRadial(AboveBoundary);
    TestEqual(TEXT("Radial entity scan excludes common-inactive bodies"), Target->CurrentLife, 1000.0f);
    TestTrue(TEXT("Explicit common damage remains legal while inactive"),
        Target->ApplyDecodedWeaponDamage(20.0f, TEXT("explosive"), Emitter, Error));
    TestEqual(TEXT("Inactivity is not invulnerability"), Target->CurrentLife, 980.0f);
    Target->SetMissionInactive(false);
    ResetVitals();
    ApplyRadial(AboveBoundary);
    TestEqual(TEXT("Reactivated body rejoins radial damage candidates"), Target->CurrentLife, 980.0f);

    // Direct contact is a separate RF dispatcher. Exercise it with a real
    // capsule trace; the small splash radius must not suppress that hit.
    FCollisionQueryParams DirectQuery(SCENE_QUERY_STAT(RedFactionRadialEntryDirectControl), true, Emitter);
    FHitResult DirectHit;
    if (!TestTrue(TEXT("The direct-contact control resolves a real target hit"),
        World->LineTraceSingleByChannel(DirectHit, Origin - FVector(200, 0, 0),
            Origin + FVector(200, 0, 0), ECC_Visibility, DirectQuery) && DirectHit.GetActor() == Target)) { return false; }
    Emitter->BaseDamage = 20.0f;
    Emitter->DamageTypeName = TEXT("explosive");
    Emitter->LaunchDirection = FVector::ForwardVector;
    for (const float Radius : {0.0f, 5.0f, Boundary})
    {
        ResetVitals();
        Emitter->DamageRadius = Radius;
        Emitter->ApplyDirectImpactDamage(DirectHit);
        TestTrue(FString::Printf(TEXT("Direct contact still damages the real body at splash radius %.1f cm"), Radius),
            Target->CurrentLife < 1000.0f && Target->CurrentLife > 0.0f);
    }

    Target->SetActorLocation(Origin + FVector(200, 0, 0));
    auto* Wall = World->SpawnActor<AActor>(Spawn);
    if (!TestNotNull(TEXT("The physical radial-occlusion control spawns"), Wall)) { return false; }
    auto* WallBox = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(WallBox);
    WallBox->SetBoxExtent(FVector(10, 100, 100));
    WallBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    WallBox->SetCollisionObjectType(ECC_WorldStatic);
    WallBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    WallBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    WallBox->RegisterComponent();
    Wall->SetActorLocation(Origin + FVector(100, 0, 0));
    FCollisionQueryParams OcclusionQuery(SCENE_QUERY_STAT(RedFactionRadialEntryOcclusion), true, Emitter);
    OcclusionQuery.AddIgnoredActor(Target);
    FHitResult OcclusionHit;
    TestTrue(TEXT("The ordinary-radius control is genuinely occluded by the wall"),
        World->LineTraceSingleByChannel(OcclusionHit, Origin, Target->GetActorLocation(),
            ECC_Visibility, OcclusionQuery) && OcclusionHit.GetActor() == Wall);
    ResetVitals();
    ApplyRadial(500.0f);
    TestEqual(TEXT("Ordinary large-radius damage preserves the physical occlusion gate"), Target->CurrentLife, 1000.0f);
    WallBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ResetVitals();
    ApplyRadial(500.0f);
    TestTrue(TEXT("Unobstructed ordinary splash preserves linear falloff and actual pool mutation"),
        FMath::IsNearlyEqual(Target->CurrentLife, 988.0f, 0.0001f));
    AddInfo(FString::Printf(TEXT("Radial entry: below=%.9f equal=%.9f above=%.9f cm; origin_damage=20; ordinary_200cm_of_500cm_damage=%.3f; direct_contact_preserved=1"),
        BelowBoundary, Boundary, AboveBoundary, 1000.0f - Target->CurrentLife));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileExplosionChainReactionTest,
    "UnrealRed.Weapon.ProjectileExplosionChainReaction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileExplosionChainReactionTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("RF initializes projectile life to ten"),
        RetailProjectileInitialLife,
        10.0f);
    TestEqual(TEXT("A full-strength Rocket blast destroys a retail projectile"),
        ResolveRetailProjectileLifeAfterExplosion(
            RetailProjectileInitialLife,
            400.0f,
            0.0f,
            500.0f),
        -390.0f);
    TestTrue(TEXT("A weak edge blast can leave a Remote Charge alive"),
        FMath::IsNearlyEqual(
            ResolveRetailProjectileLifeAfterExplosion(
                RetailProjectileInitialLife,
                400.0f,
                495.0f,
                500.0f),
            6.0f,
            0.001f));
    TestTrue(TEXT("Ten points of radial damage reach the detonation threshold"),
        FMath::IsNearlyZero(
            ResolveRetailProjectileLifeAfterExplosion(
                RetailProjectileInitialLife,
                400.0f,
                487.5f,
                500.0f),
            0.001f));
    TestTrue(TEXT("Zero projectile life schedules an explosion on update"),
        ShouldExplodeRetailProjectile(5.0f, 0.0f));
    TestFalse(TEXT("A live timeless Remote Charge remains armed"),
        ShouldExplodeRetailProjectile(5.0f, RetailProjectileInitialLife));
    return TestEqual(TEXT("A zero-radius explosion cannot damage a projectile"),
        ResolveRetailProjectileLifeAfterExplosion(
            RetailProjectileInitialLife,
            400.0f,
            0.0f,
            0.0f),
        RetailProjectileInitialLife);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileHomingTest,
    "UnrealRed.Weapon.ProjectileHoming",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileHomingTest::RunTest(const FString& Parameters)
{
    const FVector CurrentVelocity(100.0f, 0.0f, 0.0f);
    const FVector SteeredVelocity = ApplyRetailProjectileHomingVelocity(
        CurrentVelocity,
        FVector::YAxisVector,
        5.0f,
        RetailProjectileReferenceFrameSeconds);

    TestTrue(
        TEXT("Retail homing preserves projectile speed"),
        FMath::IsNearlyEqual(SteeredVelocity.Size(), CurrentVelocity.Size(), 0.001f));
    TestTrue(TEXT("Retail homing bends toward the target"), SteeredVelocity.Y > 0.0f);
    TestTrue(TEXT("Retail homing retains forward momentum"), SteeredVelocity.X > SteeredVelocity.Y);
    TestFalse(
        TEXT("A locked rocket does not steer before its wakeup delay"),
        ShouldApplyRetailProjectileHoming(true, 0.3332f, 0.33333f));
    TestTrue(
        TEXT("A locked rocket steers at its wakeup delay"),
        ShouldApplyRetailProjectileHoming(true, 0.33333f, 0.33333f));
    return TestFalse(
        TEXT("An ordinary projectile never enters the homing path"),
        ShouldApplyRetailProjectileHoming(false, 10.0f, 0.0f));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGenericProjectileHomingTest,
    "UnrealRed.Weapon.GenericHoming",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGenericProjectileHomingTest::RunTest(const FString& Parameters)
{
    float Distance = 0.0f;
    TestTrue(
        TEXT("A sufficiently large target centered inside the authored cone is eligible"),
        IsRetailAutonomousHomingCandidateGeometry(
            FVector::ZeroVector,
            FVector::ForwardVector,
            FVector(1000.0f, 0.0f, 0.0f),
            RetailMinimumHomingTargetRadiusCentimeters,
            3000.0f,
            110.0f,
            Distance));
    TestEqual(TEXT("The candidate distance is retained for nearest-target ranking"), Distance, 1000.0f);
    TestFalse(
        TEXT("The authored scan range is a strict upper bound"),
        IsRetailAutonomousHomingCandidateGeometry(
            FVector::ZeroVector,
            FVector::ForwardVector,
            FVector(3000.0f, 0.0f, 0.0f),
            RetailMinimumHomingTargetRadiusCentimeters,
            3000.0f,
            110.0f,
            Distance));
    TestFalse(
        TEXT("Targets below the retail half-meter radius threshold are rejected"),
        IsRetailAutonomousHomingCandidateGeometry(
            FVector::ZeroVector,
            FVector::ForwardVector,
            FVector(1000.0f, 0.0f, 0.0f),
            RetailMinimumHomingTargetRadiusCentimeters - 0.1f,
            3000.0f,
            110.0f,
            Distance));
    TestFalse(
        TEXT("View Cone is halved before the angular comparison"),
        IsRetailAutonomousHomingCandidateGeometry(
            FVector::ZeroVector,
            FVector::ForwardVector,
            FRotator(0.0f, 56.0f, 0.0f).Vector() * 1000.0f,
            RetailMinimumHomingTargetRadiusCentimeters,
            3000.0f,
            110.0f,
            Distance));
    TestTrue(
        TEXT("An explosive seeker terminates after a close overshoot"),
        ShouldTerminateRetailHomingClosePass(300.0f, 0.899f, TEXT("explosive")));
    TestFalse(
        TEXT("A projectile still facing its target does not terminate"),
        ShouldTerminateRetailHomingClosePass(300.0f, 0.9f, TEXT("explosive")));
    TestFalse(
        TEXT("A close energy seeker remains alive after overshooting"),
        ShouldTerminateRetailHomingClosePass(300.0f, 0.0f, TEXT("energy")));
    return TestFalse(
        TEXT("An overshoot beyond three retail meters does not terminate"),
        ShouldTerminateRetailHomingClosePass(300.1f, 0.0f, TEXT("explosive")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalProjectileGlowFlickerTest,
    "UnrealRed.Weapon.OriginalProjectileGlowFlicker",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalProjectileGlowFlickerTest::RunTest(
    const FString& Parameters)
{
    const FRfProjectileGlowFlickerSample DisabledSample =
        AdvanceRfProjectileGlowFlicker(3.5f, 0.25f, false, false);
    TestTrue(
        TEXT("A projectile without flickers retains its authored radius and phase"),
        FMath::IsNearlyEqual(DisabledSample.Phase, 3.5f) &&
            FMath::IsNearlyEqual(DisabledSample.RadiusScale, 1.0f) &&
            DisabledSample.SampleIndex == INDEX_NONE);

    const FRfProjectileGlowFlickerSample NormalStart =
        AdvanceRfProjectileGlowFlicker(0.0f, 0.0f, true, false);
    TestTrue(
        TEXT("RF's non-thruster flicker starts at table 0x00661638 sample zero"),
        NormalStart.SampleIndex == 0 &&
            FMath::IsNearlyEqual(
                NormalStart.RadiusScale,
                0.7682250142097473f));

    const FRfProjectileGlowFlickerSample ThrusterStart =
        AdvanceRfProjectileGlowFlicker(0.0f, 0.0f, true, true);
    TestTrue(
        TEXT("thruster selects table 0x006615FC without changing the phase index"),
        ThrusterStart.SampleIndex == 0 &&
            FMath::IsNearlyEqual(
                ThrusterStart.RadiusScale,
                0.46822500228881836f));

    const FRfProjectileGlowFlickerSample PeakSample =
        AdvanceRfProjectileGlowFlicker(8.75f, 1.0f / 60.0f, true, true);
    TestTrue(
        TEXT("The phase advances at exactly 15 samples per second and truncates"),
        FMath::IsNearlyEqual(PeakSample.Phase, 9.0f) &&
            PeakSample.SampleIndex == 9 &&
            FMath::IsNearlyEqual(PeakSample.RadiusScale, 1.0f));

    const FRfProjectileGlowFlickerSample NormalTail =
        AdvanceRfProjectileGlowFlicker(14.0f, 0.0f, true, false);
    const FRfProjectileGlowFlickerSample ThrusterTail =
        AdvanceRfProjectileGlowFlicker(14.0f, 0.0f, true, true);
    TestTrue(
        TEXT("RF's sample 14 retains 80 percent normally and reaches zero for thruster"),
        FMath::IsNearlyEqual(NormalTail.RadiusScale, 0.800000011920929f) &&
            FMath::IsNearlyZero(ThrusterTail.RadiusScale));

    const FRfProjectileGlowFlickerSample WrappedSample =
        AdvanceRfProjectileGlowFlicker(14.9f, 0.02f, true, true);
    TestTrue(
        TEXT("Crossing phase 15 discards overshoot and restarts at sample zero"),
        FMath::IsNearlyZero(WrappedSample.Phase) &&
            WrappedSample.SampleIndex == 0 &&
            FMath::IsNearlyEqual(
                WrappedSample.RadiusScale,
                0.46822500228881836f));

    TestTrue(
        TEXT("Original radius evaluation permits the decoded zero-range sample without losing identity"),
        FMath::IsNearlyZero(ResolveRfOriginalProjectileGlowOuterRadius(
            300.0f,
            14.0f,
            true,
            true)));
    TestTrue(
        TEXT("The Unreal pipeline keeps its authored radius while Original consumes the RF pulse"),
        FMath::IsNearlyEqual(
            ResolveProjectileGlowPresentationOuterRadius(
                300.0f,
                14.0f,
                true,
                true,
                false),
            300.0f));
    return TestTrue(
        TEXT("A non-flickering Original projectile retains its authored radius"),
        FMath::IsNearlyEqual(
            ResolveRfOriginalProjectileGlowOuterRadius(
                300.0f,
                7.0f,
                false,
                true),
            300.0f));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectilePresentationSnapshotTest,
    "UnrealRed.Weapon.ProjectilePresentationSnapshot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectilePresentationSnapshotTest::RunTest(const FString& Parameters)
{
    FRedFactionWeaponRuntimeProfile Profile;
    Profile.WeaponName = TEXT("Snapshot Weapon");
    Profile.ProjectileMeshFileName = TEXT("projectile.vfx");
    Profile.TrailEmitterName = TEXT("smoke trail");
    Profile.FlySoundFileName = TEXT("projectile loop.wav");
    Profile.FlySoundMinimumDistance = 3.5f;
    Profile.FlySoundVolume = 0.625f;
    Profile.bProjectileGlow = true;
    Profile.ProjectileGlowInnerRadius = 25.0f;
    Profile.ProjectileGlowOuterRadius = 175.0f;
    Profile.ProjectileGlowBrightness = 0.75f;
    Profile.ProjectileGlowColor = FLinearColor(0.2f, 0.4f, 0.8f, 1.0f);
    Profile.bProjectileGlowFlickers = true;
    Profile.bProjectileGlowUsesThrusterCurve = true;
    Profile.ImpactSoundSetNamesByMaterial.Add(TEXT("metal"), TEXT("metal hit"));
    Profile.ImpactSoundSetNamesByMaterial.Add(TEXT("default"), TEXT("default hit"));
    Profile.ImpactVclipNames = {TEXT("rocket explosion")};
    Profile.ImpactVclipRadii = {225.0f};
    Profile.ScorchBitmapName = TEXT("scorch.tga");
    Profile.ScorchSize = FVector(80.0f, 60.0f, 0.0f);
    Profile.ProjectileCollisionRadius = 12.5f;

    const FRedFactionProjectilePresentationSnapshot Snapshot =
        BuildProjectilePresentationSnapshot(Profile, nullptr);
    TestTrue(TEXT("A captured projectile presentation is marked configured"), Snapshot.bConfigured);
    TestEqual(
        TEXT("A snapshot without a level has no gameplay generation"),
        Snapshot.LevelGeneration,
        static_cast<int64>(0));
    TestTrue(
        TEXT("A projectile remains bound only to its admitted ready generation"),
        IsProjectileLevelGenerationCurrent(true, true, 4, 4));
    TestFalse(
        TEXT("A projectile cannot cross a same-actor level reimport"),
        IsProjectileLevelGenerationCurrent(true, true, 4, 5));
    TestFalse(
        TEXT("An older resident descriptor waits for a newer projectile generation"),
        IsProjectileLevelGenerationStale(5, 4));
    TestTrue(
        TEXT("A projectile from an older generation is stale after reimport"),
        IsProjectileLevelGenerationStale(4, 5));
    TestEqual(TEXT("Weapon identity is retained for diagnostics"), Snapshot.WeaponName, Profile.WeaponName);
    TestEqual(TEXT("Projectile mesh identity is retained"), Snapshot.ProjectileMeshFileName, Profile.ProjectileMeshFileName);
    TestEqual(TEXT("Trail emitter identity is retained"), Snapshot.TrailEmitterName, Profile.TrailEmitterName);
    TestEqual(TEXT("Flight sound identity is retained"), Snapshot.FlySoundFileName, Profile.FlySoundFileName);
    TestEqual(TEXT("Flight sound attenuation is retained"), Snapshot.FlySoundMinimumDistance, Profile.FlySoundMinimumDistance);
    TestEqual(TEXT("Flight sound volume is retained"), Snapshot.FlySoundVolume, Profile.FlySoundVolume);
    TestEqual(TEXT("Glow enablement is retained"), Snapshot.bGlow, Profile.bProjectileGlow);
    TestEqual(TEXT("Glow inner radius is retained"), Snapshot.GlowInnerRadius, Profile.ProjectileGlowInnerRadius);
    TestEqual(TEXT("Glow outer radius is retained"), Snapshot.GlowOuterRadius, Profile.ProjectileGlowOuterRadius);
    TestEqual(TEXT("Glow brightness is retained"), Snapshot.GlowBrightness, Profile.ProjectileGlowBrightness);
    TestTrue(TEXT("Glow color is retained"), Snapshot.GlowColor.Equals(Profile.ProjectileGlowColor));
    TestTrue(TEXT("Glow flicker flag is retained"), Snapshot.bGlowFlickers);
    TestTrue(TEXT("Glow thruster-curve selector is retained"), Snapshot.bGlowUsesThrusterCurve);
    TestEqual(TEXT("Impact material keys are retained"), Snapshot.ImpactSoundMaterialNames.Num(), 2);
    TestEqual(TEXT("Impact sound sets stay paired with sorted material keys"), Snapshot.ImpactSoundSetNames[0], TEXT("default hit"));
    TestEqual(TEXT("Impact vclips are retained"), Snapshot.ImpactVclipNames[0], TEXT("rocket explosion"));
    TestEqual(TEXT("Impact vclip radii are retained"), Snapshot.ImpactVclipRadii[0], 225.0f);
    TestEqual(TEXT("Scorch bitmap identity is retained"), Snapshot.ScorchBitmapName, Profile.ScorchBitmapName);
    TestTrue(TEXT("Scorch dimensions are retained"), Snapshot.ScorchSize.Equals(Profile.ScorchSize));
    return TestEqual(
        TEXT("Projectile radius is retained for liquid-impact routing"),
        Snapshot.ProjectileCollisionRadius,
        Profile.ProjectileCollisionRadius);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectileImpactPresentationSnapshotTest,
    "UnrealRed.Weapon.ProjectileImpactPresentationSnapshot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectileImpactPresentationSnapshotTest::RunTest(const FString& Parameters)
{
    FRedFactionProjectileImpactPresentationSnapshot PreviousSnapshot;
    PreviousSnapshot.Sequence = 7u;
    const FRedFactionProjectileImpactPresentationSnapshot Snapshot =
        BuildProjectileImpactPresentationSnapshot(
            PreviousSnapshot,
            FVector(100.0f, 200.0f, 300.0f),
            FVector::ZeroVector,
            FVector::ZeroVector,
            TEXT("wtr_pool.tga"),
            true,
            true,
            true,
            true,
            true,
            100.0f,
            true);

    TestTrue(TEXT("A server-authored impact is marked triggered"), Snapshot.bTriggered);
    TestEqual(TEXT("Impact publication advances its durable sequence"), Snapshot.Sequence, 8u);
    TestTrue(TEXT("A contact plus explosion snapshot is terminal"), Snapshot.bTerminal);
    TestTrue(TEXT("World material contact presentation is retained"), Snapshot.bPresentContact);
    TestTrue(TEXT("Liquid contact presentation is retained"), Snapshot.bPresentLiquidContact);
    TestTrue(TEXT("Explosion presentation is retained"), Snapshot.bPresentExplosion);
    TestTrue(
        TEXT("A physics-contact terminal event retains its projected glow for the contact frame"),
        Snapshot.bPreserveOriginalWorldGlowThroughContactFrame);
    TestEqual(TEXT("Contact identity follows the originating event"), Snapshot.ContactSequence, 8u);
    TestTrue(TEXT("A zero surface normal receives a stable fallback"), Snapshot.SurfaceNormal.Equals(FVector::UpVector));
    TestTrue(TEXT("A zero launch direction receives a stable fallback"), Snapshot.ForwardDirection.Equals(FVector::ForwardVector));
    TestTrue(
        TEXT("A configured client presents a new impact sequence"),
        ShouldPresentProjectileImpactSnapshot(Snapshot, 7u, true));
    TestFalse(
        TEXT("RepNotify replay cannot double-present an impact sequence"),
        ShouldPresentProjectileImpactSnapshot(Snapshot, 8u, true));
    TestFalse(
        TEXT("Impact presentation waits for its replicated decoded template"),
        ShouldPresentProjectileImpactSnapshot(Snapshot, 7u, false));
    TestTrue(
        TEXT("An unplayed contact subevent is selected"),
        ShouldPresentProjectileImpactContact(Snapshot, 0u, 500.0f));
    TestFalse(
        TEXT("A merged contact subevent cannot double-play"),
        ShouldPresentProjectileImpactContact(Snapshot, 8u, 500.0f));
    TestTrue(
        TEXT("Remote audio waits while the replicated owner is unresolved"),
        ShouldWaitForProjectilePresentationAudioOwner(true, false, false));
    TestFalse(
        TEXT("Remote audio proceeds once the character owner resolves"),
        ShouldWaitForProjectilePresentationAudioOwner(true, true, false));
    TestFalse(
        TEXT("A dedicated server never waits for presentation audio"),
        ShouldWaitForProjectilePresentationAudioOwner(true, false, true));
    TestFalse(
        TEXT("Owner-independent visual-only presentation never waits"),
        ShouldWaitForProjectilePresentationAudioOwner(false, false, false));

    const FRedFactionProjectileImpactPresentationSnapshot MergedTerminalSnapshot =
        BuildProjectileImpactPresentationSnapshot(
            Snapshot,
            FVector(110.0f, 210.0f, 310.0f),
            FVector::YAxisVector,
            FVector::ForwardVector,
            TEXT("wtr_pool.tga"),
            true,
            true,
            false,
            false,
            true,
            100.5f);
    TestTrue(TEXT("A terminal update retains a pending contact"), MergedTerminalSnapshot.bPresentContact);
    TestEqual(TEXT("Merged contact identity remains stable"), MergedTerminalSnapshot.ContactSequence, Snapshot.ContactSequence);
    TestTrue(TEXT("Merged contact location is retained"), MergedTerminalSnapshot.ContactLocation.Equals(Snapshot.ContactLocation));
    TestEqual(TEXT("Merged contact material is retained"), MergedTerminalSnapshot.ContactSurfaceTextureName, Snapshot.ContactSurfaceTextureName);
    TestTrue(TEXT("Merged liquid-contact routing is retained"), MergedTerminalSnapshot.bContactLiquidWorldImpact);
    TestTrue(TEXT("Terminal explosion location remains independent"), MergedTerminalSnapshot.ImpactLocation.Equals(FVector(110.0f, 210.0f, 310.0f)));

    FRedFactionProjectileImpactPresentationSnapshot MaximumSequenceSnapshot;
    MaximumSequenceSnapshot.Sequence = MAX_uint32;
    const FRedFactionProjectileImpactPresentationSnapshot WrappedSnapshot =
        BuildProjectileImpactPresentationSnapshot(
            MaximumSequenceSnapshot,
            FVector::ZeroVector,
            FVector::UpVector,
            FVector::ForwardVector,
            FString(),
            false,
            false,
            false,
            false,
            true,
            200.0f);
    TestFalse(
        TEXT("A non-contact lifetime or health terminal event releases projected glow immediately"),
        WrappedSnapshot.bPreserveOriginalWorldGlowThroughContactFrame);
    return TestEqual(
        TEXT("Impact sequence wrap skips the reserved untriggered value"),
        WrappedSnapshot.Sequence,
        1u);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionProjectilePresentationLifecycleEdgesTest,
    "UnrealRed.Weapon.ProjectilePresentationLifecycleEdges",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionProjectilePresentationLifecycleEdgesTest::RunTest(
    const FString& Parameters)
{
    FRedFactionProjectilePresentationSnapshot Presentation;
    Presentation.bConfigured = true;
    Presentation.ImpactSoundSetNames = {TEXT("default hit")};
    Presentation.ImpactVclipNames = {TEXT("rocket explosion")};

    FRedFactionProjectileImpactPresentationSnapshot EmptySnapshot;
    EmptySnapshot.Sequence = 40u;
    const FRedFactionProjectileImpactPresentationSnapshot TerminalSnapshot =
        BuildProjectileImpactPresentationSnapshot(
            EmptySnapshot,
            FVector(100.0f, 200.0f, 300.0f),
            FVector::UpVector,
            FVector::ForwardVector,
            TEXT("rock.tga"),
            true,
            false,
            true,
            false,
            true,
            10.0f);

    const FProjectileImpactPresentationActions MissingHostActions =
        ResolveProjectileImpactPresentationActions(
            TerminalSnapshot,
            Presentation,
            40u,
            0u,
            40u,
            0u,
            10.0f,
            false,
            false);
    TestTrue(
        TEXT("A missing audio host does not block impact VFX or decals"),
        MissingHostActions.bPresentImpactVisuals);
    TestTrue(
        TEXT("A missing audio host does not block contact VFX"),
        MissingHostActions.bPresentContactVisuals);
    TestFalse(
        TEXT("Foley is not attempted without a usable character host"),
        MissingHostActions.bPresentImpactFoley ||
            MissingHostActions.bPresentContactFoley);
    TestTrue(
        TEXT("Missing-host Foley remains pending independently"),
        MissingHostActions.bFoleyDeferred);

    const FProjectileImpactPresentationActions RetryActions =
        ResolveProjectileImpactPresentationActions(
            TerminalSnapshot,
            Presentation,
            TerminalSnapshot.Sequence,
            TerminalSnapshot.ContactSequence,
            40u,
            0u,
            10.25f,
            true,
            false);
    TestFalse(
        TEXT("Foley retry cannot replay already committed VFX"),
        RetryActions.bPresentImpactVisuals ||
            RetryActions.bPresentContactVisuals);
    TestTrue(
        TEXT("Foley retries once a mapped character becomes usable"),
        RetryActions.bPresentImpactFoley &&
            RetryActions.bPresentContactFoley);
    TestTrue(
        TEXT("Flight or impact audio retries when a character appears"),
        ShouldRetryProjectilePresentationAudio(true, true, true, false));
    TestFalse(
        TEXT("Presentation audio polling waits while no character is mapped"),
        ShouldRetryProjectilePresentationAudio(true, true, false, false));

    const FRedFactionProjectileImpactPresentationSnapshot StickyContactSnapshot =
        BuildProjectileImpactPresentationSnapshot(
            FRedFactionProjectileImpactPresentationSnapshot(),
            FVector::ZeroVector,
            FVector::UpVector,
            FVector::ForwardVector,
            TEXT("metal.tga"),
            true,
            false,
            true,
            false,
            false,
            20.0f);
    TestTrue(
        TEXT("A current nonterminal sticky contact can be presented"),
        ShouldPresentProjectileImpactContact(
            StickyContactSnapshot,
            0u,
            20.5f));
    TestFalse(
        TEXT("Late relevance cannot replay an expired sticky contact"),
        ShouldPresentProjectileImpactContact(
            StickyContactSnapshot,
            0u,
            21.01f));

    const FRedFactionProjectileImpactPresentationSnapshot CurrentTerminalMerge =
        BuildProjectileImpactPresentationSnapshot(
            StickyContactSnapshot,
            FVector(50.0f, 0.0f, 0.0f),
            FVector::UpVector,
            FVector::ForwardVector,
            TEXT("metal.tga"),
            true,
            false,
            false,
            false,
            true,
            20.5f);
    TestTrue(
        TEXT("Terminal coalescing retains a current sticky contact"),
        CurrentTerminalMerge.bPresentContact);

    const FRedFactionProjectileImpactPresentationSnapshot ExpiredTerminalMerge =
        BuildProjectileImpactPresentationSnapshot(
            StickyContactSnapshot,
            FVector(50.0f, 0.0f, 0.0f),
            FVector::UpVector,
            FVector::ForwardVector,
            TEXT("metal.tga"),
            true,
            false,
            false,
            false,
            true,
            21.01f);
    return TestFalse(
        TEXT("Terminal detonation does not resurrect an old sticky contact"),
        ExpiredTerminalMerge.bPresentContact);
}
#endif

ARedFactionWeaponProjectileActor::ARedFactionWeaponProjectileActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(100.0f);
    SetMinNetUpdateFrequency(30.0f);

    CollisionSphereComponent = CreateDefaultSubobject<USphereComponent>(TEXT("ProjectileCollision"));
    SetRootComponent(CollisionSphereComponent);
    CollisionSphereComponent->InitSphereRadius(1.0f);
    CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    CollisionSphereComponent->SetCollisionObjectType(ECC_WorldDynamic);
    CollisionSphereComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
    CollisionSphereComponent->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
    CollisionSphereComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
    CollisionSphereComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    CollisionSphereComponent->SetGenerateOverlapEvents(false);

    ProjectileMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ProjectileMesh"));
    ProjectileMeshComponent->SetupAttachment(CollisionSphereComponent);
    ProjectileMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ProjectileMeshComponent->SetGenerateOverlapEvents(false);
    ProjectileMeshComponent->SetMobility(EComponentMobility::Movable);
    ProjectileMeshComponent->SetCastShadow(true);

    ProjectileFlightAudioComponent = CreateDefaultSubobject<UAudioComponent>(TEXT("ProjectileFlightAudio"));
    ProjectileFlightAudioComponent->SetupAttachment(CollisionSphereComponent);
    ProjectileFlightAudioComponent->bAutoActivate = false;
    ProjectileFlightAudioComponent->bAllowSpatialization = true;

    ProjectileGlowComponent = CreateDefaultSubobject<UPointLightComponent>(TEXT("ProjectileGlow"));
    ProjectileGlowComponent->SetupAttachment(CollisionSphereComponent);
    ProjectileGlowComponent->SetMobility(EComponentMobility::Movable);
    ProjectileGlowComponent->SetCastShadows(false);
    ProjectileGlowComponent->SetUseInverseSquaredFalloff(false);
    ProjectileGlowComponent->SetLightFalloffExponent(2.0f);
    ProjectileGlowComponent->SetVolumetricScatteringIntensity(0.25f);
    ProjectileGlowComponent->SetIntensity(0.0f);
    ProjectileGlowComponent->SetVisibility(false);

    ProjectileMovementComponent = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("ProjectileMovement"));
    ProjectileMovementComponent->SetUpdatedComponent(CollisionSphereComponent);
    ProjectileMovementComponent->InitialSpeed = 0.0f;
    ProjectileMovementComponent->MaxSpeed = 0.0f;
    ProjectileMovementComponent->ProjectileGravityScale = 0.0f;
    ProjectileMovementComponent->bShouldBounce = false;
    ProjectileMovementComponent->bRotationFollowsVelocity = false;
    ProjectileMovementComponent->bAutoActivate = false;
    // Actor Tick owns pause, source-generation, homing and lifetime admission
    // before movement. UE otherwise adds the opposite owner prerequisite.
    ProjectileMovementComponent->bTickBeforeOwner = false;
    ProjectileMovementComponent->OnProjectileStop.AddDynamic(
        this,
        &ARedFactionWeaponProjectileActor::HandleProjectileStop);
    ProjectileMovementComponent->AddTickPrerequisiteActor(this);
    ProjectileMovementComponent->Deactivate();
}

void ARedFactionWeaponProjectileActor::BeginPlay()
{
    Super::BeginPlay();
    BindParticleEmitterParentMovement();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionWeaponProjectileActor::HandleGraphicsPipelineChanged);
        }
    }

    if (PresentationSnapshot.bConfigured)
    {
        ApplyPresentationSnapshot();
    }
    else
    {
        RefreshGraphicsPipelineVisual();
    }

    if (!HasAuthority() && CollisionSphereComponent)
    {
        CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    if (!HasAuthority() && ProjectileMovementComponent)
    {
        ProjectileMovementComponent->StopMovementImmediately();
        ProjectileMovementComponent->Deactivate();
        ProjectileMovementComponent->SetComponentTickEnabled(false);
    }

    if (ImpactPresentationSnapshot.bTriggered)
    {
        ApplyImpactPresentationSnapshot();
    }
}

void ARedFactionWeaponProjectileActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
    if (CollisionSphereComponent && ParticleEmitterParentTransformUpdatedHandle.IsValid())
    {
        CollisionSphereComponent->TransformUpdated.Remove(
            ParticleEmitterParentTransformUpdatedHandle);
    }
    ParticleEmitterParentTransformUpdatedHandle.Reset();
    ResetParticleEmitterParentRoom();
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    if (ARedFactionWeaponParticleFxActor* TrailFx = TrailParticleFxActor.Get())
    {
        TrailFx->StopEmitting();
    }
    TrailParticleFxActor.Reset();
    StopProjectileFlightSound();
    ClearOriginalProjectedWorldLightRegistration();
    Super::EndPlay(EndPlayReason);
}

void ARedFactionWeaponProjectileActor::OnRep_Owner()
{
    Super::OnRep_Owner();

    if (!HasActorBegunPlay())
    {
        return;
    }
    if (bFlightAudioPendingOwnerResolution &&
        !ImpactPresentationSnapshot.bTerminal)
    {
        RefreshProjectileFlightSound();
    }
    if (ImpactPresentationSnapshot.bTriggered)
    {
        ApplyImpactPresentationSnapshot();
    }
}

void ARedFactionWeaponProjectileActor::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(
        ARedFactionWeaponProjectileActor,
        PresentationSnapshot);
    DOREPLIFETIME(
        ARedFactionWeaponProjectileActor,
        ImpactPresentationSnapshot);
}

bool ARedFactionWeaponProjectileActor::ConfigureProjectile(
    const FRedFactionWeaponRuntimeProfile& WeaponProfile,
    ARedFactionImportedLevelActor* InLevelActor,
    const FVector& InLaunchDirection,
    AActor* InHomingTarget,
    FString& OutError)
{
    if (!HasAuthority())
    {
        OutError = TEXT("Network projectile configuration is server-authoritative.");
        return false;
    }

    if (!IsValid(InLevelActor) ||
        !InLevelActor->IsImportedLevelReadyForNetworkGameplay() ||
        InLevelActor->GetImportedLevelGeneration() <= 0 ||
        !CollisionSphereComponent ||
        !ProjectileMovementComponent ||
        WeaponProfile.ProjectileCollisionRadius <= 0.0f ||
        WeaponProfile.ProjectileSpeed <= 0.0f ||
        WeaponProfile.ProjectileLifetimeSeconds <= 0.0f ||
        InLaunchDirection.IsNearlyZero())
    {
        OutError = TEXT("Invalid Red Faction projectile configuration.");
        return false;
    }

    BindParticleEmitterParentMovement();
    ResetParticleEmitterParentRoom();
    ClearOriginalProjectedWorldLightRegistration();
    LevelActor = InLevelActor;
    SourceBodyIdentity = GetInstigator();
    if (APawn* SourcePawn = Cast<APawn>(GetOwner())) { SourceBodyIdentity = SourcePawn; }
    BoundLevelGeneration = InLevelActor->GetImportedLevelGeneration();
    ImpactPresentationSnapshot = FRedFactionProjectileImpactPresentationSnapshot();
    LastPresentedImpactSequence = 0u;
    LastPresentedContactSequence = 0u;
    LastPresentedImpactFoleySequence = 0u;
    LastPresentedContactFoleySequence = 0u;
    NextPresentationAudioRetryTimeSeconds = 0.0;
    bContactPresentationPublished = false;
    bFlightAudioPendingOwnerResolution = false;
    bImpactFoleyPendingCharacterResolution = false;
    bPendingOriginalContactGlowComponentRelease = false;
    OriginalContactGlowPreserveFrame = 0;
    OriginalProjectileGlowFlickerPhase = 0.0f;
    bExploded = false;
    RemainingLifetimeSeconds = WeaponProfile.ProjectileLifetimeSeconds;
    DamageRadius = WeaponProfile.Radius;
    GeomodMode = WeaponProfile.GeomodMode;
    GeomodRadius = WeaponProfile.GeomodRadius;
    GeomodTunnelStepDistance = WeaponProfile.StepDistance;
    GeomodTunnelMaxSteps = WeaponProfile.MaxSteps;
    BaseDamage = WeaponProfile.Damage;
    // projectile_spawn (0x0050EF22) initializes common-object life +0x34
    // from RF.exe constant 0x00631060, whose value is exactly 10.0f.
    CurrentLife = RetailProjectileInitialLife;
    AIDamageScale = WeaponProfile.AIDamageScale;
    ImpulseStrength = WeaponProfile.ImpulseStrength;
    ImpactSurfaceTextureName.Reset();
    GeomodImpactSurfaceTextureName.Reset();
    GeomodImpactSourceRoomId = INDEX_NONE;
    GeomodImpactSourceRoomIndex = INDEX_NONE;
    ImpactSurfaceNormal = FVector::UpVector;
    bHasWorldImpact = false;
    bLiquidWorldImpact = false;
    bGlassWorldImpact = false;
    bGeomodImpactOriginalWorldSurface = false;
    bHasAuthoritativeGeomodImpactIdentity = false;
    HomingTarget = InHomingTarget;
    HomingElapsedSeconds = 0.0f;
    HomingTurnTime = WeaponProfile.ProjectileHomingTurnTime;
    HomingViewConeDegrees = WeaponProfile.ProjectileHomingViewConeDegrees;
    HomingScanRange = WeaponProfile.ProjectileHomingScanRange;
    HomingWakeupTimeSeconds = FMath::Max(WeaponProfile.ProjectileHomingWakeupTimeSeconds, 0.0f);
    NextHomingScanTimeSeconds = HomingWakeupTimeSeconds;
    DamageTypeName = WeaponProfile.DamageTypeName;
    bExplodesOnImpact = WeaponProfile.bProjectileExplodesOnImpact;
    bRemoteCharge = WeaponProfile.bRemoteCharge;
    bSticksOnImpact = WeaponProfile.bProjectileSticks;
    bHoming = WeaponProfile.bProjectileHoming && HomingTurnTime > KINDA_SMALL_NUMBER;
    bHasAssignedHomingTarget = IsValid(InHomingTarget);
    bAutonomousHoming =
        bHoming &&
        !bHasAssignedHomingTarget &&
        HomingViewConeDegrees > KINDA_SMALL_NUMBER &&
        HomingScanRange > KINDA_SMALL_NUMBER;
    bHomingRequiresUnderwaterTargets =
        WeaponProfile.bProjectileHomingRequiresUnderwaterTargets;
    bMultiMeshCollide = WeaponProfile.bMultiMeshCollide;
    LaunchDirection = InLaunchDirection.GetSafeNormal();

    CollisionSphereComponent->SetSphereRadius(WeaponProfile.ProjectileCollisionRadius, true);
    CollisionSphereComponent->SetCollisionResponseToChannel(
        ECC_WorldStatic,
        WeaponProfile.bProjectileCollidesWithWorld ? ECR_Block : ECR_Ignore);
    if (AActor* ProjectileOwner = GetOwner())
    {
        CollisionSphereComponent->IgnoreActorWhenMoving(ProjectileOwner, true);
    }

    ProjectileMovementComponent->InitialSpeed = WeaponProfile.ProjectileSpeed;
    ProjectileMovementComponent->MaxSpeed = 0.0f;
    ProjectileMovementComponent->ProjectileGravityScale = WeaponProfile.bProjectileUsesGravity ? 1.0f : 0.0f;
    ProjectileMovementComponent->bShouldBounce = WeaponProfile.bProjectileBounces;
    ProjectileMovementComponent->bRotationFollowsVelocity = bHoming;
    ProjectileMovementComponent->Velocity = InLaunchDirection.GetSafeNormal() * WeaponProfile.ProjectileSpeed;
    ProjectileMovementComponent->Activate(true);

    PresentationSnapshot = BuildProjectilePresentationSnapshot(
        WeaponProfile,
        InLevelActor);
    if (PresentationSnapshot.bGlow &&
        PresentationSnapshot.GlowBrightness > 0.0f &&
        PresentationSnapshot.GlowOuterRadius > 0.0f)
    {
        PresentationSnapshot.OriginalWorldLightSequence =
            InLevelActor->AllocateOriginalTransientWorldLightSequence();
    }
    RefreshGeomodSpatialIdentity(GetActorLocation());
    ApplyPresentationSnapshot();
    ForceNetUpdate();
    OutError.Reset();
    return true;
}

void ARedFactionWeaponProjectileActor::OnRep_PresentationSnapshot()
{
    if (HasActorBegunPlay())
    {
        ApplyPresentationSnapshot();
        if (ImpactPresentationSnapshot.bTriggered)
        {
            ApplyImpactPresentationSnapshot();
        }
    }
}

void ARedFactionWeaponProjectileActor::OnRep_ImpactPresentationSnapshot()
{
    if (HasActorBegunPlay())
    {
        ApplyImpactPresentationSnapshot();
    }
}

void ARedFactionWeaponProjectileActor::ApplyPresentationSnapshot()
{
    if (!PresentationSnapshot.bConfigured)
    {
        ResetParticleEmitterParentRoom();
        return;
    }

    if (OriginalProjectedWorldLightLevelActor.IsValid() &&
        (OriginalProjectedWorldLightLevelActor.Get() !=
                PresentationSnapshot.LevelActor.Get() ||
            OriginalProjectedWorldLightLevelGeneration !=
                PresentationSnapshot.LevelGeneration))
    {
        ClearOriginalProjectedWorldLightRegistration();
    }
    LevelActor = PresentationSnapshot.LevelActor;
    BoundLevelGeneration = PresentationSnapshot.LevelGeneration;
    ConfiguredProjectileMeshFileName = PresentationSnapshot.ProjectileMeshFileName;
    if (!HasAuthority())
    {
        if (HasResolvedLevelGenerationMismatch())
        {
            bPresentationWaitingForLevelGeneration = false;
            bPresentationSuppressedForLevelGeneration = true;
            bConfigured = false;
            EnterTerminalImpactPresentationState();
            return;
        }
        if (!IsBoundLevelGenerationCurrent())
        {
            // Initial actor references and the descriptor can arrive on
            // different channels. Defer until both identify the same level
            // generation instead of presenting against whichever import is
            // currently resident.
            bPresentationWaitingForLevelGeneration = true;
            bConfigured = false;
            ResetParticleEmitterParentRoom();
            return;
        }
    }
    bPresentationWaitingForLevelGeneration = false;
    bPresentationSuppressedForLevelGeneration = false;
    bConfigured = true;
    BindParticleEmitterParentMovement();
    // Native projectile creation supplies its CURRENT common-object position
    // as the trail's initial prior point. Publish source room ownership before
    // ConfigureTrail consumes the parent; no impact-identity field is reused.
    RefreshParticleEmitterParentRoom();

    // The impact property can arrive in the same initial bunch as the flight
    // template. Never resurrect the projectile visual if RepNotify ordering
    // delivers the template after a terminal impact.
    if (ImpactPresentationSnapshot.bTriggered &&
        ImpactPresentationSnapshot.bTerminal)
    {
        EnterTerminalImpactPresentationState();
        return;
    }

    if (GetNetMode() == NM_DedicatedServer)
    {
        ClearOriginalProjectedWorldLightRegistration();
        return;
    }

    FString ProjectileVisualError;
    if (!RebuildProjectileVisual(ProjectileVisualError))
    {
        UE_LOG(
            LogRedFactionWeaponProjectile,
            Warning,
            TEXT("Failed to stream projectile mesh %s for %s: %s"),
            *ConfiguredProjectileMeshFileName,
            *PresentationSnapshot.WeaponName,
            *ProjectileVisualError);
    }

    // RebuildProjectileVisual already populated the mesh with the active
    // pipeline's materials. Apply only the non-material profile here so an
    // initial streamed spawn does not immediately bind every material twice.
    ApplyGraphicsPipelinePresentation(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));

    if (ProjectileGlowComponent)
    {
        ProjectileGlowComponent->SetIntensity(0.0f);
        ProjectileGlowComponent->SetVisibility(false);
        const bool bEnableGlow =
            PresentationSnapshot.bGlow &&
            PresentationSnapshot.GlowBrightness > 0.0f &&
            PresentationSnapshot.GlowOuterRadius > 0.0f;
        if (bEnableGlow)
        {
            // weapon_parse_light (0x0050AB70) supplies inner radius, outer
            // radius, fixed brightness 1.0, and RGB directly to light_create
            // (0x00527470) when projectile_create (0x0050EBB0) runs.
            ProjectileGlowComponent->SetSourceRadius(FMath::Clamp(
                PresentationSnapshot.GlowInnerRadius,
                0.0f,
                PresentationSnapshot.GlowOuterRadius));
            ProjectileGlowComponent->SetAttenuationRadius(
                PresentationSnapshot.GlowOuterRadius);
            ProjectileGlowComponent->SetLightColor(
                PresentationSnapshot.GlowColor,
                false);
            ProjectileGlowComponent->SetIntensity(
                PresentationSnapshot.GlowBrightness *
                RetailDynamicLightBrightnessToUnrealIntensity);
            ProjectileGlowComponent->SetVisibility(true);
        }
    }
    RefreshProjectileGlowRadiusPresentation();
    RefreshOriginalProjectedWorldLightRegistration();

    if (ARedFactionWeaponParticleFxActor* ExistingTrailFx = TrailParticleFxActor.Get())
    {
        ExistingTrailFx->StopEmitting();
        ExistingTrailFx->Destroy();
    }
    TrailParticleFxActor.Reset();

    if (!PresentationSnapshot.TrailEmitterName.IsEmpty())
    {
        if (UWorld* World = GetWorld())
        {
            FActorSpawnParameters SpawnParameters;
            SpawnParameters.Owner = GetOwner();
            SpawnParameters.Instigator = GetInstigator();
            SpawnParameters.SpawnCollisionHandlingOverride =
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            ARedFactionWeaponParticleFxActor* TrailFx =
                World->SpawnActor<ARedFactionWeaponParticleFxActor>(
                    ARedFactionWeaponParticleFxActor::StaticClass(),
                    GetActorLocation(),
                    FRotator::ZeroRotator,
                    SpawnParameters);
            if (TrailFx)
            {
                FString TrailError;
                if (TrailFx->ConfigureTrail(
                        this,
                        PresentationSnapshot.LevelActor,
                        PresentationSnapshot.TrailEmitterName,
                        TrailError))
                {
                    TrailParticleFxActor = TrailFx;
                }
                else
                {
                    UE_LOG(
                        LogRedFactionWeaponProjectile,
                        Verbose,
                        TEXT("Failed to configure projectile trail %s for %s: %s"),
                        *PresentationSnapshot.TrailEmitterName,
                        *PresentationSnapshot.WeaponName,
                        *TrailError);
                    TrailFx->Destroy();
                }
            }
        }
    }

    RefreshProjectileFlightSound();
}

void ARedFactionWeaponProjectileActor::RefreshProjectileFlightSound()
{
    StopProjectileFlightSound();
    bFlightAudioPendingOwnerResolution = false;
    if (!ProjectileFlightAudioComponent ||
        PresentationSnapshot.FlySoundFileName.IsEmpty() ||
        GetNetMode() == NM_DedicatedServer ||
        ImpactPresentationSnapshot.bTerminal)
    {
        return;
    }

    ARedFactionBrowserCharacter* SourceCharacter =
        ResolveProjectileAudioCharacter(this);
    if (ShouldWaitForProjectilePresentationAudioOwner(
            true,
            IsValid(SourceCharacter),
            false))
    {
        // A projectile can become relevant before its owner or before any
        // local/mapped character exists. Tick retries only this missing loop;
        // OnRep_Owner remains an additional low-latency retry signal.
        bFlightAudioPendingOwnerResolution = true;
        NextPresentationAudioRetryTimeSeconds = 0.0;
        return;
    }

    FString AudioError;
    if (!SourceCharacter->PlayStreamedSoundVariant(
            PresentationSnapshot.FlySoundFileName,
            PresentationSnapshot.FlySoundVolume,
            PresentationSnapshot.FlySoundMinimumDistance,
            ProjectileFlightAudioComponent,
            ActiveProjectileFlightSoundWave,
            AudioError,
            true,
            this))
    {
        UE_LOG(
            LogRedFactionWeaponProjectile,
            Warning,
            TEXT("Failed to stream projectile flight sound %s for %s: %s"),
            *PresentationSnapshot.FlySoundFileName,
            *PresentationSnapshot.WeaponName,
            *AudioError);
    }
}

void ARedFactionWeaponProjectileActor::RetryPendingPresentationAudio()
{
    if (GetNetMode() == NM_DedicatedServer ||
        (!bFlightAudioPendingOwnerResolution &&
         !bImpactFoleyPendingCharacterResolution))
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }
    const double CurrentTimeSeconds = World->GetTimeSeconds();
    if (CurrentTimeSeconds + KINDA_SMALL_NUMBER <
        NextPresentationAudioRetryTimeSeconds)
    {
        return;
    }
    NextPresentationAudioRetryTimeSeconds =
        CurrentTimeSeconds + ProjectilePresentationAudioRetryIntervalSeconds;

    ARedFactionBrowserCharacter* AudioHost =
        ResolveProjectileAudioCharacter(this);
    const bool bHasCharacterAudioHost = IsValid(AudioHost);

    // Re-evaluate impact Foley even without a host so a nonterminal sticky
    // contact can age out and stop polling. Visual sequences were committed
    // independently and therefore cannot replay here.
    if (bImpactFoleyPendingCharacterResolution)
    {
        ApplyImpactPresentationSnapshot();
    }
    if (ShouldRetryProjectilePresentationAudio(
            bFlightAudioPendingOwnerResolution,
            false,
            bHasCharacterAudioHost,
            false) &&
        !ImpactPresentationSnapshot.bTerminal)
    {
        RefreshProjectileFlightSound();
    }
}

TMap<FString, FString> ARedFactionWeaponProjectileActor::RebuildImpactSoundSetMap() const
{
    TMap<FString, FString> ImpactSoundSetMap;
    const int32 PairCount = FMath::Min(
        PresentationSnapshot.ImpactSoundMaterialNames.Num(),
        PresentationSnapshot.ImpactSoundSetNames.Num());
    ImpactSoundSetMap.Reserve(PairCount);
    for (int32 PairIndex = 0; PairIndex < PairCount; ++PairIndex)
    {
        const FString& MaterialName =
            PresentationSnapshot.ImpactSoundMaterialNames[PairIndex];
        const FString& SoundSetName =
            PresentationSnapshot.ImpactSoundSetNames[PairIndex];
        if (!MaterialName.IsEmpty() && !SoundSetName.IsEmpty())
        {
            ImpactSoundSetMap.Add(MaterialName, SoundSetName);
        }
    }
    return ImpactSoundSetMap;
}

void ARedFactionWeaponProjectileActor::PublishImpactPresentationSnapshot(
    const bool bIncludeContact,
    const bool bIncludeExplosion,
    const bool bPreserveOriginalWorldGlowThroughContactFrame)
{
    if (!HasAuthority() || (!bIncludeContact && !bIncludeExplosion))
    {
        return;
    }

    const FRedFactionProjectileImpactPresentationSnapshot PreviousImpactSnapshot =
        ImpactPresentationSnapshot;
    ImpactPresentationSnapshot = BuildProjectileImpactPresentationSnapshot(
        PreviousImpactSnapshot,
        GetActorLocation(),
        ImpactSurfaceNormal,
        LaunchDirection,
        ImpactSurfaceTextureName,
        bHasWorldImpact,
        bLiquidWorldImpact,
        bIncludeContact,
        bIncludeContact && !bSticksOnImpact,
        bIncludeExplosion,
        ResolveProjectilePresentationServerTimeSeconds(this),
        bPreserveOriginalWorldGlowThroughContactFrame);
    bContactPresentationPublished |= bIncludeContact;

    if (ImpactPresentationSnapshot.bTerminal)
    {
        // After explosion this actor is only a short-lived replicated event
        // carrier. Keeping it awake and relevant lets clients that never saw
        // a very fast projectile still receive the initial bunch containing
        // both decoded presentation data and the terminal impact snapshot.
        bAlwaysRelevant = true;
        SetNetDormancy(DORM_Awake);
        FlushNetDormancy();
        SetLifeSpan(RetailProjectileImpactReplicationLingerSeconds);
    }

    ApplyImpactPresentationSnapshot();
    ForceNetUpdate();
}

void ARedFactionWeaponProjectileActor::EnterTerminalImpactPresentationState()
{
    bExploded = true;
    ResetParticleEmitterParentRoom();
    // Non-dedicated instances keep their short one-second carrier tick so
    // deferred Foley can discover a character host after the terminal bunch.
    // Gameplay is still inert because Tick exits on bExploded.
    SetActorTickEnabled(GetNetMode() != NM_DedicatedServer);

    if (CollisionSphereComponent)
    {
        CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    if (ProjectileMovementComponent)
    {
        ProjectileMovementComponent->StopMovementImmediately();
        ProjectileMovementComponent->Deactivate();
        ProjectileMovementComponent->SetComponentTickEnabled(false);
    }
    if (ProjectileMeshComponent)
    {
        ProjectileMeshComponent->SetVisibility(false, true);
    }
    const bool bPreserveOriginalContactGlowComponent =
        ImpactPresentationSnapshot
            .bPreserveOriginalWorldGlowThroughContactFrame &&
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) ==
            ERedFactionGraphicsPipeline::Original &&
        IsValid(ProjectileGlowComponent) &&
        ProjectileGlowComponent->IsVisible() &&
        ProjectileGlowComponent->Intensity > 0.0f;
    if (bPreserveOriginalContactGlowComponent)
    {
        if (!bPendingOriginalContactGlowComponentRelease)
        {
            bPendingOriginalContactGlowComponentRelease = true;
            OriginalContactGlowPreserveFrame = GFrameCounter;
        }
    }
    else
    {
        ReleaseDeferredOriginalContactGlowComponent();
    }
    if (ImpactPresentationSnapshot
            .bPreserveOriginalWorldGlowThroughContactFrame)
    {
        ARedFactionImportedLevelActor* RegisteredLevel =
            OriginalProjectedWorldLightLevelActor.Get();
        if (!IsValid(RegisteredLevel) ||
            OriginalProjectedWorldLightRegistrationHandle == INDEX_NONE ||
            !RegisteredLevel->
                DeferOriginalTransientWorldPointLightUnregisterAfterNextProjectionFlush(
                    OriginalProjectedWorldLightRegistrationHandle,
                    OriginalProjectedWorldLightLevelGeneration))
        {
            ClearOriginalProjectedWorldLightRegistration();
        }
    }
    else
    {
        ClearOriginalProjectedWorldLightRegistration();
    }
    if (ARedFactionWeaponParticleFxActor* TrailFx = TrailParticleFxActor.Get())
    {
        TrailFx->StopEmitting();
    }
    TrailParticleFxActor.Reset();
    StopProjectileFlightSound();
    bFlightAudioPendingOwnerResolution = false;
    SetActorLocation(ImpactPresentationSnapshot.ImpactLocation);
}

void ARedFactionWeaponProjectileActor::ApplyImpactPresentationSnapshot()
{
    if (!HasAuthority() &&
        (!bConfigured || bPresentationSuppressedForLevelGeneration))
    {
        return;
    }

    const bool bWasImpactFoleyPending =
        bImpactFoleyPendingCharacterResolution;
    if (ImpactPresentationSnapshot.bTerminal)
    {
        EnterTerminalImpactPresentationState();
    }

    const bool bDedicatedServer = GetNetMode() == NM_DedicatedServer;
    ARedFactionBrowserCharacter* SourceCharacter =
        bDedicatedServer ? nullptr : ResolveProjectileAudioCharacter(this);
    const double CurrentServerWorldTimeSeconds =
        ResolveProjectilePresentationServerTimeSeconds(this);
    const FProjectileImpactPresentationActions Actions =
        ResolveProjectileImpactPresentationActions(
            ImpactPresentationSnapshot,
            PresentationSnapshot,
            LastPresentedImpactSequence,
            LastPresentedContactSequence,
            LastPresentedImpactFoleySequence,
            LastPresentedContactFoleySequence,
            CurrentServerWorldTimeSeconds,
            IsValid(SourceCharacter),
            bDedicatedServer);

    if (!Actions.bImpactVisualEventDue &&
        !Actions.bContactVisualEventDue &&
        !Actions.bImpactFoleyEventDue &&
        !Actions.bContactFoleyEventDue)
    {
        bImpactFoleyPendingCharacterResolution = false;
        return;
    }

    // Visual and Foley sequences commit independently. This makes particles
    // and decals owner-independent while retaining exactly-once audio retry.
    if (Actions.bImpactVisualEventDue)
    {
        LastPresentedImpactSequence = ImpactPresentationSnapshot.Sequence;
    }
    if (Actions.bContactVisualEventDue)
    {
        // An expired nonterminal contact is consumed without presentation so
        // a later clock correction cannot resurrect it.
        LastPresentedContactSequence = ImpactPresentationSnapshot.ContactSequence;
    }
    if (Actions.bImpactFoleyEventDue &&
        (!Actions.bImpactFoleyRequested ||
         Actions.bPresentImpactFoley ||
         bDedicatedServer))
    {
        LastPresentedImpactFoleySequence = ImpactPresentationSnapshot.Sequence;
    }
    if (Actions.bContactFoleyEventDue &&
        (!Actions.bContactFoleyRequested ||
         Actions.bPresentContactFoley ||
         bDedicatedServer))
    {
        LastPresentedContactFoleySequence =
            ImpactPresentationSnapshot.ContactSequence;
    }
    bImpactFoleyPendingCharacterResolution = Actions.bFoleyDeferred;
    if (Actions.bFoleyDeferred && !bWasImpactFoleyPending)
    {
        NextPresentationAudioRetryTimeSeconds = 0.0;
    }
    if (bDedicatedServer)
    {
        return;
    }

    const FVector& ImpactLocation = ImpactPresentationSnapshot.ImpactLocation;
    const FVector& ContactLocation = ImpactPresentationSnapshot.ContactLocation;

    if (Actions.bPresentContactFoley &&
        ImpactPresentationSnapshot.bContactHasWorldImpact &&
        PresentationSnapshot.ImpactSoundSetNames.Num() > 0)
    {
        SourceCharacter->PresentWeaponMaterialImpactFoley(
            RebuildImpactSoundSetMap(),
            ImpactPresentationSnapshot.ContactSurfaceTextureName,
            false,
            ContactLocation);
    }

    if ((Actions.bPresentContactVisuals || Actions.bPresentContactFoley) &&
        ImpactPresentationSnapshot.bPresentLiquidContact)
    {
        TArray<FString> LiquidVclipNames;
        TArray<float> LiquidVclipRadii;
        RedFactionWeaponImpactRouting::ResolveImpactVclips(
            true,
            false,
            PresentationSnapshot.ProjectileCollisionRadius,
            PresentationSnapshot.ImpactVclipNames,
            PresentationSnapshot.ImpactVclipRadii,
            LiquidVclipNames,
            LiquidVclipRadii);
        if (Actions.bPresentContactFoley)
        {
            SourceCharacter->PresentImpactVclipFoley(
                LiquidVclipNames,
                ContactLocation);
        }

        if (Actions.bPresentContactVisuals)
        {
            FString LiquidImpactError;
            if (!ARedFactionWeaponParticleFxActor::SpawnImpact(
                    this,
                    GetOwner(),
                    GetInstigator(),
                    PresentationSnapshot.LevelActor,
                    ContactLocation,
                    LiquidVclipNames,
                    LiquidVclipRadii,
                    ImpactPresentationSnapshot.ContactSurfaceNormal,
                    ImpactPresentationSnapshot.ContactForwardDirection,
                    LiquidImpactError,
                    true) &&
                !LiquidImpactError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Verbose,
                    TEXT("Projectile liquid-surface VFX was not presented: %s"),
                    *LiquidImpactError);
            }
        }
    }

    if (Actions.bPresentImpactFoley)
    {
        SourceCharacter->PresentImpactVclipFoley(
            PresentationSnapshot.ImpactVclipNames,
            ImpactLocation);
    }

    if (Actions.bPresentImpactVisuals &&
        ImpactPresentationSnapshot.bPresentExplosion &&
        PresentationSnapshot.ImpactVclipNames.Num() > 0)
    {
        FString ImpactError;
        if (!ARedFactionWeaponParticleFxActor::SpawnImpact(
                this,
                GetOwner(),
                GetInstigator(),
                PresentationSnapshot.LevelActor,
                ImpactLocation,
                PresentationSnapshot.ImpactVclipNames,
                PresentationSnapshot.ImpactVclipRadii,
                ImpactPresentationSnapshot.SurfaceNormal,
                ImpactPresentationSnapshot.ForwardDirection,
                ImpactError,
                false,
                GetInstigator()))
        {
            UE_LOG(
                LogRedFactionWeaponProjectile,
                Verbose,
                TEXT("Projectile impact vclip graph was not presented: %s"),
                *ImpactError);
        }
    }

    if (Actions.bPresentImpactVisuals &&
        ImpactPresentationSnapshot.bPresentExplosion &&
        ImpactPresentationSnapshot.bHasWorldImpact &&
        !ImpactPresentationSnapshot.bLiquidWorldImpact)
    {
        FString DecalError;
        if (!ARedFactionWeaponImpactDecalActor::SpawnImpactDecal(
                this,
                GetOwner(),
                GetInstigator(),
                PresentationSnapshot.LevelActor,
                ImpactLocation,
                ImpactPresentationSnapshot.SurfaceTextureName,
                false,
                PresentationSnapshot.ScorchBitmapName,
                PresentationSnapshot.ScorchSize,
                PresentationSnapshot.GlassDecalBitmapName,
                PresentationSnapshot.GlassDecalSize,
                PresentationSnapshot.RicochetBitmapName,
                PresentationSnapshot.RicochetSize,
                ImpactPresentationSnapshot.SurfaceNormal,
                ImpactPresentationSnapshot.ForwardDirection,
                DecalError) &&
            !DecalError.IsEmpty())
        {
            UE_LOG(
                LogRedFactionWeaponProjectile,
                Verbose,
                TEXT("Projectile impact decal was not presented: %s"),
                *DecalError);
        }
    }
}

bool ARedFactionWeaponProjectileActor::RebuildProjectileVisual(
    FString& OutError,
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride)
{
    if (!ProjectileMeshComponent)
    {
        OutError = TEXT("ProjectileMeshComponent is unavailable.");
        return false;
    }

    if (ConfiguredProjectileMeshFileName.IsEmpty())
    {
        ProjectileMeshComponent->ClearAllMeshSections();
        ProjectileVisualSections.Reset();
        OutError.Reset();
        return true;
    }

    const bool bIsVfxMesh = ConfiguredProjectileMeshFileName.EndsWith(
        TEXT(".vfx"),
        ESearchCase::IgnoreCase);
    TArray<FRedFactionMeshSection> ResolvedSections;
    if (bIsVfxMesh)
    {
        if (!URedFactionImportLibrary::LoadVirtualVfxModelSections(
                this,
                ConfiguredProjectileMeshFileName,
                ResolvedSections,
                OutError))
        {
            return false;
        }
    }
    else
    {
        FRedFactionMeshAsset MeshAsset;
        if (!URedFactionImportLibrary::LoadVirtualMesh(
                this,
                ConfiguredProjectileMeshFileName,
                MeshAsset,
                OutError) ||
            !URedFactionImportLibrary::ExtractMeshSectionsFromMeshAsset(
                MeshAsset,
                0,
                ResolvedSections,
                OutError))
        {
            return false;
        }
    }

    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            ProjectileMeshComponent,
            ResolvedSections,
            false,
            OutError,
            GraphicsPipelineOverride))
    {
        return false;
    }

    ProjectileVisualSections = MoveTemp(ResolvedSections);

    if (bIsVfxMesh)
    {
        // SFXO projectile meshes are authored down source +Z. RF's
        // source-to-Unreal conversion maps that axis to -Y, so rotate the
        // component +90 degrees around Unreal Z to align it with actor +X.
        ProjectileMeshComponent->SetRelativeRotation(FRotator(0.0f, 90.0f, 0.0f));
    }

    OutError.Reset();
    return true;
}

void ARedFactionWeaponProjectileActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionWeaponProjectileActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (ProjectileMeshComponent)
    {
        if (ProjectileMeshComponent->GetNumSections() > 0 &&
            !ProjectileVisualSections.IsEmpty())
        {
            FString RefreshError;
            if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
                    this,
                    ProjectileMeshComponent,
                    ProjectileVisualSections,
                    RefreshError,
                    GraphicsPipeline))
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Warning,
                    TEXT("Unable to refresh projectile PBR materials for %s: %s"),
                    *GetNameSafe(this),
                    *RefreshError);
            }
        }
        else if (bConfigured &&
            !ImpactPresentationSnapshot.bTerminal &&
            !ConfiguredProjectileMeshFileName.IsEmpty())
        {
            FString RebuildError;
            if (!RebuildProjectileVisual(RebuildError, GraphicsPipeline))
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Warning,
                    TEXT("Unable to recover projectile graphics presentation for %s: %s"),
                    *GetNameSafe(this),
                    *RebuildError);
            }
        }
    }

    ApplyGraphicsPipelinePresentation(GraphicsPipeline);
    RefreshProjectileGlowRadiusPresentation(GraphicsPipeline);
}

void ARedFactionWeaponProjectileActor::ApplyGraphicsPipelinePresentation(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    const FRedFactionGraphicsPipelineProfile PipelineProfile =
        FRedFactionGraphicsPipelineProfile::ForPipeline(GraphicsPipeline);

    if (ProjectileMeshComponent)
    {
        ProjectileMeshComponent->SetCastShadow(PipelineProfile.bCastDynamicMeshShadows);
    }

    if (ProjectileGlowComponent)
    {
        // RF world receivers consume this category-1 source through the
        // projected glograd pass. Channel 0 remains its compatibility path for
        // characters and for a not-yet-authoritative Original receiver.
        ProjectileGlowComponent->SetLightingChannels(true, false, false);
        ProjectileGlowComponent->SetUseInverseSquaredFalloff(
            PipelineProfile.bUseInverseSquaredRuntimeLightFalloff);
        ProjectileGlowComponent->SetLightFalloffExponent(2.0f);
        ProjectileGlowComponent->SetVolumetricScatteringIntensity(
            PipelineProfile.bUseVolumetricFog ? 0.25f : 0.0f);
    }
}

void ARedFactionWeaponProjectileActor::RefreshProjectileGlowRadiusPresentation()
{
    RefreshProjectileGlowRadiusPresentation(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionWeaponProjectileActor::RefreshProjectileGlowRadiusPresentation(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!ProjectileGlowComponent ||
        !bConfigured ||
        bExploded ||
        ImpactPresentationSnapshot.bTerminal ||
        !PresentationSnapshot.bGlow ||
        PresentationSnapshot.GlowBrightness <= 0.0f ||
        PresentationSnapshot.GlowOuterRadius <= 0.0f)
    {
        return;
    }

    const bool bUseOriginalGraphicsPipeline =
        GraphicsPipeline == ERedFactionGraphicsPipeline::Original;
    const float PresentedOuterRadius =
        ResolveProjectileGlowPresentationOuterRadius(
            PresentationSnapshot.GlowOuterRadius,
            OriginalProjectileGlowFlickerPhase,
            PresentationSnapshot.bGlowFlickers,
            PresentationSnapshot.bGlowUsesThrusterCurve,
            bUseOriginalGraphicsPipeline);
    ProjectileGlowComponent->SetAttenuationRadius(
        FMath::Max(PresentedOuterRadius, 0.0f));
    ProjectileGlowComponent->SetVisibility(
        PresentedOuterRadius > KINDA_SMALL_NUMBER);
}

void ARedFactionWeaponProjectileActor::AdvanceOriginalProjectileGlowFlicker(
    const float DeltaSeconds)
{
    if (GetNetMode() == NM_DedicatedServer ||
        !bConfigured ||
        bExploded ||
        ImpactPresentationSnapshot.bTerminal ||
        !PresentationSnapshot.bGlow ||
        !PresentationSnapshot.bGlowFlickers ||
        PresentationSnapshot.GlowBrightness <= 0.0f ||
        PresentationSnapshot.GlowOuterRadius <= 0.0f)
    {
        return;
    }

    const FRfProjectileGlowFlickerSample Sample =
        AdvanceRfProjectileGlowFlicker(
            OriginalProjectileGlowFlickerPhase,
            DeltaSeconds,
            true,
            PresentationSnapshot.bGlowUsesThrusterCurve);
    OriginalProjectileGlowFlickerPhase = Sample.Phase;
    RefreshProjectileGlowRadiusPresentation();
    if (URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this) ==
        ERedFactionGraphicsPipeline::Original)
    {
        RefreshOriginalProjectedWorldLightRegistration();
    }
}

void ARedFactionWeaponProjectileActor::ClearOriginalProjectedWorldLightRegistration()
{
    if (OriginalProjectedWorldLightRegistrationHandle != INDEX_NONE)
    {
        if (ARedFactionImportedLevelActor* RegisteredLevelActor =
                OriginalProjectedWorldLightLevelActor.Get())
        {
            RegisteredLevelActor->UnregisterOriginalTransientWorldPointLight(
                OriginalProjectedWorldLightRegistrationHandle,
                OriginalProjectedWorldLightLevelGeneration);
        }
    }
    OriginalProjectedWorldLightRegistrationHandle = INDEX_NONE;
    OriginalProjectedWorldLightLevelActor.Reset();
    OriginalProjectedWorldLightLevelGeneration = 0;
}

void ARedFactionWeaponProjectileActor::
    ReleaseDeferredOriginalContactGlowComponent()
{
    if (ProjectileGlowComponent)
    {
        ProjectileGlowComponent->SetIntensity(0.0f);
        ProjectileGlowComponent->SetVisibility(false);
    }
    bPendingOriginalContactGlowComponentRelease = false;
    OriginalContactGlowPreserveFrame = 0;
}

void ARedFactionWeaponProjectileActor::RefreshOriginalProjectedWorldLightRegistration()
{
    ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    const float OriginalProjectedOuterRadius =
        ResolveRfOriginalProjectileGlowOuterRadius(
            PresentationSnapshot.GlowOuterRadius,
            OriginalProjectileGlowFlickerPhase,
            PresentationSnapshot.bGlowFlickers,
            PresentationSnapshot.bGlowUsesThrusterCurve);
    const bool bShouldRegister =
        GetNetMode() != NM_DedicatedServer &&
        bConfigured &&
        !bExploded &&
        !ImpactPresentationSnapshot.bTerminal &&
        IsValid(ImportedLevelActor) &&
        IsValid(ProjectileGlowComponent) &&
        IsBoundLevelGenerationCurrent() &&
        PresentationSnapshot.bGlow &&
        PresentationSnapshot.OriginalWorldLightSequence > 0 &&
        PresentationSnapshot.GlowOuterRadius > 0.0f &&
        PresentationSnapshot.GlowBrightness > 0.0f;
    if (!bShouldRegister)
    {
        ClearOriginalProjectedWorldLightRegistration();
        return;
    }

    if (OriginalProjectedWorldLightRegistrationHandle != INDEX_NONE &&
        (OriginalProjectedWorldLightLevelActor.Get() != ImportedLevelActor ||
            OriginalProjectedWorldLightLevelGeneration !=
                BoundLevelGeneration ||
            !ImportedLevelActor->UpdateOriginalTransientWorldPointLight(
                OriginalProjectedWorldLightRegistrationHandle,
                ProjectileGlowComponent,
                BoundLevelGeneration,
                PresentationSnapshot.OriginalWorldLightSequence,
                OriginalProjectedOuterRadius,
                PresentationSnapshot.GlowColor,
                PresentationSnapshot.GlowBrightness)))
    {
        ClearOriginalProjectedWorldLightRegistration();
    }

    if (OriginalProjectedWorldLightRegistrationHandle == INDEX_NONE)
    {
        const int32 RegistrationHandle =
            ImportedLevelActor->RegisterOriginalTransientWorldPointLight(
                ProjectileGlowComponent,
                BoundLevelGeneration,
                PresentationSnapshot.OriginalWorldLightSequence,
                OriginalProjectedOuterRadius,
                PresentationSnapshot.GlowColor,
                PresentationSnapshot.GlowBrightness);
        if (RegistrationHandle != INDEX_NONE)
        {
            OriginalProjectedWorldLightRegistrationHandle =
                RegistrationHandle;
            OriginalProjectedWorldLightLevelActor = ImportedLevelActor;
            OriginalProjectedWorldLightLevelGeneration =
                BoundLevelGeneration;
        }
    }
}

void ARedFactionWeaponProjectileActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    if (bPendingOriginalContactGlowComponentRelease &&
        NewPipeline != ERedFactionGraphicsPipeline::Original)
    {
        ReleaseDeferredOriginalContactGlowComponent();
    }

    RefreshGraphicsPipelineVisual(NewPipeline);
    RefreshOriginalProjectedWorldLightRegistration();
}

ARedFactionBrowserCharacter* ARedFactionWeaponProjectileActor::FindAutonomousHomingTarget() const
{
    UWorld* World = GetWorld();
    if (!World || HomingScanRange <= KINDA_SMALL_NUMBER)
    {
        return nullptr;
    }

    const AActor* ProjectileOwner = GetOwner();
    const FVector ProjectileLocation = GetActorLocation();
    const FVector ProjectileForward = GetActorForwardVector();
    FCollisionQueryParams QueryParams(TEXT("RedFactionGenericHomingTrace"), true);
    QueryParams.AddIgnoredActor(this);
    if (ProjectileOwner)
    {
        QueryParams.AddIgnoredActor(ProjectileOwner);
    }

    auto HasClearLine = [World, &QueryParams](
        const FVector& Start,
        const FVector& End,
        const AActor* Candidate) -> bool
    {
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(
                Hit,
                Start,
                End,
                ECC_Visibility,
                QueryParams))
        {
            return true;
        }

        const AActor* HitActor = Hit.GetActor();
        return HitActor == Candidate || (HitActor && HitActor->GetOwner() == Candidate);
    };

    ARedFactionBrowserCharacter* BestTarget = nullptr;
    float BestDistance = HomingScanRange;
    for (TActorIterator<ARedFactionBrowserCharacter> CandidateIterator(World);
         CandidateIterator;
         ++CandidateIterator)
    {
        ARedFactionBrowserCharacter* Candidate = *CandidateIterator;
        if (!IsValid(Candidate) ||
            Candidate == ProjectileOwner ||
            !Candidate->IsEligibleRetailHomingTarget(bHomingRequiresUnderwaterTargets))
        {
            continue;
        }

        const FVector CandidateAimPoint = Candidate->GetRetailHomingAimPoint();
        float CandidateDistance = 0.0f;
        if (!IsRetailAutonomousHomingCandidateGeometry(
                ProjectileLocation,
                ProjectileForward,
                CandidateAimPoint,
                Candidate->CharacterMetadata.CollisionRadius,
                HomingScanRange,
                HomingViewConeDegrees,
                CandidateDistance) ||
            CandidateDistance >= BestDistance)
        {
            continue;
        }

        const bool bAimPointVisible =
            HasClearLine(ProjectileLocation, CandidateAimPoint, Candidate);
        const bool bRootPointVisible =
            HasClearLine(ProjectileLocation, Candidate->GetActorLocation(), Candidate);
        if (!bAimPointVisible && !bRootPointVisible)
        {
            continue;
        }

        BestDistance = CandidateDistance;
        BestTarget = Candidate;
    }

    return BestTarget;
}

void ARedFactionWeaponProjectileActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    RefreshParticleEmitterParentRoom();

    if (bPendingOriginalContactGlowComponentRelease &&
        GFrameCounter > OriginalContactGlowPreserveFrame)
    {
        ReleaseDeferredOriginalContactGlowComponent();
    }

    if (!HasAuthority())
    {
        if (!bPresentationSuppressedForLevelGeneration &&
            HasResolvedLevelGenerationMismatch())
        {
            bPresentationWaitingForLevelGeneration = false;
            bPresentationSuppressedForLevelGeneration = true;
            bConfigured = false;
            EnterTerminalImpactPresentationState();
            return;
        }
        if (bPresentationWaitingForLevelGeneration)
        {
            ApplyPresentationSnapshot();
            if (bConfigured && ImpactPresentationSnapshot.bTriggered)
            {
                ApplyImpactPresentationSnapshot();
            }
        }
        if (bPresentationSuppressedForLevelGeneration)
        {
            return;
        }
    }

    RetryPendingPresentationAudio();

    const float SafeDeltaSeconds = FMath::Max(DeltaSeconds, 0.0f);
    ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    const bool bPresentationPaused =
        !IsLocalMultiplayerProjectileGameplayActive(GetWorld()) ||
        (IsValid(ImportedLevelActor) && ImportedLevelActor->IsImportedWorldPaused());
    if (!bPresentationPaused)
    {
        // Retail mutates the existing light range in projectile postphysics.
        // Running before the level actor's PostPhysics projection flush gives
        // that flush the same current-frame phase on server and clients.
        AdvanceOriginalProjectileGlowFlicker(SafeDeltaSeconds);
    }

    if (!HasAuthority() || !bConfigured || bExploded)
    {
        return;
    }

    if (!IsBoundLevelGenerationCurrent())
    {
        Destroy();
        return;
    }

    const bool bPaused = ImportedLevelActor->IsImportedWorldPaused() ||
        !IsLocalMultiplayerProjectileGameplayActive(GetWorld());
    if (bPaused != bMovementPaused && ProjectileMovementComponent)
    {
        ProjectileMovementComponent->SetComponentTickEnabled(!bPaused);
        bMovementPaused = bPaused;
    }
    if (bPaused)
    {
        return;
    }

    if (!bStuck)
    {
        const FVector GlassPosition = GetActorLocation();
        if (bHasLastGlassPosition && !GlassPosition.Equals(LastGlassPosition, 0.1))
            URedFactionGlassPhysicsSubsystem::ReportShot(ImportedLevelActor, LastGlassPosition, GlassPosition, FMath::Min(ImpulseStrength, 1500.0f));
        LastGlassPosition = GlassPosition;
        bHasLastGlassPosition = true;
    }

    HomingElapsedSeconds += SafeDeltaSeconds;
    if (ShouldApplyRetailProjectileHoming(
            bHoming,
            HomingElapsedSeconds,
            HomingWakeupTimeSeconds) &&
        ProjectileMovementComponent &&
        !bStuck)
    {
        if (bAutonomousHoming &&
            !bHasAssignedHomingTarget &&
            HomingElapsedSeconds + KINDA_SMALL_NUMBER >= NextHomingScanTimeSeconds)
        {
            // projectile_auto_acquire (0x0050DDA0) retries every 200 ms only
            // while its target handle remains the unassigned -1 sentinel.
            if (ARedFactionBrowserCharacter* AcquiredTarget = FindAutonomousHomingTarget())
            {
                HomingTarget = AcquiredTarget;
                bHasAssignedHomingTarget = true;
            }
            NextHomingScanTimeSeconds =
                HomingElapsedSeconds + RetailHomingScanIntervalSeconds;
        }

        AActor* TargetActor = HomingTarget.Get();
        if (IsValid(TargetActor))
        {
            const FVector DirectionToTarget =
                TargetActor->GetActorLocation() - GetActorLocation();
            const float DistanceToTarget = DirectionToTarget.Size();
            const FVector RetailForward = GetActorForwardVector().GetSafeNormal();
            const FVector NewVelocity = ApplyRetailProjectileHomingVelocity(
                ProjectileMovementComponent->Velocity,
                DirectionToTarget,
                HomingTurnTime,
                SafeDeltaSeconds);
            ProjectileMovementComponent->Velocity = NewVelocity;
            if (!NewVelocity.IsNearlyZero())
            {
                SetActorRotation(NewVelocity.Rotation());
            }

            const float ForwardAlignment = FVector::DotProduct(
                RetailForward,
                DirectionToTarget.GetSafeNormal());
            if (ShouldTerminateRetailHomingClosePass(
                    DistanceToTarget,
                    ForwardAlignment,
                    DamageTypeName))
            {
                Explode();
                return;
            }
        }
    }

    if (ShouldAdvanceProjectileLifetime(bRemoteCharge))
    {
        RemainingLifetimeSeconds -= SafeDeltaSeconds;
    }
    if (ShouldExplodeRetailProjectile(RemainingLifetimeSeconds, CurrentLife))
    {
        Explode();
    }
}

void ARedFactionWeaponProjectileActor::HandleProjectileStop(const FHitResult& ImpactResult)
{
    if (!HasAuthority() || !bConfigured || bExploded || !ImpactResult.bBlockingHit ||
        !IsLocalMultiplayerProjectileGameplayActive(GetWorld()))
    {
        return;
    }

    if (!IsBoundLevelGenerationCurrent())
    {
        Destroy();
        return;
    }

    if (LevelActor.IsValid() && LevelActor->IsSkyImpact(ImpactResult))
    {
        // It has left the level: no blast, no scorch mark, nothing to stick to.
        Destroy();
        return;
    }

    if (ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get())
    {
        RefreshGeomodSpatialIdentity(ImpactResult.ImpactPoint);
        const ARedFactionImportedMeshActor* HitClutter =
            Cast<ARedFactionImportedMeshActor>(ImpactResult.GetActor());
        bHasWorldImpact =
            ImpactResult.GetActor() == ImportedLevelActor ||
            ImpactResult.Component.Get() == ImportedLevelActor->ProceduralMeshComponent;
        ImpactSurfaceTextureName = bHasWorldImpact
            ? ImportedLevelActor->ResolveImpactTextureName(ImpactResult)
            : (HitClutter ? HitClutter->GetDecodedMaterialName() : FString());
        bLiquidWorldImpact =
            bHasWorldImpact &&
            RedFactionWeaponImpactRouting::IsLiquidSurfaceTexture(
                ImpactSurfaceTextureName);
        bGlassWorldImpact = bHasWorldImpact &&
            IsRedFactionGlassTextureName(ImpactSurfaceTextureName);
        if (bHasWorldImpact)
        {
            FRedFactionGeomodImpactIdentity GeomodImpactIdentity;
            bHasAuthoritativeGeomodImpactIdentity =
                RedFactionWeaponGeomod::ResolveImpactIdentity(
                    ImportedLevelActor,
                    ImpactResult,
                    GeomodImpactIdentity);
            if (bHasAuthoritativeGeomodImpactIdentity)
            {
                GeomodImpactSourceRoomId =
                    GeomodImpactIdentity.SourceRoomId;
                GeomodImpactSourceRoomIndex =
                    GeomodImpactIdentity.SourceRoomIndex;
                GeomodImpactSurfaceTextureName =
                    GeomodImpactIdentity.SurfaceTextureName;
                bGeomodImpactOriginalWorldSurface =
                    GeomodImpactIdentity.bOriginalWorldSurface;
            }
        }
        if (bGlassWorldImpact && ImportedLevelActor->bEnableGeomod)
        {
            FVector GlassImpulseDirection = ProjectileMovementComponent
                ? ProjectileMovementComponent->Velocity.GetSafeNormal()
                : LaunchDirection.GetSafeNormal();
            if (GlassImpulseDirection.IsNearlyZero())
            {
                GlassImpulseDirection = LaunchDirection.GetSafeNormal();
            }
            FString GlassError;
            if (!ImportedLevelActor->ApplyGlassImpact(
                    ImpactResult,
                    GlassImpulseDirection,
                    ImpulseStrength,
                    GlassError) &&
                !GlassError.Contains(TEXT("already absent")))
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Verbose,
                    TEXT("Projectile glass impact was rejected: %s"),
                    *GlassError);
            }
        }
    }
    ImpactSurfaceNormal = ImpactResult.ImpactNormal.GetSafeNormal();
    if (ImpactSurfaceNormal.IsNearlyZero())
    {
        ImpactSurfaceNormal = FVector::UpVector;
    }
    SetActorLocation(ImpactResult.ImpactPoint);

    if (bSticksOnImpact)
    {
        PublishImpactPresentationSnapshot(bHasWorldImpact, false);
        StickToImpact(ImpactResult);
        return;
    }

    if (!bExplodesOnImpact)
    {
        PublishImpactPresentationSnapshot(bHasWorldImpact, false);
        return;
    }

    ApplyDirectImpactDamage(ImpactResult);
    Explode(true);
}

void ARedFactionWeaponProjectileActor::ApplyDirectImpactDamage(
    const FHitResult& ImpactResult)
{
    if (!HasAuthority() || !IsLocalMultiplayerProjectileGameplayActive(GetWorld()) ||
        !ShouldApplyRetailProjectileContactDamage(BaseDamage, DamageRadius))
    {
        return;
    }

    AActor* HitActor = ImpactResult.GetActor();
    ARedFactionBrowserCharacter* TargetCharacter =
        Cast<ARedFactionBrowserCharacter>(HitActor);
    if (!TargetCharacter && HitActor)
    {
        TargetCharacter = Cast<ARedFactionBrowserCharacter>(HitActor->GetOwner());
    }
    ARedFactionImportedMeshActor* TargetClutter =
        Cast<ARedFactionImportedMeshActor>(HitActor);
    if ((!IsValid(TargetCharacter) && !IsValid(TargetClutter)) ||
        TargetCharacter == GetOwner())
    {
        return;
    }

    const ARedFactionBrowserCharacter* SourceCharacter =
        Cast<ARedFactionBrowserCharacter>(GetOwner());
    const float SourceDamageScale =
        SourceCharacter && SourceCharacter->CharacterMetadata.bPreviewEnemy
            ? FMath::Max(AIDamageScale, 0.0f)
            : 1.0f;
    FVector ImpactDirection = ProjectileMovementComponent
        ? ProjectileMovementComponent->Velocity.GetSafeNormal()
        : FVector::ZeroVector;
    if (ImpactDirection.IsNearlyZero())
    {
        ImpactDirection = (ImpactResult.TraceEnd - ImpactResult.TraceStart).GetSafeNormal();
    }
    if (ImpactDirection.IsNearlyZero())
    {
        ImpactDirection = LaunchDirection;
    }
    FString DamageError;
    FRedFactionDecodedDamageContext DamageContext =
        FRedFactionDecodedDamageContext::DirectImpact(
            ImpactResult.ImpactPoint,
            PresentationSnapshot.WeaponName,
            ImpactDirection,
            bMultiMeshCollide);
    DamageContext.SourceBodyIdentity = SourceBodyIdentity;
    bool bAppliedDamage = false;
    if (TargetCharacter)
    {
        bAppliedDamage = TargetCharacter->IsMultiplayerCorpse()
            ? TargetCharacter->ApplyDecodedCorpseDamage(
                BaseDamage * SourceDamageScale,
                DamageTypeName,
                GetOwner(),
                DamageContext,
                DamageError)
            : TargetCharacter->ApplyDecodedWeaponDamage(
                BaseDamage * SourceDamageScale,
                DamageTypeName,
                GetOwner(),
                DamageContext,
                DamageError);
    }
    else
    {
        bAppliedDamage = TargetClutter->ApplyDecodedWeaponDamage(
            BaseDamage * SourceDamageScale,
            DamageTypeName,
            GetOwner(),
            ImpactResult.ImpactPoint,
            DamageError);
    }
    if (!bAppliedDamage)
    {
        UE_LOG(
            LogRedFactionWeaponProjectile,
            Verbose,
            TEXT("Direct projectile damage was not applied to %s: %s"),
            *GetNameSafe(HitActor),
            *DamageError);
    }
}

void ARedFactionWeaponProjectileActor::StickToImpact(const FHitResult& ImpactResult)
{
    if (bStuck || bExploded)
    {
        return;
    }

    bStuck = true;
    if (ProjectileMovementComponent)
    {
        ProjectileMovementComponent->StopMovementImmediately();
        ProjectileMovementComponent->Deactivate();
    }

    const FVector SurfaceNormal = ImpactResult.ImpactNormal.GetSafeNormal();
    ImpactSurfaceNormal = SurfaceNormal.IsNearlyZero()
        ? FVector::UpVector
        : SurfaceNormal;
    SetActorLocation(ImpactResult.ImpactPoint + SurfaceNormal);
    if (!SurfaceNormal.IsNearlyZero())
    {
        SetActorRotation((-SurfaceNormal).Rotation());
    }

    if (UPrimitiveComponent* HitComponent = ImpactResult.GetComponent();
        IsValid(HitComponent) && HitComponent != CollisionSphereComponent)
    {
        AttachToComponent(HitComponent, FAttachmentTransformRules::KeepWorldTransform);
    }

    // Once armed, the retail projectile is represented by its embedded visual;
    // it no longer participates in movement collision until detonation.
    if (CollisionSphereComponent)
    {
        CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    ForceNetUpdate();
}

bool ARedFactionWeaponProjectileActor::IsLiveRemoteChargeOwnedBy(const AActor* CandidateOwner) const
{
    return
        bConfigured &&
        bRemoteCharge &&
        !bExploded &&
        IsValid(CandidateOwner) &&
        GetOwner() == CandidateOwner;
}

bool ARedFactionWeaponProjectileActor::DetonateRemoteCharge(const AActor* RequestingOwner)
{
    if (!HasAuthority() || !IsLiveRemoteChargeOwnedBy(RequestingOwner) ||
        !IsLocalMultiplayerProjectileGameplayActive(GetWorld()))
    {
        return false;
    }

    // remote_charge_detonate (0x00437A50) writes -1.0 to every matching
    // projectile lifetime; exploding here is the equivalent server update.
    RemainingLifetimeSeconds = -1.0f;
    Explode();
    return true;
}

bool ARedFactionWeaponProjectileActor::DiscardRemoteCharge(const AActor* RequestingOwner)
{
    if (!HasAuthority() || !IsLiveRemoteChargeOwnedBy(RequestingOwner))
    {
        return false;
    }

    bExploded = true;
    Destroy();
    return true;
}

void ARedFactionWeaponProjectileActor::StopProjectileFlightSound()
{
    if (ProjectileFlightAudioComponent)
    {
        ProjectileFlightAudioComponent->Stop();
        ProjectileFlightAudioComponent->SetSound(nullptr);
    }
    if (ActiveProjectileFlightSoundWave)
    {
        ActiveProjectileFlightSoundWave->OnSoundWaveProceduralUnderflow.Unbind();
        ActiveProjectileFlightSoundWave->ResetAudio();
        ActiveProjectileFlightSoundWave = nullptr;
    }
}

void ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(
    UWorld* World,
    AActor* DamageEmitter,
    AActor* DamageSource,
    const FVector& ExplosionOrigin,
    const float InDamageRadius,
    const float InBaseDamage,
    const FString& InDamageTypeName,
    const float InAIDamageScale,
    const float InImpulseStrength)
{
    if (!World || !IsLocalMultiplayerProjectileGameplayActive(World) ||
        ExplosionOrigin.ContainsNaN() ||
        !FMath::IsFinite(InDamageRadius) ||
        !FMath::IsFinite(InBaseDamage) ||
        InDamageRadius <= RetailMinimumRadialDamageRadiusCentimeters ||
        InBaseDamage <= 0.0f)
    {
        return;
    }

    struct FPendingRadialDamageRequest
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<AActor> DamageEmitter;
        TWeakObjectPtr<AActor> DamageSource;
        TWeakObjectPtr<AActor> SourceBodyIdentity;
        FVector Origin = FVector::ZeroVector;
        float Radius = 0.0f;
        float Damage = 0.0f;
        float AIDamageScale = 1.0f;
        float ImpulseStrength = 0.0f;
        FString DamageTypeName;
        FString WeaponName;
    };

    // Clutter explosions can synchronously destroy more clutter. Queue nested
    // requests to bound Unreal call-stack growth. This breadth-first ordering
    // is an existing UE adaptation; exact RF nested-event order is unverified.
    static TArray<FPendingRadialDamageRequest> PendingRequests;
    static bool bProcessingRequests = false;

    FPendingRadialDamageRequest& PendingRequest = PendingRequests.AddDefaulted_GetRef();
    PendingRequest.World = World;
    PendingRequest.DamageEmitter = DamageEmitter;
    PendingRequest.DamageSource = DamageSource;
    if (const auto* Projectile = Cast<ARedFactionWeaponProjectileActor>(DamageEmitter))
    {
        PendingRequest.SourceBodyIdentity = Projectile->SourceBodyIdentity;
        PendingRequest.WeaponName = Projectile->PresentationSnapshot.WeaponName;
    }
    if (PendingRequest.SourceBodyIdentity.IsExplicitlyNull())
    {
        APawn* SourcePawn = Cast<APawn>(DamageSource);
        if (!SourcePawn && IsValid(DamageSource))
        {
            SourcePawn = DamageSource->GetInstigator();
            if (!SourcePawn) { SourcePawn = Cast<APawn>(DamageSource->GetOwner()); }
        }
        PendingRequest.SourceBodyIdentity = SourcePawn;
    }
    PendingRequest.Origin = ExplosionOrigin;
    PendingRequest.Radius = InDamageRadius;
    PendingRequest.Damage = InBaseDamage;
    PendingRequest.AIDamageScale = InAIDamageScale;
    PendingRequest.ImpulseStrength = FMath::IsFinite(InImpulseStrength)
        ? FMath::Max(InImpulseStrength, 0.0f)
        : 0.0f;
    PendingRequest.DamageTypeName = InDamageTypeName;
    if (bProcessingRequests)
    {
        return;
    }

    TGuardValue<bool> ProcessingGuard(bProcessingRequests, true);
    while (PendingRequests.Num() > 0)
    {
        FPendingRadialDamageRequest Request = MoveTemp(PendingRequests[0]);
        PendingRequests.RemoveAt(0, 1, EAllowShrinking::No);

        UWorld* RequestWorld = Request.World.Get();
        if (!RequestWorld || !IsLocalMultiplayerProjectileGameplayActive(RequestWorld))
        {
            continue;
        }

        AActor* RequestEmitter = Request.DamageEmitter.Get();
        AActor* RequestSource = Request.DamageSource.Get();
        const auto* MultiplayerState =
            RequestWorld->GetGameState<ARedFactionMultiplayerGameState>();
        const bool bMultiplayerRuntime =
            MultiplayerState && MultiplayerState->IsLocalMultiplayerSession();
        const ARedFactionBrowserCharacter* SourceCharacter =
            Cast<ARedFactionBrowserCharacter>(RequestSource);
        const float SourceDamageScale =
            SourceCharacter && SourceCharacter->CharacterMetadata.bPreviewEnemy
                ? FMath::Max(Request.AIDamageScale, 0.0f)
                : 1.0f;

        FCollisionQueryParams RadialDamageQueryParams(
            TEXT("RedFactionRadialDamageTrace"),
            true);
        if (RequestEmitter)
        {
            RadialDamageQueryParams.AddIgnoredActor(RequestEmitter);
        }
        if (RequestSource && RequestSource != RequestEmitter)
        {
            RadialDamageQueryParams.AddIgnoredActor(RequestSource);
        }

        for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(RequestWorld);
             CharacterIterator && IsLocalMultiplayerProjectileGameplayActive(RequestWorld);
             ++CharacterIterator)
        {
            ARedFactionBrowserCharacter* TargetCharacter = *CharacterIterator;
            if (!IsValid(TargetCharacter) ||
                TargetCharacter == RequestEmitter ||
                (TargetCharacter->IsMissionInactive() && !TargetCharacter->IsMultiplayerCorpse()) ||
                (TargetCharacter->IsCombatDead() &&
                 !TargetCharacter->IsMultiplayerCorpse()))
            {
                continue;
            }

            const FVector TargetLocation = TargetCharacter->GetActorLocation();
            const float DamageAlpha = ResolveRetailExplosionDamageAlpha(
                FVector::Distance(Request.Origin, TargetLocation),
                Request.Radius);
            const float ExplosionDamage =
                Request.Damage * DamageAlpha * SourceDamageScale;
            if (ExplosionDamage < 0.001f)
            {
                continue;
            }

            FCollisionQueryParams TargetQueryParams = RadialDamageQueryParams;
            TargetQueryParams.AddIgnoredActor(TargetCharacter);
            if (IsRetailRadialDamageOccluded(
                    RequestWorld,
                    Request.Origin,
                    TargetLocation,
                    TargetQueryParams))
            {
                continue;
            }

            FString DamageError;
            FRedFactionDecodedDamageContext DamageContext =
                FRedFactionDecodedDamageContext::RadialExplosion(Request.Origin);
            DamageContext.SourceBodyIdentity = Request.SourceBodyIdentity;
            DamageContext.WeaponName = Request.WeaponName;
            // RF 0x4BAB5F skips the type-7 radial list in multiplayer, so the
            // body takes no damage. The Unreal look still throws it about.
            if (bMultiplayerRuntime && TargetCharacter->IsMultiplayerCorpse())
            {
                TargetCharacter->ShoveUnrealCorpse(ExplosionDamage, Request.DamageTypeName, RequestSource, DamageContext);
                continue;
            }
            const bool bAppliedDamage = TargetCharacter->IsMultiplayerCorpse()
                ? TargetCharacter->ApplyDecodedCorpseDamage(
                    ExplosionDamage,
                    Request.DamageTypeName,
                    RequestSource,
                    DamageContext,
                    DamageError)
                : TargetCharacter->ApplyDecodedWeaponDamage(
                    ExplosionDamage,
                    Request.DamageTypeName,
                    RequestSource,
                    DamageContext,
                    DamageError);
            if (!bAppliedDamage)
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Verbose,
                    TEXT("Radial damage was not applied to %s: %s"),
                    *GetNameSafe(TargetCharacter),
                    *DamageError);
            }
        }

        // A scored death can close the round synchronously. Do not let the
        // remainder of this queued blast mutate the just-finished world.
        if (!IsLocalMultiplayerProjectileGameplayActive(RequestWorld)) { continue; }
        // RF 0x4BAB5F also skips the type-4 list. Direct clutter/corpse
        // damage remains valid; remote charges and glass still run below.
        if (!bMultiplayerRuntime)
        {
            for (TActorIterator<ARedFactionImportedMeshActor> ClutterIterator(RequestWorld);
                 ClutterIterator && IsLocalMultiplayerProjectileGameplayActive(RequestWorld);
                 ++ClutterIterator)
            {
                ARedFactionImportedMeshActor* TargetClutter = *ClutterIterator;
                if (!IsValid(TargetClutter) ||
                    TargetClutter == RequestEmitter ||
                    !TargetClutter->IsDecodedClutterDamageCandidate())
                {
                    continue;
                }

                const FVector TargetLocation = TargetClutter->GetActorLocation();
                const float DamageAlpha = ResolveRetailExplosionDamageAlpha(
                    FVector::Distance(Request.Origin, TargetLocation),
                    Request.Radius);
                const float ExplosionDamage =
                    Request.Damage * DamageAlpha * SourceDamageScale;
                if (ExplosionDamage < 0.001f)
                {
                    continue;
                }

                FCollisionQueryParams TargetQueryParams = RadialDamageQueryParams;
                TargetQueryParams.AddIgnoredActor(TargetClutter);
                if (IsRetailRadialDamageOccluded(
                        RequestWorld,
                        Request.Origin,
                        TargetLocation,
                        TargetQueryParams))
                {
                    continue;
                }

                FString DamageError;
                if (!TargetClutter->ApplyDecodedWeaponDamage(
                        ExplosionDamage,
                        Request.DamageTypeName,
                        RequestSource,
                        Request.Origin,
                        DamageError))
                {
                    UE_LOG(
                        LogRedFactionWeaponProjectile,
                        Verbose,
                        TEXT("Radial clutter damage was not applied to %s: %s"),
                        *GetNameSafe(TargetClutter),
                        *DamageError);
                }
            }

        }
        if (!IsLocalMultiplayerProjectileGameplayActive(RequestWorld)) { continue; }
        TArray<TPair<TWeakObjectPtr<ARedFactionWeaponProjectileActor>, float>>
            RemoteChargeDamageTargets;
        for (TActorIterator<ARedFactionWeaponProjectileActor> ProjectileIterator(RequestWorld);
             ProjectileIterator && IsLocalMultiplayerProjectileGameplayActive(RequestWorld);
             ++ProjectileIterator)
        {
            ARedFactionWeaponProjectileActor* TargetProjectile = *ProjectileIterator;
            if (!IsValid(TargetProjectile) ||
                TargetProjectile == RequestEmitter ||
                !TargetProjectile->bConfigured ||
                TargetProjectile->bExploded ||
                !TargetProjectile->bRemoteCharge)
            {
                continue;
            }

            const FVector TargetLocation = TargetProjectile->GetActorLocation();
            const float DamageAlpha = ResolveRetailExplosionDamageAlpha(
                FVector::Distance(Request.Origin, TargetLocation),
                Request.Radius);
            const float ExplosionDamage =
                Request.Damage * DamageAlpha * SourceDamageScale;
            if (ExplosionDamage < 0.001f)
            {
                continue;
            }

            FCollisionQueryParams TargetQueryParams = RadialDamageQueryParams;
            TargetQueryParams.AddIgnoredActor(TargetProjectile);
            if (IsRetailRadialDamageOccluded(
                    RequestWorld,
                    Request.Origin,
                    TargetLocation,
                    TargetQueryParams))
            {
                continue;
            }
            RemoteChargeDamageTargets.Emplace(TargetProjectile, ExplosionDamage);
        }

        for (const TPair<TWeakObjectPtr<ARedFactionWeaponProjectileActor>, float>& DamageTarget :
             RemoteChargeDamageTargets)
        {
            if (!IsLocalMultiplayerProjectileGameplayActive(RequestWorld)) { break; }
            ARedFactionWeaponProjectileActor* TargetProjectile = DamageTarget.Key.Get();
            if (IsValid(TargetProjectile) && !TargetProjectile->bExploded)
            {
                TargetProjectile->CurrentLife -= DamageTarget.Value;
            }
        }

        // RF blast radius chooses panes to smash. Pane topology remains the
        // authored source face, so this never degenerates into a round cut.
        constexpr int32 MaximumGlassPanesPerRadialEvent = 64;
        for (TActorIterator<ARedFactionImportedLevelActor> LevelIterator(RequestWorld);
             LevelIterator && IsLocalMultiplayerProjectileGameplayActive(RequestWorld);
             ++LevelIterator)
        {
            ARedFactionImportedLevelActor* TargetLevel = *LevelIterator;
            if (!IsValid(TargetLevel) ||
                !TargetLevel->bEnableGeomod ||
                !TargetLevel->IsImportedLevelReadyForNetworkGameplay())
            {
                continue;
            }

            FString GlassError;
            TargetLevel->ApplyGlassRadialDamage(
                Request.Origin,
                Request.Radius,
                Request.ImpulseStrength,
                MaximumGlassPanesPerRadialEvent,
                GlassError);
            if (!GlassError.IsEmpty())
            {
                UE_LOG(
                    LogRedFactionWeaponProjectile,
                    Warning,
                    TEXT("Radial glass damage failed on %s: %s"),
                    *GetNameSafe(TargetLevel),
                    *GlassError);
            }
        }
    }
}

void ARedFactionWeaponProjectileActor::Explode(
    const bool bPhysicsContactTerminal)
{
    if (!HasAuthority() || bExploded || !IsLocalMultiplayerProjectileGameplayActive(GetWorld()))
    {
        return;
    }
    if (!IsBoundLevelGenerationCurrent())
    {
        Destroy();
        return;
    }
    bExploded = true;
    PublishImpactPresentationSnapshot(
        bHasWorldImpact && !bContactPresentationPublished,
        true,
        bPhysicsContactTerminal);

    if (ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get())
    {
        FString Error;
        // Of a contact long past (a charge that stuck, a grenade that bounced)
        // the snapshot no longer carries the place.
        const FVector GeomodImpactOrigin = ImpactPresentationSnapshot.bPresentContact
            ? ImpactPresentationSnapshot.ContactLocation
            : GetActorLocation();
        if (!bHasWorldImpact || !bHasAuthoritativeGeomodImpactIdentity)
        {
            RefreshGeomodSpatialIdentity(GeomodImpactOrigin);
        }
        FRedFactionGeomodImpactIdentity GeomodImpactIdentity;
        GeomodImpactIdentity.SourceRoomId = GeomodImpactSourceRoomId;
        GeomodImpactIdentity.SourceRoomIndex = GeomodImpactSourceRoomIndex;
        GeomodImpactIdentity.SurfaceTextureName =
            GeomodImpactSurfaceTextureName;
        GeomodImpactIdentity.bOriginalWorldSurface =
            bGeomodImpactOriginalWorldSurface;
        GeomodImpactIdentity.bAuthoritative =
            bHasAuthoritativeGeomodImpactIdentity;
        if (ImportedLevelActor->bEnableGeomod &&
            !bLiquidWorldImpact &&
            !bGlassWorldImpact &&
            RedFactionWeaponGeomod::ApplyImpact(
                ImportedLevelActor,
                GeomodMode,
                GeomodRadius,
                GeomodTunnelStepDistance,
                GeomodTunnelMaxSteps,
                ImpulseStrength,
                GeomodImpactOrigin,
                LaunchDirection,
                Error,
                &GeomodImpactIdentity,
                Cast<ARedFactionBrowserCharacter>(GetOwner())) ==
                ERedFactionWeaponGeomodApplyResult::Rejected)
        {
            UE_LOG(
                LogRedFactionWeaponProjectile,
                Warning,
                TEXT("Projectile geomod failed on %s: %s"),
                *GetNameSafe(ImportedLevelActor),
                *Error);
        }
    }

    if (UWorld* World = GetWorld();
        World && DamageRadius > 0.0f && BaseDamage > 0.0f)
    {
        ApplyDecodedRadialDamage(
            World,
            this,
            GetOwner(),
            GetActorLocation(),
            DamageRadius,
            BaseDamage,
            DamageTypeName,
            AIDamageScale,
            ImpulseStrength);
    }

    // PublishImpactPresentationSnapshot leaves this hidden, collision-free,
    // and alive for a bounded replication window. The authoritative lifespan
    // destroys it after clients have had an opportunity to consume the state.
}

bool ARedFactionWeaponProjectileActor::GetPendingTimedBlast(FVector& OutOrigin, float& OutRadius) const
{
    OutOrigin = GetActorLocation();
    OutRadius = DamageRadius;
    return HasAuthority() && !IsActorBeingDestroyed() && bConfigured && !bExploded && !bExplodesOnImpact &&
        FMath::IsFinite(DamageRadius) && DamageRadius > 100.0f && BaseDamage > 0.0f && !OutOrigin.ContainsNaN();
}

bool ARedFactionWeaponProjectileActor::IsBlastOccluded(UWorld* World, const FVector& Origin,
    const FVector& TargetLocation, const FCollisionQueryParams& Query)
{
    return IsRetailRadialDamageOccluded(World, Origin, TargetLocation, Query);
}

void ARedFactionWeaponProjectileActor::BindParticleEmitterParentMovement()
{
    if (!CollisionSphereComponent || ParticleEmitterParentTransformUpdatedHandle.IsValid())
    {
        return;
    }
    // Actor Tick intentionally precedes ProjectileMovementComponent. Observe
    // the root's committed transforms as well, so the emitter room is current
    // after movement, replicated correction, attachment or a sticky contact.
    ParticleEmitterParentTransformUpdatedHandle =
        CollisionSphereComponent->TransformUpdated.AddWeakLambda(
            this,
            [this](USceneComponent*, EUpdateTransformFlags, ETeleportType)
            {
                RefreshParticleEmitterParentRoom();
            });
}

void ARedFactionWeaponProjectileActor::ResetParticleEmitterParentRoom()
{
    ParticleEmitterParentLevelActor.Reset();
    ParticleEmitterParentLevelGeneration = 0;
    ParticleEmitterParentPublicationEpoch = 0;
    ParticleEmitterParentRoomIndex = INDEX_NONE;
    ParticleEmitterParentPreviousWorldPosition = FVector::ZeroVector;
    bHasParticleEmitterParentPreviousPosition = false;
}

void ARedFactionWeaponProjectileActor::RefreshParticleEmitterParentRoom()
{
    if (bRefreshingParticleEmitterParentRoom)
    {
        return;
    }
    TGuardValue<bool> RefreshGuard(bRefreshingParticleEmitterParentRoom, true);
    ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    if (!bConfigured || bExploded || IsActorBeingDestroyed() ||
        !IsBoundLevelGenerationCurrent() ||
        !ImportedLevelActor->IsImportedRuntimeGeometryPublished())
    {
        ResetParticleEmitterParentRoom();
        return;
    }

    const FVector WorldPosition = GetActorLocation();
    if (WorldPosition.ContainsNaN())
    {
        ResetParticleEmitterParentRoom();
        return;
    }
    const bool bNewBinding =
        !bHasParticleEmitterParentPreviousPosition ||
        ParticleEmitterParentLevelActor.Get() != ImportedLevelActor ||
        ParticleEmitterParentLevelGeneration != BoundLevelGeneration ||
        ParticleEmitterParentPublicationEpoch !=
            ImportedLevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    if (bNewBinding)
    {
        ResetParticleEmitterParentRoom();
        ParticleEmitterParentLevelActor = ImportedLevelActor;
        ParticleEmitterParentLevelGeneration = BoundLevelGeneration;
        ParticleEmitterParentPublicationEpoch =
            ImportedLevelActor->GetImportedRuntimeGeometryPublicationEpoch();
        ParticleEmitterParentPreviousWorldPosition = WorldPosition;
        bHasParticleEmitterParentPreviousPosition = true;
    }

    // UE supplies the motion in this adapter; the finite retained RF room
    // classifier/transition owns the spatial decision (native 0x517060).
    // An unavailable query leaves room NONE, never an AABB/physics fallback.
    int32 ResolvedRoom = INDEX_NONE;
    if (bNewBinding || ParticleEmitterParentRoomIndex == INDEX_NONE)
    {
        if (ImportedLevelActor->FindImportedGeometryRoom(WorldPosition, ResolvedRoom))
        {
            ParticleEmitterParentRoomIndex = ResolvedRoom;
        }
        else
        {
            ParticleEmitterParentRoomIndex = INDEX_NONE;
        }
    }
    else if (WorldPosition != ParticleEmitterParentPreviousWorldPosition)
    {
        if (ImportedLevelActor->ResolveImportedGeometryRoom(
                ParticleEmitterParentRoomIndex,
                ParticleEmitterParentPreviousWorldPosition,
                WorldPosition,
                ResolvedRoom))
        {
            ParticleEmitterParentRoomIndex = ResolvedRoom;
        }
        else
        {
            ParticleEmitterParentRoomIndex = INDEX_NONE;
        }
    }
    if (IsActorBeingDestroyed() || bExploded ||
        LevelActor.Get() != ImportedLevelActor ||
        ParticleEmitterParentLevelGeneration != BoundLevelGeneration ||
        !IsBoundLevelGenerationCurrent() ||
        !ImportedLevelActor->IsImportedRuntimeGeometryPublished() ||
        ParticleEmitterParentPublicationEpoch !=
            ImportedLevelActor->GetImportedRuntimeGeometryPublicationEpoch())
    {
        ResetParticleEmitterParentRoom();
        return;
    }
    ParticleEmitterParentPreviousWorldPosition = WorldPosition;
}

bool ARedFactionWeaponProjectileActor::GetParticleEmitterParentFrame(
    FTransform& OutNativeFrame, int32& OutRoomIndex) const
{
    OutNativeFrame = FTransform::Identity;
    OutRoomIndex = INDEX_NONE;
    const ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    if (!bConfigured || bExploded || IsActorBeingDestroyed() ||
        !bHasParticleEmitterParentPreviousPosition ||
        ParticleEmitterParentLevelActor.Get() != LevelActor.Get() ||
        ParticleEmitterParentLevelGeneration != BoundLevelGeneration ||
        !IsBoundLevelGenerationCurrent() ||
        !ImportedLevelActor->IsImportedRuntimeGeometryPublished() ||
        ParticleEmitterParentPublicationEpoch !=
            ImportedLevelActor->GetImportedRuntimeGeometryPublicationEpoch())
    {
        return false;
    }
    const FVector WorldPosition = GetActorLocation();
    const FQuat ActorOrientation = GetActorQuat();
    if (WorldPosition.ContainsNaN() || ActorOrientation.ContainsNaN() ||
        !ActorOrientation.IsNormalized())
    {
        return false;
    }
    // C(RF)=(x,-z,y): native +Z forward becomes local UE -Y. The fixed
    // local yaw maps that to actor +X, +X right to actor +Y and +Z up to
    // actor +Z. Use the common actor orientation, never velocity or the
    // projectile visual component's independent mesh-axis correction.
    const FQuat NativeAxes = FRotator(0.0, 90.0, 0.0).Quaternion();
    OutNativeFrame = FTransform(
        ActorOrientation * NativeAxes, WorldPosition, FVector::OneVector);
    OutRoomIndex = ParticleEmitterParentRoomIndex;
    return true;
}

bool ARedFactionWeaponProjectileActor::RefreshGeomodSpatialIdentity(
    const FVector& WorldPosition)
{
    if (GeomodMode == ERedFactionWeaponGeomodMode::None)
    {
        return false;
    }

    ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    FRedFactionGeomodImpactIdentity SpatialIdentity;
    if (!IsValid(ImportedLevelActor) ||
        !RedFactionWeaponGeomod::ResolveSpatialIdentity(
            ImportedLevelActor,
            WorldPosition,
            SpatialIdentity))
    {
        return false;
    }

    GeomodImpactSourceRoomId = SpatialIdentity.SourceRoomId;
    GeomodImpactSourceRoomIndex = SpatialIdentity.SourceRoomIndex;
    bHasAuthoritativeGeomodImpactIdentity = true;
    return true;
}

bool ARedFactionWeaponProjectileActor::IsBoundLevelGenerationCurrent() const
{
    const ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    return IsProjectileLevelGenerationCurrent(
        IsValid(ImportedLevelActor),
        ImportedLevelActor &&
            ImportedLevelActor->IsImportedLevelReadyForNetworkGameplay(),
        BoundLevelGeneration,
        ImportedLevelActor
            ? ImportedLevelActor->GetImportedLevelGeneration()
            : 0);
}

bool ARedFactionWeaponProjectileActor::HasResolvedLevelGenerationMismatch() const
{
    const ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
    return IsValid(ImportedLevelActor) &&
        ImportedLevelActor->IsImportedLevelReadyForNetworkGameplay() &&
        IsProjectileLevelGenerationStale(
            BoundLevelGeneration,
            ImportedLevelActor->GetImportedLevelGeneration());
}
