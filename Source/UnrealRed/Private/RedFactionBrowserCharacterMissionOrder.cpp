#include "RedFactionBrowserCharacter.h"
#include "RedFactionVehicleActor.h"

#include "AIController.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionAIController.h"
#include "RedFactionCombatMath.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionWeaponGeomod.h"
#include "RedFactionWeaponImpactRouting.h"
#include "RedFactionWeaponParticleFxActor.h"
#include "RedFactionWeaponProjectileActor.h"
#include "RedFactionWeaponTrace.h"

namespace RedFactionMissionOrderPrivate
{
    // The same heights as in the ordinary enemy combat.
    constexpr float WeaponHeightCentimeters = 46.0f;
    constexpr float EyeHeightCentimeters = 54.0f;
    constexpr float ArrivalAtActorCentimeters = 250.0f;
    constexpr float ArrivalAtPointCentimeters = 110.0f;
    constexpr float ShotRangeCentimeters = 20000.0f;
    constexpr float AttackApproachCentimeters = 2500.0f;
    constexpr float SkipBlockedPointSeconds = 4.0f;
    constexpr float WeaponDrawSeconds = 0.6f;
}

void FRedFactionMissionOrder::SelectNextPoint()
{
    ClosestDistance = TNumericLimits<float>::Max();
    BlockedSeconds = 0.0f;
    const int32 Last = Points.Num() - 1;
    if (Last < 0) { Kind = ERedFactionMissionOrder::None; return; }
    switch (Method)
    {
    case ERedFactionWaypointMethod::Loop:
        PointIndex = PointIndex >= Last ? 0 : PointIndex + 1;
        break;
    case ERedFactionWaypointMethod::PingPong:
        if (PointIndex + PointStep < 0 || PointIndex + PointStep > Last) PointStep = -PointStep;
        PointIndex = FMath::Clamp(PointIndex + PointStep, 0, Last);
        break;
    case ERedFactionWaypointMethod::Wander:
        // Any other point of the list.
        if (Last > 0) PointIndex = (PointIndex + FMath::RandRange(1, Last)) % Points.Num();
        break;
    default:
        if (++PointIndex > Last) Kind = ERedFactionMissionOrder::None;
        break;
    }
}

bool ARedFactionBrowserCharacter::ReceiveSecurityCameraAlert(APawn* Target)
{
    if (!HasAuthority() || !bPreviewEnemy || !IsValid(Target) || IsCombatDead() || IsMissionInactive() ||
        bPreviewEnemyHasCombatTarget || !IsHostileToPlayersByFaction()) return false;
    if (AIPipeline == ERedFactionAIPipeline::Unreal)
    {
        auto* Mind = Cast<ARedFactionAIController>(GetController());
        return Mind && Mind->ReceiveSecurityCameraAlert(Target);
    }
    return UpdatePreviewEnemyCombatTarget(Target, Target->GetActorLocation(),
        EPreviewEnemyCombatTargetObservation::Scripted, true) == EPreviewEnemyCombatTargetUpdate::Committed;
}

void ARedFactionBrowserCharacter::GiveMissionOrder(FRedFactionMissionOrder&& Order)
{
    if (!HasAuthority() || !bPreviewEnemy || IsCombatDead()) return;
    // Somebody at a wheel gets out first.
    if (ARedFactionVehicleActor* Seat = SeatVehicle.Get())
    {
        Seat->SetDriverLeft(true);
        Seat->SetDriver(nullptr);
    }
    ClearMissionOrder();
    // The order replaces the current mode, including a Goto that is still under
    // way. An attack only names a target.
    if (Order.Kind != ERedFactionMissionOrder::Attack || bPreviewEnemyOriginalGotoActive) ApplyOriginalAISetMode(2);
    if (!IsValid(this) || IsCombatDead()) return;
    bPreviewEnemyOriginalGotoActive = false;
    ClearOriginalAIScriptedAnimationContext();
    if (Order.Kind == ERedFactionMissionOrder::Waypoints && !Order.Points.IsEmpty())
    {
        Order.PointIndex = FMath::Clamp(Order.PointIndex, 0, Order.Points.Num() - 1);
    }
    MissionOrder = MoveTemp(Order);
}

