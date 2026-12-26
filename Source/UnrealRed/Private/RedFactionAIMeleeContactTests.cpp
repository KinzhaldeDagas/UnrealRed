#include "RedFactionAIController.h"
#include "RedFactionAIShotPlan.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NavigationSystemBase.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIMeleeContactRuntimeTest,
    "UnrealRed.AI.Alt.MeleeContactRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIMeleeContactRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("MeleeContactRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedMeleeWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMeleeWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_melee_contact_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    UWorld* World = Fixture.World;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("The melee fixture source world could not initialize.") : Error);
        return false;
    }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(0, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(150, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Ally = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(1000, 1000, 96), FRotator::ZeroRotator, Spawn);
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Body || !Target || !Ally || !Level || !Controller || !Player)
    {
        AddError(TEXT("The melee fixture actors failed to spawn."));
        return false;
    }
    Level->ImportedLevel.LogicalFileName = TEXT("melee_contact_fixture.rfl");
    Level->bCreateCollision = false;
    Level->bEnableGeomod = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    for (ARedFactionBrowserCharacter* Character : {Body, Target, Ally})
    {
        Character->CurrentLife = Character->MaximumLife = 100;
        Character->CurrentArmor = Character->MaximumArmor = 0;
        Character->bLifeInitialized = true;
        // Full BeginPlay loaded the body and its action animations together.
        // Keep that coherent state when the real fire presentation runs.
        if (!TestTrue(TEXT("The melee fixture retains its initialized body mesh"),
            Character->bCharacterVisualLoaded && Character->LoadedVisualMeshAsset.IsValid())) { return false; }
        Character->CharacterDamageTypeFactors.Reset();
        Character->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Character->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Character->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Character->GetCharacterMovement()->Velocity = FVector::ZeroVector;
        Character->GetCharacterMovement()->SetComponentTickEnabled(false);
        Character->SetActorTickEnabled(false);
    }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->PreviewEnemyLevelActor = Level;
    Body->bPreviewEnemyWeaponReady = true;
    Body->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Body->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Body->PreviewEnemyCombatStrafeSeconds = 1000;
    Body->PreviewEnemyCombatTargetThinkSeconds = 1000;
    Body->PreviewEnemyInterestRetargetSeconds = 1000;
    Body->PreviewEnemyRetargetSeconds = 1000;
    Body->PreviewEnemyActionThinkSeconds = 1000;
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Ally->bPreviewEnemy = true;
    Ally->AIPipeline = ERedFactionAIPipeline::Unreal;
    Ally->PreviewEnemyLevelActor = Level;
    Controller->Possess(Body);
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    Controller->SetActorTickEnabled(false);
    Player->SetActorTickEnabled(false);
    Level->SetActorTickEnabled(false);
    if (!TestTrue(TEXT("The real retail Riot Stick receipt succeeds"), Body->AcquireWeaponInternal(
            TEXT("Riot Stick"), FString(), FString(), 200, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Baton = Body->FindOwnedWeaponIndexByName(TEXT("Riot Stick"));
    if (!TestTrue(TEXT("The real baton inventory record exists"), Body->OwnedWeapons.IsValidIndex(Baton))) { return false; }
    Body->EquippedWeaponIndex = Baton;
    Body->EquippedWeaponName = TEXT("Riot Stick");
    Body->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
    Body->EquippedWeaponBindTransforms.Reset();
    Body->EquippedWeaponCurrentTransforms.Reset();
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->NextPrimaryFireAllowedTimeSeconds = 0;
    Body->NextAltFireAllowedTimeSeconds = 1000;
    FRedFactionWeaponRuntimeProfile Profile;
    Body->GetEquippedWeaponRuntimeProfile(false, Profile);
    TestEqual(TEXT("The actual Riot Stick is melee"), Profile.ImpactMode, ERedFactionWeaponImpactMode::MeleeStrike);
    TestEqual(TEXT("The authored AI reach remains 260 cm"), Profile.AIAttackRange, 260.0f);
    TestEqual(TEXT("The authored primary damage remains 60"), Profile.Damage, 60.0f);
    TestEqual(TEXT("The authored AI damage multiplier remains 0.1"), Profile.AIDamageScale, 0.1f);
    TestFalse(TEXT("The existing primary baton economy remains ammo-free"), Profile.bConsumesAmmo);
    FRedFactionWeaponRuntimeProfile ReachProfile = Profile;
    ReachProfile.AIAttackRange = 0;
    TestEqual(TEXT("Missing melee reach keeps the existing 185 cm fallback"),
        RedFactionAltAI::ResolveMeleeReachCentimeters(ReachProfile), 185.0f);
    ReachProfile.AIAttackRange = -1;
    TestEqual(TEXT("Negative authored reach does not become a valid fallback"),
        RedFactionAltAI::ResolveMeleeReachCentimeters(ReachProfile), 0.0f);
    ReachProfile.AIAttackRange = std::numeric_limits<float>::infinity();
    TestEqual(TEXT("Nonfinite authored reach is rejected"),
        RedFactionAltAI::ResolveMeleeReachCentimeters(ReachProfile), 0.0f);
    ReachProfile.AIAttackRange = 0.00001f;
    TestEqual(TEXT("Tiny positive authored reach is preserved rather than expanded"),
        RedFactionAltAI::ResolveMeleeReachCentimeters(ReachProfile), 0.00001f);
    const FVector Origin = Body->ResolveAltAIWeaponFireOrigin(Profile, false);
    TestTrue(TEXT("The contact fixture uses the real absent-muzzle fallback"), Origin.Equals(FVector(0, 0, 142), 0.001));
    auto* Perception = const_cast<UAIPerceptionComponent*>(Controller->GetRedFactionPerceptionComponent());
    if (!TestNotNull(TEXT("Melee uses a real sight listener"), Perception)) { return false; }
    Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    const auto Observe = [&](const FVector& Location)
    {
        Perception->RegisterStimulus(Target, FAIStimulus(*GetDefault<UAISense_Sight>(), 1.0f,
            Location, Body->GetActorLocation(), FAIStimulus::SensingSucceeded));
        Perception->ProcessStimuli();
        Body->UpdatePreviewEnemyCombatTarget(Target, Location + FVector(0, 0, 46),
            ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    };
    const auto StepCombat = [&]()
    {
        Body->PreviewEnemyCombatFireThinkSeconds = 0;
        Body->UpdatePreviewEnemyMovement(0.01f);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    };
    const int32 LoadedBefore = Body->OwnedWeapons[Baton].LoadedAmmo;
    const int32 ReserveBefore = Body->OwnedWeapons[Baton].AmmoCount;
    const auto CheckVeto = [&](const FString& Prefix)
    {
        TestEqual(*FString::Printf(TEXT("%s preserves target health"), *Prefix), Target->CurrentLife, 100.0f);
        TestEqual(*FString::Printf(TEXT("%s preserves ally health"), *Prefix), Ally->CurrentLife, 100.0f);
        TestEqual(*FString::Printf(TEXT("%s preserves loaded ammo"), *Prefix), Body->OwnedWeapons[Baton].LoadedAmmo, LoadedBefore);
        TestEqual(*FString::Printf(TEXT("%s preserves reserve ammo"), *Prefix), Body->OwnedWeapons[Baton].AmmoCount, ReserveBefore);
        TestEqual(*FString::Printf(TEXT("%s does not arm primary cooldown"), *Prefix), Body->NextPrimaryFireAllowedTimeSeconds, 0.0);
        TestEqual(*FString::Printf(TEXT("%s preserves alternate cooldown"), *Prefix), Body->NextAltFireAllowedTimeSeconds, 1000.0);
        TestFalse(*FString::Printf(TEXT("%s cannot start a burst"), *Prefix), Body->bPreviewEnemyWeaponBurstActive);
        TestFalse(*FString::Printf(TEXT("%s cannot start continuous fire"), *Prefix), Body->bContinuousWeaponFireActive);
    };

    Observe(Target->GetActorLocation());
    const FVector NearObservedAim = FVector(150, 0, 142);
    FRedFactionAltAIShotPlan TinyReachPlan;
    TestFalse(TEXT("Tiny positive reach cannot silently acquire a 185 cm contact"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, NearObservedAim, FVector::ZeroVector, ReachProfile, false, TinyReachPlan));
    Target->SetActorLocation(FVector(150, 500, 96));
    FVector ObservedLocation, ObservedVelocity;
    float ObservedAge = 0;
    if (!TestTrue(TEXT("Moving between sight updates retains the actual old observation"),
        Controller->GetUnrealSightObservation(Target, ObservedLocation, ObservedVelocity, ObservedAge) &&
        ObservedLocation.Equals(FVector(150, 0, 96), 0.0))) { return false; }
    bool bAltFire = true;
    TestTrue(TEXT("The stored nearby observation still passes cheap melee mode admission"),
        Body->TrySelectAltAICombatFireMode(Target, 150, bAltFire));
    TestFalse(TEXT("Only the fixture's actual primary mode is available"), bAltFire);
    FRedFactionAltAIShotPlan Plan;
    TestFalse(TEXT("The contact plan cannot retarget the off-axis actual actor"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, NearObservedAim, FVector::ZeroVector, Profile, false, Plan));
    TestTrue(TEXT("A missing melee contact publishes no partial plan"), Plan.Shots.IsEmpty() && Plan.Origin.IsZero());
    StepCombat();
    CheckVeto(TEXT("Off-axis stale observation"));
    TestTrue(TEXT("The rejected action keeps its observed aim rather than the live transform"),
        Body->PreviewEnemyCombatTargetLocation.Equals(NearObservedAim, 0.0));

    Target->SetActorLocation(FVector(600, 0, 96));
    TestFalse(TEXT("An on-axis target outside authored reach cannot be contacted"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, NearObservedAim, FVector::ZeroVector, Profile, false, Plan));
    StepCombat();
    CheckVeto(TEXT("Out-of-reach stale observation"));

    Target->SetActorLocation(FVector(240, 0, 96));
    Observe(Target->GetActorLocation());
    const FVector ReachAim = FVector(240, 0, 142);
    auto* Wall = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("A real melee blocker spawns"), Wall)) { return false; }
    auto* WallBox = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(WallBox);
    Wall->AddInstanceComponent(WallBox);
    WallBox->SetBoxExtent(FVector(5, 25, 25));
    WallBox->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    WallBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    WallBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    WallBox->SetCanEverAffectNavigation(false);
    WallBox->RegisterComponent();
    Wall->SetActorLocation(FVector(100, 0, 142));
    TestFalse(TEXT("Melee preparation requires the intended body before the wall"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, ReachAim, FVector::ZeroVector, Profile, false, Plan));
    StepCombat();
    CheckVeto(TEXT("Wall-blocked contact"));
    Wall->Destroy();
    Ally->SetActorLocation(FVector(100, 0, 96));
    TestFalse(TEXT("An intervening ally cannot become the admitted target contact"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, ReachAim, FVector::ZeroVector, Profile, false, Plan));
    StepCombat();
    CheckVeto(TEXT("Ally-blocked contact"));
    Ally->SetActorLocation(FVector(1000, 1000, 96));

    FCollisionQueryParams ContactQuery(SCENE_QUERY_STAT(RedFactionMeleeFixtureContact), true, Body);
    FHitResult ShortHit;
    TestFalse(TEXT("The valid 240 cm fixture cannot pass a blanket 180 cm player trace"),
        World->LineTraceSingleByChannel(ShortHit, Origin, Origin + FVector(180, 0, 0), ECC_Visibility, ContactQuery));
    if (!TestTrue(TEXT("The real authored reach admits the intended target at 240 cm"),
            Body->TryPrepareAltAIWeaponShotPlan(Target, ReachAim, FVector::ZeroVector, Profile, false, Plan)) ||
        !TestEqual(TEXT("Melee publishes exactly one resolved contact"), Plan.Shots.Num(), 1)) { return false; }
    TestTrue(TEXT("The admitted contact belongs to the actual target capsule"),
        Plan.Shots[0].bHasHit && Plan.Shots[0].Hit.GetActor() == Target &&
        Plan.Shots[0].Hit.GetComponent() == Target->GetCapsuleComponent());
    TestTrue(TEXT("The admitted melee contact is physically beyond the player-only 180 cm reach"),
        FVector::Dist(Origin, Plan.Shots[0].Hit.ImpactPoint) > 180.0);
    StepCombat();
    TestTrue(TEXT("The actual admitted primary strike applies exactly six damage"),
        FMath::IsNearlyEqual(Target->CurrentLife, 94.0f, 0.0001f));
    TestEqual(TEXT("The admitted melee strike cannot damage the off-axis ally"), Ally->CurrentLife, 100.0f);
    TestEqual(TEXT("The admitted primary retains its loaded-ammo economy"), Body->OwnedWeapons[Baton].LoadedAmmo, LoadedBefore);
    TestEqual(TEXT("The admitted primary retains its reserve economy"), Body->OwnedWeapons[Baton].AmmoCount, ReserveBefore);
    TestTrue(TEXT("The actual admitted strike arms its existing primary cooldown"), Body->NextPrimaryFireAllowedTimeSeconds > 0.0);
    TestEqual(TEXT("The admitted primary leaves alternate cooldown unchanged"), Body->NextAltFireAllowedTimeSeconds, 1000.0);
    AddInfo(FString::Printf(TEXT("Melee contact: authored_reach=%.1f center_distance=240.0 contact_distance=%.3f primary_damage=%.1f loaded=%d reserve=%d"),
        Profile.AIAttackRange, FVector::Dist(Origin, Plan.Shots[0].Hit.ImpactPoint),
        100.0f - Target->CurrentLife, LoadedBefore, ReserveBefore));

    // Original's existing direct-target behavior remains separate. Its target
    // is genuinely within live range; a nonblocking capsule discriminates it
    // from the newly required Unreal melee contact without fabricating sight.
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    Target->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    Target->CurrentLife = 100;
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->NextPrimaryFireAllowedTimeSeconds = 0;
    Body->NextAltFireAllowedTimeSeconds = 1000;
    Body->UpdatePreviewEnemyCombatTarget(Target, ReachAim,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    TestFalse(TEXT("Original cannot obtain an enhanced melee shot plan"),
        Body->TryPrepareAltAIWeaponShotPlan(Target, ReachAim, FVector::ZeroVector, Profile, false, Plan));
    // Original selects alternate mode randomly. Positive timers above suppress
    // other pre-fire draws; find a primary draw without platform-specific rand
    // values, then replay it immediately before the actual combat call.
    int32 PrimarySeed = 0;
    for (; PrimarySeed < 1024; ++PrimarySeed)
    {
        FMath::RandInit(PrimarySeed);
        if (FMath::FRand() >= 0.08f) { break; }
    }
    if (!TestTrue(TEXT("A deterministic Original primary choice is available"), PrimarySeed < 1024)) { return false; }
    FMath::RandInit(PrimarySeed);
    StepCombat();
    TestTrue(TEXT("Original preserves actual direct-target primary damage"), FMath::IsNearlyEqual(Target->CurrentLife, 94.0f, 0.0001f));
    TestTrue(TEXT("Original retains its actual primary cooldown transaction"), Body->NextPrimaryFireAllowedTimeSeconds > 0.0);
    TestEqual(TEXT("Original keeps its loaded-ammo economy"), Body->OwnedWeapons[Baton].LoadedAmmo, LoadedBefore);
    TestEqual(TEXT("Original keeps its reserve economy"), Body->OwnedWeapons[Baton].AmmoCount, ReserveBefore);

    // The action must also be reachable through actual navigation. This larger
    // shooter capsule discriminates a request accidentally adding agent-radius
    // overlap: even with preferred distance corrected, that old request would
    // accept the initial 280 cm location before a valid melee action exists.
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Body->GetCapsuleComponent()->SetCapsuleSize(100, 120);
    Body->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
    Body->SetActorLocation(FVector(0, 0, 120));
    Target->SetActorLocation(FVector(280, 0, 96));
    Target->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Target->CurrentLife = 100;
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->NextPrimaryFireAllowedTimeSeconds = 1000;
    Body->NextAltFireAllowedTimeSeconds = 1000;
    Body->PreviewEnemyRetargetSeconds = 0;
    auto* Floor = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("The melee approach floor actor spawns"), Floor)) { return false; }
    auto* FloorMesh = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(FloorMesh);
    Floor->AddInstanceComponent(FloorMesh);
    FloorMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!TestTrue(TEXT("The approach has a real engine collision floor"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
    FloorMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    FloorMesh->SetCollisionObjectType(ECC_WorldStatic);
    FloorMesh->SetCollisionResponseToAllChannels(ECR_Block);
    FloorMesh->SetMobility(EComponentMobility::Static);
    FloorMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(48, 48, 0.2)));
    FloorMesh->RegisterComponent();
    auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
    if (!TestNotNull(TEXT("The approach owns real navigation bounds"), Bounds)) { return false; }
    auto* BoundsBox = NewObject<UBoxComponent>(Bounds);
    Bounds->AddInstanceComponent(BoundsBox);
    BoundsBox->SetupAttachment(Bounds->GetRootComponent());
    BoundsBox->SetBoxExtent(FVector(2600, 2600, 500));
    BoundsBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoundsBox->SetCanEverAffectNavigation(false);
    BoundsBox->RegisterComponent();
    FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
    auto* Navigation = UNavigationSystemV1::GetCurrent(World);
    if (!TestNotNull(TEXT("The melee approach owns a real navigation system"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    Navigation->Tick(0.0f);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("The real navigation data supports runtime generation"),
        NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();
    // This fixture adds navigation after the contact-only phase. Rebind the
    // controller so its movement interface sees the newly created nav data.
    Controller->UnPossess();
    Controller->Possess(Body);
    Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Observe(Target->GetActorLocation());
    auto* Following = Controller->GetPathFollowingComponent();
    if (!TestNotNull(TEXT("The real controller owns path following"), Following)) { return false; }
    FNavLocation ProjectedTarget;
    if (!TestTrue(TEXT("The target destination projects onto real Recast"),
        Navigation->ProjectPointToNavigation(Target->GetActorLocation(), ProjectedTarget, FVector(100, 100, 200)))) { return false; }
    UNavigationPath* ApproachPath = UNavigationSystemV1::FindPathToLocationSynchronously(
        Body, Body->GetActorLocation(), ProjectedTarget.Location, Body);
    if (!TestTrue(TEXT("A complete physical approach route exists before the combat request"),
        ApproachPath && ApproachPath->IsValid() && !ApproachPath->IsPartial() && ApproachPath->GetPathLength() > 200)) { return false; }
    Body->PreviewEnemyCombatFireThinkSeconds = 0;
    Body->UpdatePreviewEnemyMovement(0.01f);
    if (!TestTrue(TEXT("Actual melee combat advances from the former 280 cm dead band"),
        Following->GetStatus() == EPathFollowingStatus::Moving && Following->GetCurrentRequestId().IsValid())) { return false; }
    const FVector RequestedGoal = Following->GetCurrentTargetLocation();
    const float RequestedAcceptance = Following->GetAcceptanceRadius();
    TestTrue(TEXT("An agent-overlap request would prematurely accept this large body"),
        Following->HasReached(RequestedGoal, EPathFollowingReachMode::OverlapAgent, RequestedAcceptance));
    TestFalse(TEXT("The admitted exact-location request still requires movement"),
        Following->HasReached(RequestedGoal, EPathFollowingReachMode::ExactLocation, RequestedAcceptance));
    const FVector ApproachStart = Body->GetActorLocation();
    AddInfo(FString::Printf(TEXT("Melee movement setup: movement_tick=%d following_tick=%d mode=%d active=%d following_registered=%d movement_registered=%d"),
        Body->GetCharacterMovement()->IsComponentTickEnabled(), Following->IsComponentTickEnabled(),
        static_cast<int32>(Body->GetCharacterMovement()->MovementMode), Body->GetCharacterMovement()->IsActive(),
        Following->PrimaryComponentTick.IsTickFunctionRegistered(), Body->GetCharacterMovement()->PrimaryComponentTick.IsTickFunctionRegistered()));
    for (int32 Step = 0; Step < 240 && FVector::Dist2D(Body->GetActorLocation(), Target->GetActorLocation()) > 230.0f; ++Step)
    {
        Body->UpdatePreviewEnemyMovement(1.0f / 60.0f);
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 1.0f / 60.0f);
    }
    Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    const float ArrivedDistance = FVector::Dist2D(Body->GetActorLocation(), Target->GetActorLocation());
    AddInfo(FString::Printf(TEXT("Melee movement result: status=%d velocity=%s location=%s"),
        static_cast<int32>(Following->GetStatus()), *Body->GetVelocity().ToString(), *Body->GetActorLocation().ToString()));
    TestTrue(TEXT("Actual CharacterMovement crosses into the melee hold band"), ArrivedDistance <= 230.0f);
    TestTrue(TEXT("The real approach stays supported by the collision floor"),
        Body->GetCharacterMovement()->IsMovingOnGround() &&
        FMath::Abs(Body->GetActorLocation().Z - 120.0) < 5.0);
    TestTrue(TEXT("The real approach moved the body instead of changing its target"),
        FVector::Dist2D(ApproachStart, Body->GetActorLocation()) > 45.0 && Target->GetActorLocation().Equals(FVector(280, 0, 96), 0.001));
    TestEqual(TEXT("The controlled approach does not attack while cooldown is held"), Target->CurrentLife, 100.0f);
    Body->NextPrimaryFireAllowedTimeSeconds = 0;
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Observe(Target->GetActorLocation());
    StepCombat();
    TestTrue(TEXT("The physically approached target receives the actual admitted melee strike"),
        FMath::IsNearlyEqual(Target->CurrentLife, 94.0f, 0.0001f));
    AddInfo(FString::Printf(TEXT("Melee approach: start_distance=280.0 capsule_radius=100.0 acceptance=%.3f arrived_distance=%.3f displacement=%.3f damage=%.1f"),
        RequestedAcceptance, ArrivedDistance, FVector::Dist2D(ApproachStart, Body->GetActorLocation()), 100.0f - Target->CurrentLife));
    Controller->StopMovement();
    return !HasAnyErrors();
}
#endif
