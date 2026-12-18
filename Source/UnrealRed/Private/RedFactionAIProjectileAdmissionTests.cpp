#include "RedFactionAIController.h"
#include "RedFactionAIShotPlan.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionWeaponProjectileActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIProjectileAdmissionRuntimeTest,
    "UnrealRed.AI.Alt.ProjectileAdmissionRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIProjectileAdmissionRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Synchronous World::Tick calls do not advance the engine frame counter.
    // Give this private world's registered ticks distinct frames and restore
    // the counter only after the fixture world and its ticks are destroyed.
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ProjectileAdmissionRuntime requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    struct FScopedWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_projectile_admission_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    UWorld* World = Fixture.World;
    if (!TestNotNull(TEXT("Projectile admission owns a real physics world"), World)) { return false; }
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!TestNotNull(TEXT("The fixture owns its install selection"), Install) ||
        !TestTrue(TEXT("Real retail weapon tables are selected"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Shooter = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(0, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(2500, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Shooter || !Target || !Level || !Controller || !Player)
    {
        AddError(TEXT("Projectile admission actors failed to spawn."));
        return false;
    }
    // A coherent committed owner isolates the actual weapon transaction from
    // whole-level import. Physical configuration still checks its generation.
    Level->ImportedLevel.LogicalFileName = TEXT("projectile_admission_fixture.rfl");
    Level->bCreateCollision = false;
    Level->bEnableGeomod = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Shooter->CurrentLife = Shooter->MaximumLife = 100;
    Shooter->bLifeInitialized = true;
    Shooter->bPreviewEnemy = true;
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;
    Shooter->PreviewEnemyLevelActor = Level;
    Shooter->bCharacterVisualLoaded = true;
    Shooter->bPreviewEnemyWeaponReady = true;
    Shooter->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Shooter->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Shooter->PreviewEnemyCombatStrafeSeconds = 1000;
    Shooter->PreviewEnemyInterestRetargetSeconds = 1000;
    Shooter->PreviewEnemyRetargetSeconds = 1000;
    Shooter->PreviewEnemyActionThinkSeconds = 1000;
    Target->CurrentLife = Target->MaximumLife = 100;
    Target->bLifeInitialized = true;
    Target->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    Target->GetCharacterMovement()->Velocity = FVector::ZeroVector;
    Controller->Possess(Shooter);
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    for (AActor* Actor : TArray<AActor*>{Shooter, Target, Controller, Player, Level})
    {
        Actor->SetActorTickEnabled(false);
    }
    Shooter->GetCharacterMovement()->SetComponentTickEnabled(false);
    Target->GetCharacterMovement()->SetComponentTickEnabled(false);
    if (!TestTrue(TEXT("Actual retail rocket receipt succeeds"), Shooter->AcquireWeaponInternal(
            TEXT("Rocket Launcher"), FString(), FString(), 18, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Rocket = Shooter->FindOwnedWeaponIndexByName(TEXT("Rocket Launcher"));
    if (!TestTrue(TEXT("The rocket inventory record exists"), Shooter->OwnedWeapons.IsValidIndex(Rocket))) { return false; }
    Shooter->EquippedWeaponIndex = Rocket;
    Shooter->EquippedWeaponName = TEXT("Rocket Launcher");
    Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Shooter->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
    Shooter->EquippedWeaponBindTransforms.Reset();
    Shooter->EquippedWeaponCurrentTransforms.Reset();
    Shooter->NextPrimaryFireAllowedTimeSeconds = 0;
    Shooter->NextAltFireAllowedTimeSeconds = 1000;
    FRedFactionWeaponRuntimeProfile Profile;
    Shooter->GetEquippedWeaponRuntimeProfile(false, Profile);
    TestEqual(TEXT("Retail rocket is a physical projectile"), Profile.ImpactMode,
        ERedFactionWeaponImpactMode::TimedExplosiveProjectile);
    TestEqual(TEXT("Retail rocket keeps its six-round clip"), Profile.ClipSize, 6);
    TestEqual(TEXT("Retail rocket primary cost remains one round"), Profile.PrimaryAmmoCost, 1);
    TestEqual(TEXT("Retail rocket uses nonzero authored AI spread"), Profile.AISpreadDegrees, 1.0f);
    TestEqual(TEXT("Retail rocket retains 2000 cm/s launch speed"), Profile.ProjectileSpeed, 2000.0f);
    TestTrue(TEXT("Retail rocket retains its 5.1 cm collision radius"),
        FMath::IsNearlyEqual(Profile.ProjectileCollisionRadius, 5.1f, 0.0001f));
    TestFalse(TEXT("This fixture does not exercise gravity compensation"), Profile.bProjectileUsesGravity);
    TestTrue(TEXT("Retail rocket collides with world geometry"), Profile.bProjectileCollidesWithWorld);
    TestTrue(TEXT("Retail rocket contact is terminal"), Profile.bProjectileExplodesOnImpact);
    const FVector Origin = Shooter->ResolveAltAIWeaponFireOrigin(Profile, false);
    const FVector AimPoint = Target->GetActorLocation() + FVector(0, 0, 46);
    TestTrue(TEXT("The real missing-muzzle fallback is used"), Origin.Equals(FVector(0, 0, 142), 0.001));
    auto* Perception = const_cast<UAIPerceptionComponent*>(Controller->GetRedFactionPerceptionComponent());
    if (!TestNotNull(TEXT("The shooter has a real sight listener"), Perception)) { return false; }
    Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    Perception->RegisterStimulus(Target, FAIStimulus(*GetDefault<UAISense_Sight>(), 1.0f,
        Target->GetActorLocation(), Shooter->GetActorLocation(), FAIStimulus::SensingSucceeded));
    Perception->ProcessStimuli();
    Shooter->UpdatePreviewEnemyCombatTarget(Target, AimPoint,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);

    auto* Blocker = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("The physical-only obstacle spawns"), Blocker)) { return false; }
    auto* Box = NewObject<UBoxComponent>(Blocker);
    Blocker->SetRootComponent(Box);
    Blocker->AddInstanceComponent(Box);
    Box->SetBoxExtent(FVector(8, 8, 8));
    Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    Box->SetCollisionResponseToAllChannels(ECR_Ignore);
    Box->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
    Box->SetCanEverAffectNavigation(false);
    Box->RegisterComponent();
    Blocker->SetActorLocation(Origin + FVector(150, 0, 0));
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionProjectileAdmissionFixture), false, Shooter);
    FHitResult Contact;
    TestFalse(TEXT("Visibility cannot see the physical obstacle"), World->SweepSingleByChannel(
        Contact, Origin, AimPoint, FQuat::Identity, ECC_Visibility,
        FCollisionShape::MakeSphere(Profile.ProjectileCollisionRadius), Query));
    TestTrue(TEXT("The physical WorldDynamic sweep sees the real obstacle"), World->SweepSingleByChannel(
        Contact, Origin, AimPoint, FQuat::Identity, ECC_WorldDynamic,
        FCollisionShape::MakeSphere(Profile.ProjectileCollisionRadius), Query));
    TestTrue(TEXT("The response-matched admission rejects the obstacle"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    FRedFactionAltAIShotPlan BlockedPlan;
    TestFalse(TEXT("The real physical shot cannot prepare through that obstacle"),
        Shooter->TryPrepareAltAIWeaponShotPlan(Target, AimPoint, FVector::ZeroVector, Profile, false, BlockedPlan));
    TestTrue(TEXT("Rejected preparation publishes no partial direction or origin"),
        BlockedPlan.Shots.IsEmpty() && BlockedPlan.Origin.IsZero());
    const int32 LoadedBefore = Shooter->OwnedWeapons[Rocket].LoadedAmmo;
    const int32 ReserveBefore = Shooter->OwnedWeapons[Rocket].AmmoCount;
    TestEqual(TEXT("Actual receipt has loaded the full retail clip"), LoadedBefore, 6);
    const auto CountProjectiles = [World, Shooter]()
    {
        int32 Count = 0;
        for (TActorIterator<ARedFactionWeaponProjectileActor> It(World); It; ++It)
        {
            if (It->GetOwner() == Shooter && !It->IsActorBeingDestroyed()) { ++Count; }
        }
        return Count;
    };
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    Shooter->GetCharacterMovement()->SetComponentTickEnabled(false);
    TestEqual(TEXT("Physical veto does not consume loaded ammo"), Shooter->OwnedWeapons[Rocket].LoadedAmmo, LoadedBefore);
    TestEqual(TEXT("Physical veto does not consume reserve ammo"), Shooter->OwnedWeapons[Rocket].AmmoCount, ReserveBefore);
    TestEqual(TEXT("Physical veto does not arm primary cooldown"), Shooter->NextPrimaryFireAllowedTimeSeconds, 0.0);
    TestEqual(TEXT("Physical veto preserves alternate cooldown"), Shooter->NextAltFireAllowedTimeSeconds, 1000.0);
    TestFalse(TEXT("Physical veto does not create a burst session"), Shooter->bPreviewEnemyWeaponBurstActive);
    TestFalse(TEXT("Physical veto does not create a continuous session"), Shooter->bContinuousWeaponFireActive);
    TestEqual(TEXT("Physical veto does not create a projectile"), CountProjectiles(), 0);
    TestEqual(TEXT("Physical veto leaves target health untouched"), Target->CurrentLife, 100.0f);

    Box->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Ignore);
    TestFalse(TEXT("An obstacle ignoring the projectile channel does not veto"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    Box->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
    Box->SetCollisionObjectType(ECC_WorldStatic);
    TestTrue(TEXT("The ordinary profile blocks a physical WorldStatic obstacle"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    FRedFactionWeaponRuntimeProfile NoWorldCollisionProfile = Profile;
    NoWorldCollisionProfile.bProjectileCollidesWithWorld = false;
    TestFalse(TEXT("A profile ignoring WorldStatic is not rejected by that physical response"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, NoWorldCollisionProfile, false));
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    TestTrue(TEXT("Ignoring WorldStatic still blocks WorldDynamic contacts"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, NoWorldCollisionProfile, false));

    // Each query retains its blocking decision. An allowed target-owned
    // visibility proxy must not hide a later, physically blocking wall.
    auto* TargetProxy = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("The target-owned visibility proxy spawns"), TargetProxy)) { return false; }
    TargetProxy->SetOwner(Target);
    auto* ProxyBox = NewObject<UBoxComponent>(TargetProxy);
    TargetProxy->SetRootComponent(ProxyBox);
    TargetProxy->AddInstanceComponent(ProxyBox);
    ProxyBox->SetBoxExtent(FVector(8, 8, 8));
    ProxyBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ProxyBox->SetCollisionObjectType(ECC_WorldDynamic);
    ProxyBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    ProxyBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    ProxyBox->SetCanEverAffectNavigation(false);
    ProxyBox->RegisterComponent();
    TargetProxy->SetActorLocation(Origin + FVector(800, 0, 0));
    Blocker->SetActorLocation(Origin + FVector(1000, 0, 0));
    TestTrue(TEXT("Visibility first hits the allowed target-owned proxy"), World->SweepSingleByChannel(
        Contact, Origin, AimPoint, FQuat::Identity, ECC_Visibility,
        FCollisionShape::MakeSphere(Profile.ProjectileCollisionRadius), Query) && Contact.GetActor() == TargetProxy);
    Box->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Ignore);
    TestFalse(TEXT("The distant target-owned visibility proxy alone is allowed"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    Box->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
    TestTrue(TEXT("An earlier allowed visibility hit cannot hide the physical wall"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    TargetProxy->Destroy();

    Blocker->SetActorLocation(Origin + FVector(150, 500, 0));
    bool bAltFire = true;
    if (!TestTrue(TEXT("A clear real rocket primary mode is admitted"),
            Shooter->TrySelectAltAICombatFireMode(Target, 2500, bAltFire))) { return false; }
    TestFalse(TEXT("The unsupported lock alternate is not selected"), bAltFire);
    // The global FRand stream is used by production spread (not SRand). Set
    // the same seed immediately before each synchronous preparation; all AI
    // idle/strafe timers above are positive, so they cannot consume that draw.
    constexpr int32 ShotSeed = 0x51A7;
    FMath::RandInit(ShotSeed);
    FRedFactionAltAIShotPlan ExpectedPlan;
    if (!TestTrue(TEXT("The clear actual sampled shot can be prepared"), Shooter->TryPrepareAltAIWeaponShotPlan(
            Target, AimPoint, FVector::ZeroVector, Profile, false, ExpectedPlan)) ||
        !TestEqual(TEXT("One physical launch owns exactly one sampled direction"), ExpectedPlan.Shots.Num(), 1))
    {
        return false;
    }
    TestFalse(TEXT("The seeded physical shot really has nonzero spread"),
        ExpectedPlan.Shots[0].Direction.Equals((AimPoint - Origin).GetSafeNormal(), 0.000001));
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    FMath::RandInit(ShotSeed);
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    Shooter->GetCharacterMovement()->SetComponentTickEnabled(false);
    ARedFactionWeaponProjectileActor* Launched = nullptr;
    for (TActorIterator<ARedFactionWeaponProjectileActor> It(World); It; ++It)
    {
        if (It->GetOwner() == Shooter && !It->IsActorBeingDestroyed()) { Launched = *It; }
    }
    TestEqual(TEXT("The clear transaction launches one physical rocket"), CountProjectiles(), 1);
    if (!TestNotNull(TEXT("The real configured projectile survives launch"), Launched)) { return false; }
    TestFalse(TEXT("Registered actor tick does not wait on projectile movement"),
        Launched->PrimaryActorTick.GetPrerequisites().ContainsByPredicate([&](const FTickPrerequisite& Prerequisite)
            { return Prerequisite.PrerequisiteTickFunction == &Launched->ProjectileMovementComponent->PrimaryComponentTick; }));
    TestTrue(TEXT("Registered movement waits for the actor's admission tick"),
        Launched->ProjectileMovementComponent->PrimaryComponentTick.GetPrerequisites().ContainsByPredicate([&](const FTickPrerequisite& Prerequisite)
            { return Prerequisite.PrerequisiteTickFunction == &Launched->PrimaryActorTick; }));
    TestTrue(TEXT("The launch reuses the exact prepared origin"), Launched->GetActorLocation().Equals(ExpectedPlan.Origin, 0.000001));
    const FVector ActualDirection = Launched->ProjectileMovementComponent->Velocity.GetSafeNormal();
    TestTrue(TEXT("The launch reuses the exact sampled direction instead of sampling again"),
        ActualDirection.Equals(ExpectedPlan.Shots[0].Direction, 0.000001));
    TestTrue(TEXT("The configured physical speed is unchanged"), FMath::IsNearlyEqual(
        Launched->ProjectileMovementComponent->Velocity.Size(), static_cast<double>(Profile.ProjectileSpeed), 0.001));
    TestEqual(TEXT("The admitted transaction consumes exactly one loaded round"),
        Shooter->OwnedWeapons[Rocket].LoadedAmmo, LoadedBefore - Profile.PrimaryAmmoCost);
    TestEqual(TEXT("The admitted shot preserves reserve ammo"), Shooter->OwnedWeapons[Rocket].AmmoCount, ReserveBefore);
    TestTrue(TEXT("The admitted transaction arms its normal cooldown"), Shooter->NextPrimaryFireAllowedTimeSeconds > 0.0);
    TestEqual(TEXT("Actual projectile object channel matches the preflight"),
        Launched->CollisionSphereComponent->GetCollisionObjectType(), ECC_WorldDynamic);
    TestEqual(TEXT("Actual projectile blocks WorldDynamic"),
        Launched->CollisionSphereComponent->GetCollisionResponseToChannel(ECC_WorldDynamic), ECR_Block);
    TestEqual(TEXT("Actual projectile blocks Pawn"),
        Launched->CollisionSphereComponent->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
    TestEqual(TEXT("Actual projectile blocks WorldStatic for the retail profile"),
        Launched->CollisionSphereComponent->GetCollisionResponseToChannel(ECC_WorldStatic), ECR_Block);
    TestEqual(TEXT("Actual projectile remains invisible to the Visibility query"),
        Launched->CollisionSphereComponent->GetCollisionResponseToChannel(ECC_Visibility), ECR_Ignore);
    AddInfo(FString::Printf(TEXT("Projectile admission: origin=%s sampled_direction=%s loaded=%d->%d reserve=%d speed=%.1f radius=%.3f"),
        *ExpectedPlan.Origin.ToString(), *ActualDirection.ToString(), LoadedBefore,
        Shooter->OwnedWeapons[Rocket].LoadedAmmo, ReserveBefore, Profile.ProjectileSpeed, Profile.ProjectileCollisionRadius));

    // Introduce the same physical-only obstacle after admission and step the
    // real projectile component through contact. This proves the response
    // discrepancy against execution; future world changes are not predicted.
    const FVector PhysicalContactCenter = ExpectedPlan.Origin + ActualDirection * 800.0;
    Blocker->SetActorLocation(PhysicalContactCenter);
    for (int32 Step = 0; Step < 50 &&
        Launched->CollisionSphereComponent->GetCollisionEnabled() != ECollisionEnabled::NoCollision; ++Step)
    {
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 0.01f);
    }
    TestEqual(TEXT("Actual projectile movement terminates on the physical-only obstacle"),
        Launched->CollisionSphereComponent->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
    TestTrue(TEXT("The terminal projectile is at the physical contact rather than its target"),
        FVector::Dist(Launched->GetActorLocation(), PhysicalContactCenter) < 25.0);
    TestTrue(TEXT("Actual terminal contact stops its movement"), Launched->ProjectileMovementComponent->Velocity.IsNearlyZero());
    Launched->Destroy();

    // Original keeps its existing weapon decision/launch order. The additional
    // physical admission applies only to Unreal, even for the same real box.
    Shooter->AIPipeline = ERedFactionAIPipeline::Original;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    Shooter->NextPrimaryFireAllowedTimeSeconds = 0;
    Shooter->NextAltFireAllowedTimeSeconds = 0;
    Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyCombatTarget(Target, AimPoint,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    const int32 OriginalLoadedBefore = Shooter->OwnedWeapons[Rocket].LoadedAmmo;
    TestFalse(TEXT("Original does not acquire the new physical admission policy"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    Shooter->GetCharacterMovement()->SetComponentTickEnabled(false);
    // Original acquisition uses native RF room/sight geometry with no Unreal
    // collision fallback (docs/native_evasion_room_continuation.md). This
    // fixture publishes no RF geometry, so Original must fail closed rather
    // than fire; live Original firing is covered by RFDevGameModeProbe.
    TestEqual(TEXT("Original without published RF geometry does not launch"), CountProjectiles(), 0);
    TestEqual(TEXT("Original without published RF geometry spends no ammo"),
        Shooter->OwnedWeapons[Rocket].LoadedAmmo, OriginalLoadedBefore);
    TestEqual(TEXT("Original launch also preserves its reserve pool"), Shooter->OwnedWeapons[Rocket].AmmoCount, ReserveBefore);
    return !HasAnyErrors();
}
#endif