void ARedFactionBrowserCharacter::StartAuthoredRoute(FRedFactionMissionOrder&& Order)
{
    if (!HasAuthority() || !bPreviewEnemy || IsCombatDead() || MissionOrder.IsActive() || Order.Points.IsEmpty()) return;
    // It is part of how the character is born, so the mode stays as it was read.
    MissionOrder = MoveTemp(Order);
}

void ARedFactionBrowserCharacter::ClearMissionOrder()
{
    if (!MissionOrder.IsActive()) return;
    MissionOrder = FRedFactionMissionOrder();
    StopMissionOrderMovement();
}

void ARedFactionBrowserCharacter::StopMissionOrderMovement()
{
    bPreviewEnemyHasMoveTarget = false;
    PreviewEnemyPathPoints.Reset();
    PreviewEnemyPathPointIndex = INDEX_NONE;
    PreviewEnemyStuckSeconds = 0.0f;
    if (AAIController* AI = Cast<AAIController>(Controller)) AI->StopMovement();
}

bool ARedFactionBrowserCharacter::HasMissionOrderShot(const AActor* Target, const FVector& AimPoint) const
{
    using namespace RedFactionMissionOrderPrivate;
    const UWorld* World = GetWorld();
    if (!World) return false;
    FHitResult Hit;
    FCollisionQueryParams Params(TEXT("RedFactionMissionOrderSight"), true, this);
    const FVector Eye = GetActorLocation() + FVector(0, 0, EyeHeightCentimeters);
    return !World->LineTraceSingleByChannel(Hit, Eye, AimPoint, ECC_Visibility, Params) ||
        (Target && (Hit.GetActor() == Target || (Hit.GetActor() && Hit.GetActor()->GetOwner() == Target))) ||
        FVector::DistSquared(Hit.ImpactPoint, AimPoint) < FMath::Square(60.0f);
}

bool ARedFactionBrowserCharacter::UpdateMissionOrder(const float DeltaSeconds, FRedFactionMissionOrderStep& OutStep)
{
    using namespace RedFactionMissionOrderPrivate;
    OutStep = FRedFactionMissionOrderStep();
    if (!MissionOrder.IsActive()) return false;
    MissionOrder.AgeSeconds += DeltaSeconds;
    MissionOrder.ShotSeconds = FMath::Max(MissionOrder.ShotSeconds - DeltaSeconds, 0.0f);
    const FVector Here = GetActorLocation();
    AActor* Target = MissionOrder.Target.Get();
    const bool bNamedTarget = !MissionOrder.Target.IsExplicitlyNull();
    const auto* TargetCharacter = Cast<ARedFactionBrowserCharacter>(Target);
    const auto* TargetClutter = Cast<ARedFactionImportedMeshActor>(Target);
    if (bNamedTarget && (!IsValid(Target) || (TargetCharacter && TargetCharacter->IsCombatDead() &&
            MissionOrder.Kind != ERedFactionMissionOrder::LookAt) ||
        (TargetClutter && TargetClutter->IsClutterDestroyed())))
    {
        ClearMissionOrder(); // The victim is gone.
        return false;
    }
    OutStep.LookPoint = Target ? Target->GetActorLocation() : MissionOrder.Location;

    switch (MissionOrder.Kind)
    {
    case ERedFactionMissionOrder::GoToActor:
        OutStep.Destination = OutStep.LookPoint;
        OutStep.bRun = MissionOrder.bRun;
        OutStep.bMove = true;
        if (FVector::Dist2D(Here, OutStep.Destination) <= ArrivalAtActorCentimeters)
        {
            ClearMissionOrder();
            return false;
        }
        return true;

    case ERedFactionMissionOrder::Waypoints:
    {
        const float Distance = FVector::Dist2D(Here, MissionOrder.Points[MissionOrder.PointIndex]);
        // A point that cannot be reached must not hold up the rest of the path.
        MissionOrder.BlockedSeconds = Distance < MissionOrder.ClosestDistance - 10.0f
            ? 0.0f : MissionOrder.BlockedSeconds + DeltaSeconds;
        MissionOrder.ClosestDistance = FMath::Min(MissionOrder.ClosestDistance, Distance);
        if (Distance <= ArrivalAtPointCentimeters || MissionOrder.BlockedSeconds > SkipBlockedPointSeconds)
        {
            MissionOrder.SelectNextPoint();
            StopMissionOrderMovement();
            if (!MissionOrder.IsActive())
            {
                MissionOrder = FRedFactionMissionOrder();
                return false;
            }
        }
        OutStep.Destination = OutStep.LookPoint = MissionOrder.Points[MissionOrder.PointIndex];
        OutStep.bRun = MissionOrder.bRun;
        OutStep.bMove = true;
        return true;
    }

    case ERedFactionMissionOrder::LookAt:
        return true;

    case ERedFactionMissionOrder::ShootAt:
        OutStep.bShoot = true;
        return true;

    case ERedFactionMissionOrder::Attack:
    {
        FRedFactionWeaponRuntimeProfile Profile;
        GetEquippedWeaponRuntimeProfile(false, Profile);
        const bool bMelee = Profile.ImpactMode == ERedFactionWeaponImpactMode::MeleeStrike;
        const float Reach = bMelee ? 170.0f : AttackApproachCentimeters;
        if (FVector::Dist(Here, OutStep.LookPoint) <= Reach && (bMelee || HasMissionOrderShot(Target, OutStep.LookPoint)))
        {
            OutStep.bShoot = true;
            return true;
        }
        OutStep.Destination = OutStep.LookPoint;
        OutStep.bRun = OutStep.bMove = true;
        return true;
    }

    default:
        return false;
    }
}

