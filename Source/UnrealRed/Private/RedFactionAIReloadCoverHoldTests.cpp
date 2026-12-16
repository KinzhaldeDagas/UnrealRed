#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"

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
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIReloadCoverHoldRuntimeTest,
    "UnrealRed.AI.Alt.ReloadCoverHoldRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIReloadCoverHoldRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ReloadCoverHoldRuntime requires -RFInstallDir=<selected installation>."));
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
    FString Error;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("Reload cover world initialization failed.") : Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AActor* Floor = World->SpawnActor<AActor>();
    auto* FloorMesh = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(FloorMesh);
    Floor->AddInstanceComponent(FloorMesh);
    FloorMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!TestTrue(TEXT("Reload cover uses actual collision floor geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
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
    if (!TestNotNull(TEXT("Reload cover owns real runtime navigation"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("Reload cover uses the shipped dynamic navigation policy"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    if (!Body || !Target || !Player || !Controller) { AddError(TEXT("Reload cover actors failed to spawn.")); return false; }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->bCharacterVisualLoaded = true; // component navigation and actual weapon data need no decoded body mesh
    Body->DispatchBeginPlay();
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(1000, 0, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    Controller->Possess(Body);
    Controller->DispatchBeginPlay();
    auto* Movement = Body->GetCharacterMovement();
    auto* Following = Controller->GetPathFollowingComponent();
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Movement->SetComponentTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    Movement->SetMovementMode(MOVE_Walking);
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Body->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    auto* Perception = const_cast<UAIPerceptionComponent*>(Controller->GetRedFactionPerceptionComponent());
    Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    const FVector ThreatEye = Target->GetActorLocation() + FVector(0, 0, 46);
    const auto Hear = [&]()
    {
        Perception->RegisterStimulus(Target, FAIStimulus(*GetDefault<UAISense_Hearing>(), 1.0f,
            Target->GetActorLocation(), Body->GetActorLocation()));
        Perception->ProcessStimuli();
        Body->UpdatePreviewEnemyCombatTarget(Target, ThreatEye,
            ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Remembered);
    };
    Hear();
    AActor* WallActor = World->SpawnActor<AActor>();
    auto* Wall = NewObject<UBoxComponent>(WallActor);
    WallActor->SetRootComponent(Wall);
    WallActor->AddInstanceComponent(Wall);
    Wall->SetBoxExtent(FVector(20, 400, 180));
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Wall->SetCollisionResponseToAllChannels(ECR_Block);
    Wall->SetCanEverAffectNavigation(false);
    Wall->RegisterComponent();
    WallActor->SetActorLocation(FVector(500, 0, 180));
    FNavLocation Cover;
    if (!TestTrue(TEXT("Reload cover projects onto actual Recast navigation"),
        Navigation->ProjectPointToNavigation(FVector::ZeroVector, Cover, FVector(100, 100, 150)))) { return false; }
    const float Acceptance = FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal).MoveAcceptanceRadiusCentimeters;
    const auto PublishCover = [&]()
    {
        Body->bPreviewEnemyAltAITakingCover = true;
        Body->bPreviewEnemyAltAIHasTacticalDestination = true;
        Body->PreviewEnemyAltAITacticalDestination = Cover.Location;
        Body->PreviewEnemyAltAICoverHoldSeconds = 1.35f;
    };
    Body->SetActorLocation(Cover.Location + FVector(0, -650, 96));
    if (!TestTrue(TEXT("Reload fixture begins with a real owned approach"), Controller->RequestUnrealCoverMove(Cover.Location, Acceptance))) { return false; }
    const FAIRequestID Approach = Controller->GetCurrentMoveRequestID();
    PublishCover();
    FVector OwnedDestination;
    bool bArrived = false;
    bool bStableApproach = true;
    for (int32 Frame = 0; Frame < 240; ++Frame)
    {
        constexpr float Step = 1.0f / 60.0f;
        World->Tick(LEVELTICK_All, Step);
        Body->UpdatePreviewEnemyMovement(Step);
        Movement->SetComponentTickEnabled(false);
        Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
        Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
        if (Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived) && bArrived) { break; }
        bStableApproach &= Controller->GetCurrentMoveRequestID() == Approach;
    }
    if (!TestTrue(TEXT("Actual path following and character movement arrive at owned cover"),
        bStableApproach && Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived) && bArrived)) { return false; }
    TestTrue(TEXT("The arrived position is actually protected by collision geometry"), Controller->IsUnrealCoverAtCurrentLocation(ThreatEye, Target));

    if (!TestTrue(TEXT("The selected source supplies the actual Heavy Machine Gun"),
        Body->AcquireWeaponInternal(TEXT("heavy_machine_gun"), FString(), FString(), 240, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Hmg = Body->FindOwnedWeaponIndexByName(TEXT("heavy_machine_gun"));
    if (!TestTrue(TEXT("The actual HMG has an owned inventory record"), Body->OwnedWeapons.IsValidIndex(Hmg))) { return false; }
    const auto SelectEmptyHmg = [&]()
    {
        Body->CancelEquippedWeaponReload();
        Body->EquippedWeaponIndex = Hmg;
        Body->EquippedWeaponName = TEXT("heavy_machine_gun");
        Body->EquippedWeaponResolvedMeshFileName.Reset();
        Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Body->OwnedWeapons[Hmg].LoadedAmmo = 0;
        Body->ClearPreviewEnemyWeaponBurst();
        Body->bContinuousWeaponFireActive = false;
    };
    SelectEmptyHmg();
    const int32 ReserveBefore = Body->OwnedWeapons[Hmg].AmmoCount;
    const double ReloadStart = World->GetTimeSeconds();
    Body->UpdateEquippedWeaponReload();
    const double Deadline = Body->WeaponReloadCompletionTimeSeconds;
    TestEqual(TEXT("The shared empty-magazine path owns the HMG reload"), Body->ReloadWeaponIndex, Hmg);
    TestTrue(TEXT("The real HMG reload exceeds the former cover timer"), FMath::IsNearlyEqual(Deadline - ReloadStart, 3.85 * 0.6666, 0.0001));
    TestEqual(TEXT("The real transaction targets the authored 99-round magazine"), Body->PendingReloadLoadedAmmo, 99);
    PublishCover();
    bool bHeldPastOrdinaryTimer = true;
    for (int32 Frame = 0; Frame < 100; ++Frame)
    {
        constexpr float Step = 1.0f / 60.0f;
        World->TimeSeconds += Step;
        Body->UpdatePreviewEnemyMovement(Step);
        Movement->SetComponentTickEnabled(false);
        // Preserve Character::Tick's movement-before-inventory ordering.
        Body->UpdateEquippedWeaponReload();
        bHeldPastOrdinaryTimer &= Body->bPreviewEnemyAltAITakingCover && !Controller->GetCurrentMoveRequestID().IsValid();
    }
    TestTrue(TEXT("Empty reload keeps valid arrived cover beyond the ordinary hold timer"), bHeldPastOrdinaryTimer);
    TestEqual(TEXT("Waiting for reload does not replenish the magazine early"), Body->OwnedWeapons[Hmg].LoadedAmmo, 0);
    TestEqual(TEXT("Waiting does not restart or extend the authoritative reload"), Body->WeaponReloadCompletionTimeSeconds, Deadline);
    TestTrue(TEXT("The original 1.35-second cover timer still expires normally"), Body->PreviewEnemyAltAICoverHoldSeconds <= KINDA_SMALL_NUMBER);
    World->TimeSeconds = Deadline + 0.01;
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("The expired but uncommitted transaction retains cover for Tick's inventory phase"),
        Body->bPreviewEnemyAltAITakingCover && Body->ReloadWeaponIndex == Hmg && !Controller->GetCurrentMoveRequestID().IsValid());
    Body->UpdateEquippedWeaponReload();
    TestEqual(TEXT("Only the actual shared completion commits the HMG magazine"), Body->OwnedWeapons[Hmg].LoadedAmmo, 99);
    TestEqual(TEXT("AI reload keeps its decoded reserve economy"), Body->OwnedWeapons[Hmg].AmmoCount, ReserveBefore);
    TestEqual(TEXT("Completion retires reload ownership"), Body->ReloadWeaponIndex, INDEX_NONE);
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestFalse(TEXT("Completed reload no longer retains expired cover"), Body->bPreviewEnemyAltAITakingCover);
    TestTrue(TEXT("Completion lets the remembered target receive an actual investigation path"), Controller->GetCurrentMoveRequestID().IsValid());

    const auto ReenterCover = [&]()
    {
        Controller->ClearUnrealInvestigation();
        Controller->ClearUnrealCoverMove();
        Controller->StopMovement();
        Movement->StopMovementImmediately();
        Body->SetActorLocation(Cover.Location + FVector(0, 0, 96));
        Hear();
        const bool bRequested = Controller->RequestUnrealCoverMove(Cover.Location, Acceptance);
        PublishCover();
        Body->PreviewEnemyAltAICoverHoldSeconds = 0;
        bool bOwnedArrival = false;
        FVector Destination;
        return bRequested && Controller->GetUnrealCoverMoveState(Destination, bOwnedArrival) && bOwnedArrival;
    };
    const auto StartPendingReload = [&]()
    {
        SelectEmptyHmg();
        Body->UpdateEquippedWeaponReload();
        return Body->ReloadWeaponIndex == Hmg;
    };
    const auto StepDecision = [&]()
    {
        Body->UpdatePreviewEnemyMovement(0.01f);
        Movement->SetComponentTickEnabled(false);
    };
    TestTrue(TEXT("Cancellation fixture owns arrived cover and a real reload"), ReenterCover() && StartPendingReload());
    Body->CancelEquippedWeaponReload();
    StepDecision();
    TestFalse(TEXT("Cancelled reload cannot retain expired cover"), Body->bPreviewEnemyAltAITakingCover);
    TestEqual(TEXT("Cancelling the wait grants no rounds"), Body->OwnedWeapons[Hmg].LoadedAmmo, 0);

    if (!TestTrue(TEXT("The mismatch fixture owns a separate real sidearm"),
        Body->AcquireWeaponInternal(TEXT("12mm handgun"), FString(), FString(), 100, false, false, Error))) { AddError(Error); return false; }
    const int32 Sidearm = Body->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
    if (!TestTrue(TEXT("The sidearm has a valid distinct inventory identity"), Body->OwnedWeapons.IsValidIndex(Sidearm) && Sidearm != Hmg)) { return false; }
    TestTrue(TEXT("Weapon mismatch fixture owns arrived cover and a real reload"), ReenterCover() && StartPendingReload());
    Body->EquippedWeaponIndex = Sidearm;
    Body->EquippedWeaponName = TEXT("12mm handgun");
    StepDecision();
    TestFalse(TEXT("Reload ownership for a non-equipped record cannot retain cover"), Body->bPreviewEnemyAltAITakingCover);
    Body->CancelEquippedWeaponReload();

    TestTrue(TEXT("Invalid deadline fixture owns arrived cover and a real reload"), ReenterCover() && StartPendingReload());
    Body->WeaponReloadCompletionTimeSeconds = std::numeric_limits<double>::quiet_NaN();
    StepDecision();
    TestFalse(TEXT("An invalid reload deadline cannot retain cover indefinitely"), Body->bPreviewEnemyAltAITakingCover);
    Body->CancelEquippedWeaponReload();

    TestTrue(TEXT("Nonprogressing infinite-ammo fixture owns cover and a real reload"), ReenterCover() && StartPendingReload());
    Body->bDeveloperInfiniteAmmoEnabled = true;
    StepDecision();
    TestFalse(TEXT("A reload disabled by the infinite-ammo policy cannot retain cover"), Body->bPreviewEnemyAltAITakingCover);
    Body->bDeveloperInfiniteAmmoEnabled = false;
    Body->CancelEquippedWeaponReload();

    TestTrue(TEXT("Removed-protection fixture owns arrived cover and a real reload"), ReenterCover() && StartPendingReload());
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    StepDecision();
    TestFalse(TEXT("Pending reload cannot retain a position after its actual protection disappears"), Body->bPreviewEnemyAltAITakingCover);
    TestTrue(TEXT("Loss of cover does not cancel or alter the inventory transaction"), Body->ReloadWeaponIndex == Hmg);
    Body->CancelEquippedWeaponReload();
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);

    TestTrue(TEXT("Foreign movement fixture owns cover and a real reload"), ReenterCover() && StartPendingReload());
    Controller->MoveToLocation(FVector(-700, 0, Cover.Location.Z), 20, false, true, false, true, nullptr, false);
    const FAIRequestID Foreign = Controller->GetCurrentMoveRequestID();
    StepDecision();
    TestTrue(TEXT("A stale arrived cover cannot stop an external movement request during reload"),
        Foreign.IsValid() && Controller->GetCurrentMoveRequestID() == Foreign && !Body->bPreviewEnemyAltAITakingCover);
    Body->CancelEquippedWeaponReload();

    TestTrue(TEXT("Lifecycle fixture owns cover and a real reload"), ReenterCover() && StartPendingReload());
    Body->bCombatDead = true;
    TestFalse(TEXT("Dead bodies cannot retain reload tactics"), Body->IsAltAICombatReloadPending());
    Body->bCombatDead = false;
    Body->SetPreviewWorldPaused(true);
    TestFalse(TEXT("Paused actors cannot retain reload tactics"), Body->IsAltAICombatReloadPending());
    TestFalse(TEXT("Pause retires cover ownership despite pending inventory"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    Body->SetPreviewWorldPaused(false);
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original never adopts enhanced reload cover retention"), Body->IsAltAICombatReloadPending());
    TestFalse(TEXT("Original transition retires enhanced cover ownership"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    TestEqual(TEXT("The tactical transition does not rewrite pending reload ownership"), Body->ReloadWeaponIndex, Hmg);
    Body->CancelEquippedWeaponReload();
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    TestTrue(TEXT("Destroyed-cover fixture owns cover and a real reload"), ReenterCover() && StartPendingReload());
    WallActor->Destroy();
    StepDecision();
    TestFalse(TEXT("Pending reload cannot retain cover whose protecting actor was destroyed"), Body->bPreviewEnemyAltAITakingCover);
    Body->ReleaseRuntimeMemory();
    TestFalse(TEXT("Released bodies cannot retain reload tactics"), Body->IsAltAICombatReloadPending());
    TestFalse(TEXT("Runtime memory release leaves no enhanced cover owner"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    return !HasAnyErrors();
}
#endif
