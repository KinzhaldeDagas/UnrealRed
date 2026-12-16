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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAICoverArrivalRuntimeTest,
    "UnrealRed.AI.Alt.CoverArrivalRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAICoverArrivalRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("CoverArrivalRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedCoverWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedCoverWorld()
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
        AddError(Error.IsEmpty() ? TEXT("The cover world failed to initialize.") : Error);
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
    if (!TestTrue(TEXT("The cover fixture has actual collision floor geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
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
    if (!TestNotNull(TEXT("The cover world owns runtime navigation"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("Cover uses the shipped dynamic navigation policy"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    if (!Body || !Target || !Player || !Controller) { AddError(TEXT("The real cover actors failed to spawn.")); return false; }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->bLifeInitialized = true;
    Body->CurrentLife = 25;
    Body->MaximumLife = 100;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->bCharacterVisualLoaded = true; // the component movement test needs no decoded body mesh
    Body->DispatchBeginPlay();
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(1000, 0, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    Controller->Possess(Body);
    Controller->DispatchBeginPlay();
    UCharacterMovementComponent* Movement = Body->GetCharacterMovement();
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Movement->SetComponentTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    Movement->SetMovementMode(MOVE_Walking);
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Body->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Body->bRetailMissionAIHolsterState = true;
    Controller->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    const auto Hear = [&]()
    {
        Controller->AIPerceptionComponent->RegisterStimulus(Target, FAIStimulus(
            *GetDefault<UAISense_Hearing>(), 1.0f, Target->GetActorLocation(), Body->GetActorLocation()));
        Controller->AIPerceptionComponent->ProcessStimuli();
    };
    Hear();
    const FVector ThreatEye = Target->GetActorLocation() + FVector(0, 0, 46);
    Body->UpdatePreviewEnemyCombatTarget(Target, ThreatEye,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Remembered);
    auto* WallActor = World->SpawnActor<AActor>();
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
    if (!TestTrue(TEXT("The cover destination projects onto actual Recast navigation"),
        Navigation->ProjectPointToNavigation(FVector::ZeroVector, Cover, FVector(100, 100, 150)))) { return false; }
    const float Acceptance = FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal).MoveAcceptanceRadiusCentimeters;
    Body->SetActorLocation(Cover.Location + FVector(0, -100, 96));
    TestTrue(TEXT("UE overlap reach already accepts the old 100 cm stopping band"),
        Following->HasReached(Cover.Location, EPathFollowingReachMode::OverlapAgent, Acceptance));
    TestFalse(TEXT("Exact cover reach rejects that premature stopping band"),
        Following->HasReached(Cover.Location, EPathFollowingReachMode::ExactLocation, Acceptance));
    TestTrue(TEXT("Cover submits a real remaining move from the old overlap band"), Controller->RequestUnrealCoverMove(Cover.Location, Acceptance));
    TestTrue(TEXT("The overlap band cannot be misclassified as immediate cover arrival"), Controller->CoverMoveId.IsValid());
    Controller->ClearUnrealCoverMove();
    Body->SetActorLocation(Cover.Location + FVector(0, -650, 96));
    TestTrue(TEXT("A longer complete route starts toward actual cover"), Controller->RequestUnrealCoverMove(Cover.Location, Acceptance));
    const FAIRequestID ApproachRequest = Controller->CoverMoveId;
    Body->bPreviewEnemyAltAITakingCover = true;
    Body->bPreviewEnemyAltAIHasTacticalDestination = true;
    Body->PreviewEnemyAltAITacticalDestination = Cover.Location;
    Body->PreviewEnemyAltAICoverHoldSeconds = 1.35f;
    const auto StepCombat = [&]()
    {
        constexpr float Step = 1.0f / 60.0f;
        World->Tick(LEVELTICK_All, Step);
        Body->UpdatePreviewEnemyMovement(Step);
        Movement->SetComponentTickEnabled(false);
        Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
        Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
    };
    FVector OwnedDestination;
    bool bArrived = false;
    for (int32 Frame = 0; Frame < 240; ++Frame)
    {
        StepCombat();
        if (Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived) && bArrived) { break; }
        if (!TestTrue(TEXT("Cover approach retains its original real request"), Controller->GetCurrentMoveRequestID() == ApproachRequest)) { break; }
    }
    TestTrue(TEXT("Actual path following and CharacterMovement produce an owned arrival"),
        Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived) && bArrived);
    TestTrue(TEXT("The real stop lies inside the same exact cover acceptance"),
        FVector::Dist2D(Body->GetActorLocation(), Cover.Location) <= Acceptance);
    TestTrue(TEXT("The arrived body is actually protected at its current position"), Controller->IsUnrealCoverAtCurrentLocation(ThreatEye, Target));
    StepCombat();
    const float HoldBefore = Body->PreviewEnemyAltAICoverHoldSeconds;
    StepCombat();
    TestTrue(TEXT("Sight loss after physical arrival retains and advances the cover hold"),
        Body->bPreviewEnemyAltAITakingCover && Body->PreviewEnemyAltAICoverHoldSeconds > 0 &&
            Body->PreviewEnemyAltAICoverHoldSeconds < HoldBefore);
    TestFalse(TEXT("Holding completed cover does not submit investigation movement"), Controller->GetCurrentMoveRequestID().IsValid());
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    StepCombat();
    TestFalse(TEXT("Removal of actual protection ends cover rather than trusting the endpoint's old test"), Body->bPreviewEnemyAltAITakingCover);
    TestFalse(TEXT("Invalid cover releases its completed ownership"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    Controller->ClearUnrealInvestigation();

    TestTrue(TEXT("A new cover request establishes the foreign-completion fixture"), Controller->RequestUnrealCoverMove(FVector(0, 700, Cover.Location.Z), Acceptance));
    const FAIRequestID RetiredCoverRequest = Controller->CoverMoveId;
    Controller->MoveToLocation(FVector(0, -700, Cover.Location.Z), 20, false, true, false, true, nullptr, false);
    const FAIRequestID ForeignRequest = Controller->GetCurrentMoveRequestID();
    Controller->ClearUnrealCoverMove();
    TestTrue(TEXT("Cover cleanup preserves a newer foreign request"), ForeignRequest.IsValid() && Controller->GetCurrentMoveRequestID() == ForeignRequest);
    const FPathFollowingResult Success(EPathFollowingResult::Success, FPathFollowingResultFlags::None);
    Controller->OnMoveCompleted(RetiredCoverRequest, Success);
    TestFalse(TEXT("A stale cover completion cannot latch arrival over foreign movement"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    Following->OnPathFinished(Success);
    TestFalse(TEXT("A real foreign completion cannot become cover arrival"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));

    TestTrue(TEXT("The reentrant fixture starts another owned cover route"),
        Controller->RequestUnrealCoverMove(FVector(0, 700, Cover.Location.Z), Acceptance));
    const FAIRequestID AbortedCover = Controller->CoverMoveId;
    FAIRequestID CallbackMove = FAIRequestID::InvalidRequest;
    const FDelegateHandle Callback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == AbortedCover && Result.Code == EPathFollowingResult::Aborted)
            {
                Controller->MoveToLocation(FVector(-700, 0, Cover.Location.Z), 20, false, true, false, true, nullptr, false);
                CallbackMove = Controller->GetCurrentMoveRequestID();
            }
        });
    TestTrue(TEXT("An outer cover request reports newer callback movement as handled"),
        Controller->RequestUnrealCoverMove(FVector(700, 0, Cover.Location.Z), Acceptance));
    Following->OnRequestFinished.Remove(Callback);
    TestTrue(TEXT("Cover replacement never stops or adopts a callback's foreign request"),
        CallbackMove.IsValid() && Controller->GetCurrentMoveRequestID() == CallbackMove &&
            !Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    Controller->StopMovement();

    // Exercise the character's visible Advance policy with a real short-range
    // decoded weapon. The route must remain a location snapshot while the
    // observed player relocates without another successful sight sample.
    if (!TestTrue(TEXT("The selected installation supplies the real retail Laser"),
        Body->AcquireWeaponInternal(TEXT("Laser"), FString(), FString(), 200, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Laser = Body->FindOwnedWeaponIndexByName(TEXT("Laser"));
    Body->EquippedWeaponIndex = Laser;
    Body->EquippedWeaponName = TEXT("Laser");
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->CurrentLife = 100;
    Body->ClearPreviewEnemyCombatTarget();
    Movement->StopMovementImmediately();
    Body->SetActorLocation(FVector(0, 0, 96));
    Target->SetActorLocation(FVector(1500, 0, 96));
    Controller->AIPerceptionComponent->RegisterStimulus(Target, FAIStimulus(
        *GetDefault<UAISense_Sight>(), 1.0f, Target->GetActorLocation(), Body->GetActorLocation()));
    Controller->AIPerceptionComponent->ProcessStimuli();
    Body->PreviewEnemyCombatTargetThinkSeconds = 0;
    Body->PreviewEnemyRetargetSeconds = 0;
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("Visible out-of-range combat submits a real Advance route"), Controller->GetCurrentMoveRequestID().IsValid());
    TestNull(TEXT("Unreal Advance never binds the live player as a navigation goal"), Following->GetMoveGoal());
    const FVector ObservedAdvanceGoal = Controller->GetImmediateMoveDestination();
    Target->SetActorLocation(FVector(-1500, 1000, 96));
    Body->PreviewEnemyRetargetSeconds = 0;
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("Refreshing Advance without a new sample retains the observed goal"),
        Controller->GetImmediateMoveDestination().Equals(ObservedAdvanceGoal, 1.0f));
    TestNull(TEXT("A silently relocated target remains absent from path actor ownership"), Following->GetMoveGoal());
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original cannot request enhanced cover movement"), Controller->RequestUnrealCoverMove(Cover.Location, Acceptance));
    TestFalse(TEXT("Pipeline reset retires all cover ownership"), Controller->GetUnrealCoverMoveState(OwnedDestination, bArrived));
    return !HasAnyErrors();
}
#endif