void ARedFactionBrowserCharacter::TickMissionOrderShot(const FVector& AimPoint)
{
    using namespace RedFactionMissionOrderPrivate;
    if (MissionOrder.ShotSeconds > 0.0f || MissionOrder.AgeSeconds < WeaponDrawSeconds ||
        DamageFlinchActionLockSeconds > KINDA_SMALL_NUMBER || bRetailMissionAIHolsterState) return;
    const FVector Direction = (AimPoint - GetActorLocation()).GetSafeNormal2D();
    if (FVector::DotProduct(GetActorForwardVector().GetSafeNormal2D(), Direction) < 0.9f && !Direction.IsNearlyZero()) return;
    FRedFactionWeaponRuntimeProfile Profile;
    GetEquippedWeaponRuntimeProfile(false, Profile);
    FString Error;
    const bool bFired = TryFireMissionShot(AimPoint, false, Error);
    MissionOrder.ShotSeconds = bFired ? FMath::Max(Profile.PrimaryCooldownSeconds * FMath::FRandRange(1.0f, 1.6f), 0.18f) : 0.75f;
}

void ARedFactionBrowserCharacter::FireMissionShot(const bool bAltFire)
{
    using namespace RedFactionMissionOrderPrivate;
    // One shot at whatever this character was told to face.
    const FVector Eye = GetActorLocation() + FVector(0, 0, WeaponHeightCentimeters);
    FVector AimPoint = Eye + GetActorForwardVector() * 5000.0f;
    if (MissionOrder.Kind == ERedFactionMissionOrder::LookAt)
    {
        const AActor* Target = MissionOrder.Target.Get();
        AimPoint = Target ? Target->GetActorLocation() : MissionOrder.Location;
    }
    FString Error;
    TryFireMissionShot(AimPoint, bAltFire, Error);
    // The handler also drops the current target.
    if (IsValid(this) && !IsCombatDead()) ClearPreviewEnemyCombatTarget();
}

