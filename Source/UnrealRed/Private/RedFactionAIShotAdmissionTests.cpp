#include "RedFactionAIController.h"
#include "RedFactionAIShotPlan.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCombatMath.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AISense_Sight.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIShotAdmissionRuntimeTest,
    "UnrealRed.AI.Alt.ShotAdmissionRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIShotAdmissionRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ShotAdmissionRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedShotWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedShotWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("Shot admission world initialization failed.") : Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    auto* Shooter = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Ally = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Shooter || !Target || !Ally || !Controller || !Player || !Level)
    {
        AddError(TEXT("Shot admission actors failed to spawn."));
        return false;
    }
    Level->bEnableGeomod = false;
    // Only a body that began play is registered as a damage recipient.
    Target->DispatchBeginPlay();
    for (auto* Character : {Shooter, Target, Ally})
    {
        Character->bLifeInitialized = true;
        Character->CurrentLife = Character->MaximumLife = 10000;
        Character->CurrentArmor = 0;
        Character->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Character->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Character->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Character->SetActorTickEnabled(false);
        Character->GetCharacterMovement()->SetComponentTickEnabled(false);
        Character->GetCharacterMovement()->Velocity = FVector::ZeroVector;
    }
    Shooter->SetActorLocation(FVector(0, 0, 96));
    Target->SetActorLocation(FVector(2000, 0, 96));
    Ally->SetActorLocation(FVector(0, 5000, 96));
    Ally->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Ally->bPreviewEnemy = true;
    Shooter->bPreviewEnemy = true;
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;
    Shooter->PreviewEnemyLevelActor = Level;
    Controller->Possess(Shooter);
    Controller->DispatchBeginPlay();
    Controller->SetActorTickEnabled(false);
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    auto* Perception = const_cast<UAIPerceptionComponent*>(Controller->GetRedFactionPerceptionComponent());
    FVector AimPoint = Target->GetActorLocation() + FVector(0, 0, 46);
    const auto Observe = [&]()
    {
        Perception->RegisterStimulus(Target, FAIStimulus(*GetDefault<UAISense_Sight>(), 1.0f,
            Target->GetActorLocation(), Shooter->GetActorLocation()));
        Perception->ProcessStimuli();
        Shooter->UpdatePreviewEnemyCombatTarget(Target, AimPoint,
            ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    };
    Observe();
    const auto Acquire = [&](const TCHAR* Name, const int32 Count) -> int32
    {
        if (!Shooter->AcquireWeaponInternal(Name, FString(), FString(), Count, false, false, Error))
        {
            AddError(Error);
            return INDEX_NONE;
        }
        return Shooter->FindOwnedWeaponIndexByName(Name);
    };
    const int32 Rifle = Acquire(TEXT("Assault Rifle"), 100);
    const int32 Rail = Acquire(TEXT("rail_gun"), 10);
    const int32 Shotgun = Acquire(TEXT("Shotgun"), 50);
    if (Rifle == INDEX_NONE || Rail == INDEX_NONE || Shotgun == INDEX_NONE) { return false; }
    const auto Select = [&](const int32 Index, const bool bBurst)
    {
        Shooter->CancelEquippedWeaponReload();
        Shooter->ClearPreviewEnemyWeaponBurst();
        Shooter->EquippedWeaponIndex = Index;
        Shooter->EquippedWeaponName = Shooter->OwnedWeapons[Index].WeaponName;
        Shooter->EquippedWeaponResolvedMeshFileName.Reset();
        Shooter->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
        Shooter->EquippedWeaponBindTransforms.Reset();
        Shooter->EquippedWeaponCurrentTransforms.Reset();
        Shooter->EquippedWeaponMeshComponent->ClearAllMeshSections();
        Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Shooter->bPreviewEnemyWeaponReady = true;
        Shooter->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
        Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
        Shooter->PreviewEnemyCombatWeaponThinkSeconds = 1000;
        Shooter->PreviewEnemyCombatTargetThinkSeconds = 1000;
        Shooter->PreviewEnemyCombatStrafeSeconds = 1000;
        Shooter->PreviewEnemyRetargetSeconds = 1000;
        Shooter->PreviewEnemyInterestRetargetSeconds = 1000;
        Shooter->PreviewEnemyActionThinkSeconds = 1000;
        Shooter->NextPrimaryFireAllowedTimeSeconds = 0;
        Shooter->NextAltFireAllowedTimeSeconds = 1000;
        Shooter->DamageFlinchActionLockSeconds = 0;
        Shooter->SetActorRotation(FRotator::ZeroRotator);
        if (bBurst)
        {
            Shooter->bPreviewEnemyWeaponBurstActive = true;
            Shooter->bPreviewEnemyWeaponBurstAltMode = false;
            Shooter->PreviewEnemyBurstRoundsRemaining = 2;
            Shooter->ActivePreviewEnemyBurstWeaponName = Shooter->EquippedWeaponName;
        }
    };
    Select(Rifle, true);
    FRedFactionWeaponRuntimeProfile RifleProfile;
    Shooter->GetEquippedWeaponRuntimeProfile(false, RifleProfile);
    TestEqual(TEXT("The actual rifle retains its authored primary AI spread"), RifleProfile.AISpreadDegrees, 2.0f);
    TestTrue(TEXT("The actual rifle primary remains a burst"), RifleProfile.bPrimaryBurstFire);
    const FVector Origin = Shooter->ResolveAltAIWeaponFireOrigin(RifleProfile, false);
    TestTrue(TEXT("The rifle uses the explicit absent-muzzle fallback"), Origin.Equals(Shooter->GetActorLocation() + FVector(0, 0, 46), 0.0));
    FVector CenterDirection = (AimPoint - Origin).GetSafeNormal();
    int32 RifleSeed = INDEX_NONE;
    FVector RifleDirection;
    for (int32 Seed = 1; Seed <= 4096; ++Seed)
    {
        FMath::RandInit(Seed);
        const FVector Direction = RedFactionCombat::SampleSpreadDirection(CenterDirection, RifleProfile.AISpreadDegrees);
        if (Direction.X > 0.9 && FMath::Abs(Direction.Y * (1800.0 / Direction.X)) > 58.0)
        {
            RifleSeed = Seed;
            RifleDirection = Direction;
            break;
        }
    }
    if (!TestTrue(TEXT("Real rifle spread supplies a reproducible shot outside the nominal ally corridor"), RifleSeed != INDEX_NONE)) { return false; }
    const FVector AllyPoint = Origin + RifleDirection * (1800.0 / RifleDirection.X);
    Ally->SetActorLocation(AllyPoint - FVector(0, 0, 40));
    // The player-owned hit component makes an accepted exact direction
    // discriminating: resampling after NotifyPrimaryFire would miss this box.
    auto* TargetHitBox = NewObject<UBoxComponent>(Target);
    Target->AddInstanceComponent(TargetHitBox);
    TargetHitBox->SetupAttachment(Target->GetRootComponent());
    TargetHitBox->SetBoxExtent(FVector(2, 2, 2));
    TargetHitBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    TargetHitBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    TargetHitBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    TargetHitBox->SetCanEverAffectNavigation(false);
    TargetHitBox->RegisterComponent();
    TargetHitBox->SetWorldLocation(Origin + RifleDirection * (1950.0 / RifleDirection.X));
    TestFalse(TEXT("The nominal unspread rifle clearance misses the off-axis ally"), Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, RifleProfile, false));
    FCollisionQueryParams Query(TEXT("ShotAdmissionRuntime"), true, Shooter);
    FHitResult SampleHit;
    TestTrue(TEXT("The actual sampled rifle trace hits that ally first"),
        RedFactionWeaponTrace::TraceWeaponShot(World, Origin, Origin + RifleDirection * 20000,
            RifleProfile, Query, SampleHit) && SampleHit.GetActor() == Ally);
    FRedFactionAltAIShotPlan RejectedPlan;
    FMath::RandInit(RifleSeed);
    TestFalse(TEXT("Prepared rifle admission rejects the executed ally contact"), Shooter->TryPrepareAltAIWeaponShotPlan(
        Target, AimPoint, FVector::ZeroVector, RifleProfile, false, RejectedPlan));
    TestTrue(TEXT("A rejected event exposes no partial shot plan"), RejectedPlan.Shots.IsEmpty());
    const int32 RifleAmmo = Shooter->OwnedWeapons[Rifle].LoadedAmmo;
    const double RifleCooldown = Shooter->NextPrimaryFireAllowedTimeSeconds;
    const float AllyLife = Ally->CurrentLife;
    const float TargetLife = Target->CurrentLife;
    FMath::RandInit(RifleSeed);
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("Rejected actual combat preserves rifle ammunition"), Shooter->OwnedWeapons[Rifle].LoadedAmmo, RifleAmmo);
    TestEqual(TEXT("Rejected actual combat preserves the weapon cooldown"), Shooter->NextPrimaryFireAllowedTimeSeconds, RifleCooldown);
    TestTrue(TEXT("Rejected actual combat retains the active burst and remaining round count"),
        Shooter->bPreviewEnemyWeaponBurstActive && Shooter->PreviewEnemyBurstRoundsRemaining == 2);
    TestTrue(TEXT("Rejected actual combat never enters the fire presentation action"), Shooter->EquippedWeaponActionRecord.ActionKey.IsEmpty());
    TestEqual(TEXT("Rejected actual combat damages no ally"), Ally->CurrentLife, AllyLife);
    TestEqual(TEXT("Rejected actual combat damages no earlier target"), Target->CurrentLife, TargetLife);

    Ally->SetActorLocation(FVector(0, 5000, 96));
    FRedFactionAltAIShotPlan ClearRiflePlan;
    FMath::RandInit(RifleSeed);
    if (!TestTrue(TEXT("Removing the ally admits the same sampled rifle shot"), Shooter->TryPrepareAltAIWeaponShotPlan(
        Target, AimPoint, FVector::ZeroVector, RifleProfile, false, ClearRiflePlan))) { return false; }
    TestTrue(TEXT("Prepared contacts retain the narrow player-owned hit component"),
        ClearRiflePlan.Shots.Num() == 1 &&
        (ClearRiflePlan.Shots[0].bHasHit ? ClearRiflePlan.Shots[0].Hit.Component.Get() == TargetHitBox :
            ClearRiflePlan.Shots[0].PiercingContacts.ContainsByPredicate([&](const FRedFactionPiercingContact& Contact)
                { return Contact.Hit.Component.Get() == TargetHitBox; })));
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    FMath::RandInit(RifleSeed);
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("A clear actual burst event consumes exactly its stock rifle cost"),
        Shooter->OwnedWeapons[Rifle].LoadedAmmo, RifleAmmo - RifleProfile.PrimaryAmmoCost);
    TestEqual(TEXT("A clear actual event advances the owned burst once"), Shooter->PreviewEnemyBurstRoundsRemaining, 1);
    TestTrue(TEXT("Actual execution uses the admitted narrow hit without rerolling spread"), Target->CurrentLife < TargetLife);
    TestEqual(TEXT("The relocated ally remains unharmed"), Ally->CurrentLife, AllyLife);

    // Rail penetration sees contacts beyond the target, outside the former
    // origin-to-target corridor. Use the unmodified stock penetration profile.
    Select(Rail, false);
    FRedFactionWeaponRuntimeProfile RailProfile;
    Shooter->GetEquippedWeaponRuntimeProfile(false, RailProfile);
    TestTrue(TEXT("The actual rail gun supports deterministic penetrating shots"),
        RailProfile.bPiercing && RailProfile.PiercingPower == 100 && RailProfile.AISpreadDegrees == 0);
    TestTrue(TEXT("Rail selection resets optional muzzle state to the same tested origin"),
        Shooter->ResolveAltAIWeaponFireOrigin(RailProfile, false).Equals(Origin, 0.0));
    TargetHitBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Target->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Ally->SetActorLocation(FVector(2500, 0, 96));
    TestFalse(TEXT("The ally behind the player is outside nominal rail clearance"), Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, RailProfile, false));
    TArray<FRedFactionPiercingContact> RailContacts;
    TestTrue(TEXT("The real stock rail trace resolves a penetration chain"), RedFactionWeaponTrace::TracePiercingShot(
        World, Level, Origin, CenterDirection, 20000, RailProfile, Query, RailContacts));
    TestTrue(TEXT("The penetration chain first hits the target and later reaches the ally"),
        RailContacts.Num() >= 2 && RailContacts[0].HitCharacter == Target &&
        RailContacts.ContainsByPredicate([&](const FRedFactionPiercingContact& Contact) { return Contact.HitCharacter == Ally; }));
    const int32 RailAmmo = Shooter->OwnedWeapons[Rail].LoadedAmmo;
    const float BeforeRailTargetLife = Target->CurrentLife;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("Unsafe secondary penetration rejects the whole rail fire cost"), Shooter->OwnedWeapons[Rail].LoadedAmmo, RailAmmo);
    TestEqual(TEXT("Unsafe secondary penetration causes no initial target damage"), Target->CurrentLife, BeforeRailTargetLife);
    TestEqual(TEXT("Unsafe secondary penetration leaves the ally untouched"), Ally->CurrentLife, AllyLife);
    Ally->SetActorLocation(FVector(0, 5000, 96));
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("A clear penetrating event consumes the stock rail cost"), Shooter->OwnedWeapons[Rail].LoadedAmmo, RailAmmo - RailProfile.PrimaryAmmoCost);
    TestTrue(TEXT("Cached clear penetrating contacts apply actual damage"), Target->CurrentLife < BeforeRailTargetLife);

    // A later unsafe pellet rejects earlier valid contacts before any pellet
    // consumes ammunition or applies damage. Keep the stock shotgun spread.
    Select(Shotgun, false);
    FRedFactionWeaponRuntimeProfile ShotgunProfile;
    Shooter->GetEquippedWeaponRuntimeProfile(false, ShotgunProfile);
    if (!TestTrue(TEXT("Stock shotgun supplies multiple spread pellets"), ShotgunProfile.ProjectileCount >= 2 && ShotgunProfile.AISpreadDegrees > 0)) { return false; }
    TestTrue(TEXT("Shotgun selection resets optional muzzle state to the same tested origin"),
        Shooter->ResolveAltAIWeaponFireOrigin(ShotgunProfile, false).Equals(Origin, 0.0));
    Target->SetActorLocation(FVector(1000, 0, 96));
    AimPoint = Target->GetActorLocation() + FVector(0, 0, 46);
    CenterDirection = (AimPoint - Origin).GetSafeNormal();
    Observe();
    TestTrue(TEXT("The shotgun target is inside its actual authored AI range"),
        FVector::Distance(Shooter->GetActorLocation(), Target->GetActorLocation()) <= ShotgunProfile.AIAttackRange);
    Target->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    TargetHitBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    int32 ShotgunSeed = INDEX_NONE;
    TArray<FVector> PelletDirections;
    for (int32 Seed = 1; Seed <= 4096; ++Seed)
    {
        PelletDirections.Reset();
        FMath::RandInit(Seed);
        for (int32 Pellet = 0; Pellet < ShotgunProfile.ProjectileCount; ++Pellet)
        {
            PelletDirections.Add(RedFactionCombat::SampleSpreadDirection(CenterDirection, ShotgunProfile.AISpreadDegrees));
        }
        const FVector LastPoint = Origin + PelletDirections.Last() * (1800.0 / PelletDirections.Last().X);
        if (FMath::Abs(LastPoint.Y) < 75 || FVector::Dist(LastPoint,
            Origin + PelletDirections[0] * (1800.0 / PelletDirections[0].X)) < 150) { continue; }
        TargetHitBox->SetWorldLocation(Origin + PelletDirections[0] * (1000.0 / PelletDirections[0].X));
        Ally->SetActorLocation(LastPoint - FVector(0, 0, 40));
        FHitResult FirstHit, LastHit;
        if (RedFactionWeaponTrace::TraceWeaponShot(World, Origin, Origin + PelletDirections[0] * 20000,
                ShotgunProfile, Query, FirstHit) && FirstHit.GetActor() == Target &&
            RedFactionWeaponTrace::TraceWeaponShot(World, Origin, Origin + PelletDirections.Last() * 20000,
                ShotgunProfile, Query, LastHit) && LastHit.GetActor() == Ally &&
            !Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, ShotgunProfile, false))
        {
            ShotgunSeed = Seed;
            break;
        }
    }
    if (!TestTrue(TEXT("Actual shotgun traces establish an earlier safe target pellet and a later unsafe ally pellet"), ShotgunSeed != INDEX_NONE)) { return false; }
    const int32 ShotgunAmmo = Shooter->OwnedWeapons[Shotgun].LoadedAmmo;
    const float BeforeShotgunTargetLife = Target->CurrentLife;
    FMath::RandInit(ShotgunSeed);
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("One unsafe pellet rejects the entire stock shotgun fire cost"), Shooter->OwnedWeapons[Shotgun].LoadedAmmo, ShotgunAmmo);
    TestEqual(TEXT("An earlier safe pellet cannot damage its target before the whole event is admitted"), Target->CurrentLife, BeforeShotgunTargetLife);
    TestEqual(TEXT("The later unsafe pellet cannot damage the ally"), Ally->CurrentLife, AllyLife);
    TestTrue(TEXT("Rejected multi-pellet combat never starts a fire presentation"), Shooter->EquippedWeaponActionRecord.ActionKey.IsEmpty());
    Ally->SetActorLocation(FVector(0, 5000, 96));
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    FMath::RandInit(ShotgunSeed);
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("The same clear pellet set consumes one actual shotgun event"), Shooter->OwnedWeapons[Shotgun].LoadedAmmo, ShotgunAmmo - ShotgunProfile.PrimaryAmmoCost);
    TestTrue(TEXT("The admitted earlier pellet executes its cached target contact"), Target->CurrentLife < BeforeShotgunTargetLife);
    Shooter->AIPipeline = ERedFactionAIPipeline::Original;
    FRedFactionAltAIShotPlan OriginalPlan;
    TestFalse(TEXT("Original never enters prepared enhanced shot admission"), Shooter->TryPrepareAltAIWeaponShotPlan(
        Target, AimPoint, FVector::ZeroVector, ShotgunProfile, false, OriginalPlan));
    // Exercise the combat decision owner, not only the direct ammo API: the
    // tactical mode selector previously vetoed the empty weapon before native
    // failed-fire recovery could run.
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;
    const int32 Grenade = Acquire(TEXT("Grenade"), 1);
    if (Grenade == INDEX_NONE) { return false; }
    Select(Grenade, false);
    Shooter->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("12mm handgun");
    Shooter->OwnedWeapons[Grenade].LoadedAmmo = 0;
    Shooter->OwnedWeapons[Grenade].AmmoCount = 0;
    for (auto& Pool : Shooter->WeaponAmmoPoolsByKey) { Pool.Value = 0; }
    Shooter->bPlayerWeaponHolstered = false;
    Shooter->bPreviewEnemyOriginalInitialUnholsterGate = false;
    Shooter->bRetailMissionAIHolsterState = false;
    Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Ally->SetActorLocation(FVector(0, 5000, 96));
    Observe();
    TestTrue(TEXT("The real combat owner recognizes finite-weapon exhaustion"), Shooter->HasExhaustedAIFireWeapon(false));
    const float LifeBeforeRecovery = Target->CurrentLife;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("The tactical combat tick reaches failed-fire recovery before its ammo filter"), Shooter->EquippedWeaponName, FString(TEXT("12mm handgun")));
    TestEqual(TEXT("The recovery tick cannot fire the newly selected weapon"), Target->CurrentLife, LifeBeforeRecovery);
    const int32 RecoveredHandgun = Shooter->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
    TestEqual(TEXT("Combat recovery selects the granted live inventory record"), Shooter->EquippedWeaponIndex, RecoveredHandgun);
    if (!TestTrue(TEXT("Combat recovery owns its actual replacement"), Shooter->OwnedWeapons.IsValidIndex(RecoveredHandgun))) { return false; }
    TestEqual(TEXT("The recovery tick leaves the new magazine unfired"), Shooter->OwnedWeapons[RecoveredHandgun].LoadedAmmo, 16);
    return !HasAnyErrors();
}
#endif
