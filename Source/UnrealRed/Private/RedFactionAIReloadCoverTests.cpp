#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIReloadCoverRuntimeTest,
    "UnrealRed.AI.Alt.ReloadCoverRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIReloadCoverRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ReloadCoverRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedReloadCoverWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedReloadCoverWorld()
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
        AddError(Error.IsEmpty() ? TEXT("The reload-cover source world failed to initialize.") : Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    AActor* Floor = World->SpawnActor<AActor>();
    auto* FloorMesh = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(FloorMesh);
    Floor->AddInstanceComponent(FloorMesh);
    FloorMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!TestTrue(TEXT("The reload fixture has a real collision floor"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
    FloorMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    FloorMesh->SetCollisionResponseToAllChannels(ECR_Block);
    FloorMesh->SetMobility(EComponentMobility::Static);
    FloorMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(48, 48, 0.2)));
    FloorMesh->RegisterComponent();
    auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
    auto* BoundsBox = NewObject<UBoxComponent>(Bounds);
    Bounds->AddInstanceComponent(BoundsBox);
    BoundsBox->SetupAttachment(Bounds->GetRootComponent());
    BoundsBox->SetBoxExtent(FVector(2600, 2600, 500));
    BoundsBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoundsBox->SetCanEverAffectNavigation(false);
    BoundsBox->RegisterComponent();
    FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
    auto* Navigation = UNavigationSystemV1::GetCurrent(World);
    if (!TestNotNull(TEXT("Reload cover owns actual runtime navigation"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("Reload cover uses the shipped dynamic navigation policy"),
        NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Body || !Target || !Level || !Controller || !Player)
    {
        AddError(TEXT("The reload-cover runtime actors failed to spawn."));
        return false;
    }
    Level->ImportedLevel.LogicalFileName = TEXT("reload_cover_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100;
    Body->PreviewEnemyLevelActor = Level;
    Body->PreviewEnemyTargetLastDamageTimeSeconds = -1;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->SetActorLocation(FVector(0, 0, 96));
    Body->bCharacterVisualLoaded = true; // visual animation is not the navigation/reload transaction under test
    Body->bPreviewEnemyWeaponReady = true;
    Body->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Body->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Body->PreviewEnemyActionThinkSeconds = 1000;
    Body->PreviewEnemyCombatStrafeSeconds = 1000;
    Body->PreviewEnemyCombatStrafeDirection = 1;
    Target->bLifeInitialized = true;
    Target->CurrentLife = Target->MaximumLife = 100;
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(1600, 0, 96));
    Controller->Possess(Body);
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Target->SetActorTickEnabled(false);
    Target->GetCharacterMovement()->SetComponentTickEnabled(false);
    UCharacterMovementComponent* Movement = Body->GetCharacterMovement();
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    Movement->SetComponentTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    Movement->SetMovementMode(MOVE_Walking);
    if (!TestTrue(TEXT("The healthy authoritative fixture has initialized actors and a live selected-source owner"),
        Body->HasActorBegunPlay() && Controller->HasActorBegunPlay() &&
        Target->IsPlayerControlled() && Level->IsImportedLevelReadyForNetworkGameplay())) { return false; }

    if (!TestTrue(TEXT("The actual selected-install HMG receipt succeeds"),
        Body->AcquireWeaponInternal(TEXT("heavy_machine_gun"), FString(), FString(), 240, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 WeaponIndex = Body->FindOwnedWeaponIndexByName(TEXT("heavy_machine_gun"));
    if (!TestTrue(TEXT("The decoded HMG is actually owned"), Body->OwnedWeapons.IsValidIndex(WeaponIndex))) { return false; }
    Body->EquippedWeaponIndex = WeaponIndex;
    Body->EquippedWeaponName = TEXT("heavy_machine_gun");
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->OwnedWeapons[WeaponIndex].LoadedAmmo = 0;
    Body->NextPrimaryFireAllowedTimeSeconds = Body->NextAltFireAllowedTimeSeconds = 0;
    FRedFactionWeaponRuntimeProfile Profile;
    Body->GetEquippedWeaponRuntimeProfile(false, Profile);
    if (!TestEqual(TEXT("The stock HMG keeps its decoded 99-round clip"), Profile.ClipSize, 99) ||
        !TestTrue(TEXT("The real receipt supplies positive reserve without the empty-reserve refill path"),
            Body->OwnedWeapons[WeaponIndex].AmmoCount > 0)) { return false; }
    const int32 ReserveBefore = Body->OwnedWeapons[WeaponIndex].AmmoCount;
    const FVector ThreatEye = Target->GetActorLocation() + FVector(0, 0, 46);

    AActor* WallActor = World->SpawnActor<AActor>();
    auto* Wall = NewObject<UBoxComponent>(WallActor);
    WallActor->SetRootComponent(Wall);
    WallActor->AddInstanceComponent(Wall);
    Wall->SetBoxExtent(FVector(20, 130, 160));
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Wall->SetCollisionResponseToAllChannels(ECR_Block);
    Wall->SetCanEverAffectNavigation(false);
    Wall->RegisterComponent();
    WallActor->SetActorLocation(FVector(700, -160, 160));
    FVector BodyEye;
    FRotator BodyEyeRotation;
    Body->GetActorEyesViewPoint(BodyEye, BodyEyeRotation);
    FCollisionQueryParams VisibilityQuery(SCENE_QUERY_STAT(RedFactionReloadCoverFixture), true, Body);
    VisibilityQuery.AddIgnoredActor(Target);
    if (!TestFalse(TEXT("The off-axis cover wall leaves the current target genuinely visible"),
        World->LineTraceTestByChannel(BodyEye, ThreatEye, ECC_Visibility, VisibilityQuery))) { return false; }

    // Original keeps its real shared reload transaction without entering the
    // new enhanced cover intent. Compare the preserved UE deadline below;
    // this is not a claim about every RF body-animation timing override.
    Body->NotifyReload();
    if (!TestEqual(TEXT("Original starts an actual HMG reload"), Body->ReloadWeaponIndex, WeaponIndex)) { return false; }
    const double OriginalReloadDuration = Body->WeaponReloadCompletionTimeSeconds - World->GetTimeSeconds();
    TestFalse(TEXT("Original's pending reload is excluded from enhanced combat context"), Body->IsAltAICombatReloadPending());
    Body->UpdatePreviewEnemyCombatTarget(Target, ThreatEye,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    Body->PreviewEnemyCombatFireThinkSeconds = 0;
    Body->UpdatePreviewEnemyMovement(0.01f);
    Movement->SetComponentTickEnabled(false);
    FVector CoverDestination;
    bool bArrived = false;
    TestFalse(TEXT("Original does not acquire enhanced cover merely because it is reloading"),
        Body->bPreviewEnemyAltAITakingCover || Controller->GetUnrealCoverMoveState(CoverDestination, bArrived));
    TestEqual(TEXT("Original keeps the shared reload's original owner"), Body->ReloadWeaponIndex, WeaponIndex);
    TestEqual(TEXT("Original's pending reload grants no early clip rounds"), Body->OwnedWeapons[WeaponIndex].LoadedAmmo, 0);
    TestEqual(TEXT("Original's pending reload preserves reserve"), Body->OwnedWeapons[WeaponIndex].AmmoCount, ReserveBefore);
    Body->CancelEquippedWeaponReload();
    Body->ClearPreviewEnemyCombatTarget();
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    Controller->AIPerceptionComponent->RegisterStimulus(Target, FAIStimulus(
        *GetDefault<UAISense_Sight>(), 1.0f, Target->GetActorLocation(), Body->GetActorLocation()));
    Controller->AIPerceptionComponent->ProcessStimuli();
    Body->UpdatePreviewEnemyCombatTarget(Target, ThreatEye,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    Body->NotifyReload();
    if (!TestTrue(TEXT("Healthy visible-target cover begins with a real exact-equipped pending reload"),
        Body->ReloadWeaponIndex == WeaponIndex && Body->IsAltAICombatReloadPending() &&
        Body->GetCombatHealthFraction() == 1.0f && Body->PreviewEnemyTargetLastDamageTimeSeconds < 0 &&
        Body->bPreviewEnemyCombatHasLineOfSight && Controller->HasUnrealLineOfSightTo(Target))) { return false; }
    const double ReloadDeadline = Body->WeaponReloadCompletionTimeSeconds;
    TestTrue(TEXT("Unreal tactics preserve Original's existing UE HMG reload duration"),
        FMath::IsNearlyEqual(ReloadDeadline - World->GetTimeSeconds(), OriginalReloadDuration, 0.000001));
    TestTrue(TEXT("The real HMG transaction has its existing roughly 2.566-second deadline"),
        OriginalReloadDuration > 2.56 && OriginalReloadDuration < 2.57);
    const int32 PendingLoaded = Body->PendingReloadLoadedAmmo;
    const int32 PendingReserve = Body->PendingReloadReserveAmmo;
    TestEqual(TEXT("The actual transaction stages the decoded full HMG clip"), PendingLoaded, 99);
    TestEqual(TEXT("The AI's existing reserve economy remains staged unchanged"), PendingReserve, ReserveBefore);
    Body->PreviewEnemyRetargetSeconds = 0;
    Body->PreviewEnemyCombatFireThinkSeconds = 0;
    Body->UpdatePreviewEnemyMovement(0.01f);
    Movement->SetComponentTickEnabled(false);
    if (!TestTrue(TEXT("Visible reloading alone creates actual owned cover movement"),
        Body->bPreviewEnemyAltAITakingCover && Body->bPreviewEnemyAltAIHasTacticalDestination &&
        Controller->GetUnrealCoverMoveState(CoverDestination, bArrived) && !bArrived &&
        Controller->CoverMoveId.IsValid() && Controller->GetCurrentMoveRequestID() == Controller->CoverMoveId)) { return false; }
    TestTrue(TEXT("The chosen cover endpoint is genuinely occluded from the observed target"),
        Controller->IsUnrealTacticalCover(CoverDestination, ThreatEye, Target));
    UNavigationPath* CoverPath = UNavigationSystemV1::FindPathToLocationSynchronously(
        World, Body->GetNavAgentLocation(), CoverDestination, Controller, Controller->GetDefaultNavigationFilterClass());
    TestTrue(TEXT("The actual cover request has a complete physical-world navigation route"),
        CoverPath && CoverPath->IsValid() && !CoverPath->IsPartial() && CoverPath->GetPathLength() > 75.0);
    AddInfo(FString::Printf(TEXT("Reload cover: destination=%s deadline=%.6f pending_clip=%d reserve=%d health=%.1f"),
        *CoverDestination.ToString(), ReloadDeadline, PendingLoaded, PendingReserve, Body->GetCombatHealthFraction()));

    const auto CheckPendingInventory = [&]()
    {
        TestEqual(TEXT("Cover decisions retain the exact pending HMG reload owner"), Body->ReloadWeaponIndex, WeaponIndex);
        TestEqual(TEXT("No rounds enter the live clip before the actual deadline"), Body->OwnedWeapons[WeaponIndex].LoadedAmmo, 0);
        TestEqual(TEXT("Reload tactics do not consume or transfer reserve early"), Body->OwnedWeapons[WeaponIndex].AmmoCount, ReserveBefore);
        TestEqual(TEXT("Cover decisions do not restart the reload deadline"), Body->WeaponReloadCompletionTimeSeconds, ReloadDeadline);
        TestTrue(TEXT("Visible reload attempts create no continuous or burst fire session"),
            !Body->bContinuousWeaponFireActive && !Body->bPreviewEnemyWeaponBurstActive);
        TestTrue(TEXT("No actual fire event advances either firing cooldown during reload"),
            Body->NextPrimaryFireAllowedTimeSeconds == 0 && Body->NextAltFireAllowedTimeSeconds == 0);
        TestEqual(TEXT("The observed player takes no reload-time weapon damage"), Target->CurrentLife, 100.0f);
    };
    CheckPendingInventory();
    while (World->GetTimeSeconds() + 0.05 < ReloadDeadline - 0.001)
    {
        World->Tick(LEVELTICK_All, 0.05f);
        Body->UpdateEquippedWeaponReload();
        Body->PreviewEnemyCombatFireThinkSeconds = 0;
        Body->UpdatePreviewEnemyMovement(0.05f);
        Movement->SetComponentTickEnabled(false);
        CheckPendingInventory();
        if (HasAnyErrors()) { return false; }
    }
    const double BeforeDeadlineStep = ReloadDeadline - World->GetTimeSeconds() - 0.001;
    if (BeforeDeadlineStep > 0)
    {
        World->Tick(LEVELTICK_All, static_cast<float>(BeforeDeadlineStep));
        Body->UpdateEquippedWeaponReload();
    }
    CheckPendingInventory();
    TestTrue(TEXT("The final pending check occurs before the real world-time deadline"), World->GetTimeSeconds() < ReloadDeadline);
    World->Tick(LEVELTICK_All, 0.01f);
    Body->UpdateEquippedWeaponReload();
    TestEqual(TEXT("The actual elapsed deadline releases reload ownership"), Body->ReloadWeaponIndex, INDEX_NONE);
    TestFalse(TEXT("A completed transaction no longer requests reload tactics"), Body->IsAltAICombatReloadPending());
    TestEqual(TEXT("Actual completion commits exactly the staged HMG magazine"), Body->OwnedWeapons[WeaponIndex].LoadedAmmo, PendingLoaded);
    TestEqual(TEXT("Actual completion preserves the existing staged AI reserve"), Body->OwnedWeapons[WeaponIndex].AmmoCount, PendingReserve);
    Controller->ClearUnrealCoverMove();
    return !HasAnyErrors();
}
#endif