bool ARedFactionBrowserCharacter::TryFireMissionShot(const FVector& AimPoint, const bool bAltFire, FString& OutError)
{
    using namespace RedFactionMissionOrderPrivate;
    UWorld* World = GetWorld();
    if (!World || !HasAuthority() || !bPreviewEnemy || IsCombatDead() || bMissionInactive || AimPoint.ContainsNaN())
    {
        OutError = TEXT("The character cannot fire now.");
        return false;
    }
    FRedFactionWeaponRuntimeProfile Profile;
    if (!ConsumeEquippedWeaponFireCost(bAltFire, &Profile, OutError, false))
    {
        if (OutError.Contains(TEXT("Out of ammo"), ESearchCase::IgnoreCase)) NotifyReload();
        return false;
    }
    NotifyPrimaryFire(bAltFire, false);
    ARedFactionImportedLevelActor* Level = PreviewEnemyLevelActor.Get();
    FTransform Muzzle;
    FString AnchorName;
    const FVector Origin = GetEquippedWeaponFireTransform(bAltFire, Muzzle, AnchorName)
        ? Muzzle.GetLocation() : GetActorLocation() + FVector(0, 0, WeaponHeightCentimeters);
    const FVector Aim = (AimPoint - Origin).GetSafeNormal();
    const float Damage = Profile.Damage * FMath::Max(Profile.AIDamageScale, 0.0f);
    if (Aim.IsNearlyZero()) return true;

    if (Profile.ImpactMode == ERedFactionWeaponImpactMode::TimedExplosiveProjectile)
    {
        FActorSpawnParameters Spawn;
        Spawn.Owner = this;
        Spawn.Instigator = this;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FVector Start = Profile.bSpawnProjectileFromViewpoint
            ? GetActorLocation() + FVector(0, 0, EyeHeightCentimeters) : Origin;
        auto* Projectile = World->SpawnActor<ARedFactionWeaponProjectileActor>(
            ARedFactionWeaponProjectileActor::StaticClass(), Start, (AimPoint - Start).Rotation(), Spawn);
        if (Projectile && !Projectile->ConfigureProjectile(Profile, Level, (AimPoint - Start).GetSafeNormal(), nullptr, OutError))
            Projectile->Destroy();
        return true;
    }

    const bool bMelee = Profile.ImpactMode == ERedFactionWeaponImpactMode::MeleeStrike;
    FCollisionQueryParams Params(TEXT("RedFactionMissionShot"), true, this);
    const int32 Pellets = bMelee ? 1 : FMath::Max(Profile.ProjectileCount, 1);
    for (int32 Pellet = 0; Pellet < Pellets && IsValid(this); ++Pellet)
    {
        const FVector Direction = bMelee ? Aim : RedFactionCombat::SampleSpreadDirection(Aim, Profile.AISpreadDegrees);
        FHitResult Hit;
        if (!RedFactionWeaponTrace::TraceWeaponShot(World, Origin,
                Origin + Direction * (bMelee ? 200.0f : ShotRangeCentimeters), Profile, Params, Hit)) continue;
        AActor* HitActor = Hit.GetActor();
        auto* Character = Cast<ARedFactionBrowserCharacter>(HitActor);
        if (!Character && HitActor) Character = Cast<ARedFactionBrowserCharacter>(HitActor->GetOwner());
        auto* Clutter = Cast<ARedFactionImportedMeshActor>(HitActor);
        const bool bHitLevel = IsValid(Level) && HitActor &&
            (HitActor == Level || Hit.Component.Get() == Level->ProceduralMeshComponent);
        const FString Surface = bHitLevel ? Level->ResolveImpactTextureName(Hit) : FString();
        const bool bLiquid = bHitLevel && RedFactionWeaponImpactRouting::IsLiquidSurfaceTexture(Surface);
        TArray<FString> ClipNames;
        TArray<float> ClipRadii;
        RedFactionWeaponImpactRouting::ResolveImpactVclips(bLiquid, true, Profile.ProjectileCollisionRadius,
            Profile.ImpactVclipNames, Profile.ImpactVclipRadii, ClipNames, ClipRadii);
        PresentWeaponMaterialImpactFoley(Profile.ImpactSoundSetNamesByMaterial, Surface, Character != nullptr, Hit.ImpactPoint);
        PresentImpactVclipFoley(ClipNames, Hit.ImpactPoint);
        FString Error;
        if (!ClipNames.IsEmpty())
        {
            ARedFactionWeaponParticleFxActor::SpawnImpact(this, this, this, Level, Hit.ImpactPoint, ClipNames, ClipRadii,
                Hit.ImpactNormal, Direction, Error, bLiquid, bLiquid ? nullptr : this);
        }
        if (Character && Character != this)
        {
            Character->ApplyDecodedWeaponDamage(Damage, Profile.DamageTypeName, this,
                FRedFactionDecodedDamageContext::DirectImpact(Hit.ImpactPoint, Profile.WeaponName, Direction,
                    Profile.bMultiMeshCollide), Error);
        }
        else if (Clutter && Clutter->GetSourceClutterIndex() != INDEX_NONE)
        {
            Clutter->ApplyDecodedWeaponDamage(Damage, Profile.DamageTypeName, this, Hit.ImpactPoint, Error);
        }
        else if (bHitLevel && !bLiquid && Level->bEnableGeomod)
        {
            FRedFactionGeomodImpactIdentity Identity;
            RedFactionWeaponGeomod::ResolveImpactIdentity(Level, Hit, Identity);
            RedFactionWeaponGeomod::ApplyImpact(Level, Profile.GeomodMode, Profile.GeomodRadius, Profile.StepDistance,
                Profile.MaxSteps, Profile.ImpulseStrength, Hit.ImpactPoint, Direction, Error, &Identity, this);
        }
    }
    return true;
}

// ---- Player effects ----------------------------------------------------------

void ARedFactionBrowserCharacter::ApplyMissionHealth(const float LifeChange, const float ArmorChange)
{
    if (!HasAuthority() || IsCombatDead() || !bLifeInitialized) return;
    // Heal and Armor events also take away. They never kill.
    if (LifeChange != 0.0f) CurrentLife = FMath::Clamp(CurrentLife + LifeChange, FMath::Min(1.0f, CurrentLife), MaximumLife);
    if (ArmorChange != 0.0f && bArmorInitialized) CurrentArmor = FMath::Clamp(CurrentArmor + ArmorChange, 0.0f, MaximumArmor);
    CommitAuthoritativeCombatSnapshot();
}

void ARedFactionBrowserCharacter::StripMissionWeapons()
{
    if (!HasAuthority() || IsCombatDead()) return;
    ResetEquippedWeaponZoom();
    ResetEquippedWeaponScanner();
    StopActiveContinuousWeaponFire(true);
    OwnedWeapons.Reset();
    WeaponAmmoPoolsByKey.Reset();
    ActiveSilencedWeaponKeys.Reset();
    EquippedWeaponIndex = INDEX_NONE;
    EquippedWeaponName.Reset();
    EquippedWeaponResolvedMeshFileName.Reset();
    EquippedWeaponSilencerMeshFileName.Reset();
    EquippedWeaponRuntimeSections.Reset();
    WeaponOriginalShadingBases.Reset();
    EquippedWeaponSilencerRuntimeSections.Reset();
    bHasWeaponVisualPresentationRole = false;
    bHasLastValidFirstPersonWeaponRelativeTransform = false;
    bHasLastValidWorldWeaponRelativeTransform = false;
    bMachinePistolSpecialModeActive = false;
    if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->ClearAllMeshSections();
    if (EquippedWeaponSilencerMeshComponent)
    {
        EquippedWeaponSilencerMeshComponent->ClearAllMeshSections();
        EquippedWeaponSilencerMeshComponent->SetHiddenInGame(true);
    }
    AdvanceDecodedNativeInventoryRevision();
    CommitAuthoritativeCombatSnapshot();
}

void ARedFactionBrowserCharacter::StartMissionCameraShake(const float Amplitude, const float DurationSeconds)
{
    const UWorld* World = GetWorld();
    if (!World || !FMath::IsFinite(Amplitude) || !FMath::IsFinite(DurationSeconds) || Amplitude <= 0.0f || DurationSeconds <= 0.0f) return;
    MissionCameraShakeAmplitude = FMath::Min(Amplitude, 0.99f);
    MissionCameraShakeEndSeconds = World->GetTimeSeconds() + DurationSeconds;
    MissionCameraShakeSampleSeconds = -1.0;
}

FQuat ARedFactionBrowserCharacter::SampleMissionCameraShake(const double NowSeconds)
{
    const double Remaining = MissionCameraShakeEndSeconds - NowSeconds;
    if (MissionCameraShakeAmplitude <= 0.0f || Remaining <= 0.0)
    {
        MissionCameraShakeAmplitude = 0.0f;
        return FQuat::Identity;
    }
    // Each original frame aims the view at a random direction in a cone whose
    // cosine is 1 - amplitude. The cone shrinks by 1/1.666 per frame in the
    // last second. Sample at a fixed rate, so that the frame rate does not
    // change the strength.
    constexpr double SampleInterval = 1.0 / 30.0;
    if (MissionCameraShakeSampleSeconds < 0.0 || NowSeconds - MissionCameraShakeSampleSeconds >= SampleInterval)
    {
        MissionCameraShakeSampleSeconds = NowSeconds;
        const FVector Direction = FMath::VRandCone(FVector::ForwardVector, FMath::Acos(1.0f - MissionCameraShakeAmplitude));
        MissionCameraShakeRotation = FQuat::FindBetweenNormals(FVector::ForwardVector, Direction);
        if (Remaining < 1.0) MissionCameraShakeAmplitude /= 1.666f;
        if (MissionCameraShakeAmplitude < 1.0e-6f) MissionCameraShakeAmplitude = 0.0f;
    }
    return MissionCameraShakeRotation;
}
