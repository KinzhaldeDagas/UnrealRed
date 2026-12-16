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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIInvestigationOwnershipRuntimeTest,
    "UnrealRed.AI.Alt.InvestigationOwnershipRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIInvestigationOwnershipRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("InvestigationOwnershipRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedInvestigationWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedInvestigationWorld()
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
        AddError(Error.IsEmpty() ? TEXT("Investigation world initialization failed.") : Error);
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
    if (!TestTrue(TEXT("Investigation runs on actual collision geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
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
    if (!TestNotNull(TEXT("Investigation owns a real navigation system"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("Investigation uses shipped dynamic navigation"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Controller || !Target || !Player) { AddError(TEXT("Investigation actors failed to spawn.")); return false; }
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(1200, 900, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    ARedFactionBrowserCharacter* Body = nullptr;
    UCharacterMovementComponent* Movement = nullptr;
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    const auto NewBody = [&]()
    {
        if (Body) { Body->SetActorEnableCollision(false); }
        Body = World->SpawnActor<ARedFactionBrowserCharacter>();
        if (!Body) { return false; }
        Body->bPreviewEnemy = true;
        Body->AIPipeline = ERedFactionAIPipeline::Unreal;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100;
        Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Body->SetActorLocation(FVector(0, 0, 96));
        Body->bCharacterVisualLoaded = true; // no decoded visual is needed for this real component fixture
        Body->DispatchBeginPlay();
        Controller->Possess(Body);
        if (!Controller->HasActorBegunPlay()) { Controller->DispatchBeginPlay(); }
        Body->SetActorTickEnabled(false);
        Controller->SetActorTickEnabled(false);
        Movement = Body->GetCharacterMovement();
        Movement->SetMovementMode(MOVE_Walking);
        Movement->MaxWalkSpeed = 450;
        Movement->SetComponentTickEnabled(false);
        Following->SetComponentTickEnabled(false);
        Controller->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
        return true;
    };
    if (!TestTrue(TEXT("Investigation possesses an initialized live enhanced body"), NewBody())) { return false; }
    const float Acceptance = FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal).MoveAcceptanceRadiusCentimeters;
    const auto Hear = [&](const FVector& Location)
    {
        Controller->AIPerceptionComponent->RegisterStimulus(Target, FAIStimulus(
            *GetDefault<UAISense_Hearing>(), 1.0f, Location, Body->GetActorLocation()));
        Controller->AIPerceptionComponent->ProcessStimuli();
    };
    const auto Start = [&](const FVector& Observation)
    {
        Hear(Observation);
        return Controller->UpdateUnrealInvestigation(Target, Acceptance);
    };
    const auto NoOwnedInvestigation = [&]()
    {
        return !Controller->InvestigationMoveId.IsValid() && !Controller->bInvestigationArrived;
    };
    TestTrue(TEXT("A sensed observation starts a complete real route"), Start(FVector(650, 0, 0)));
    const FAIRequestID Approach = Controller->InvestigationMoveId;
    if (!TestTrue(TEXT("Investigation captures the submitted path request"), Approach.IsValid())) { return false; }
    bool bStableApproach = true;
    for (int32 Frame = 0; Frame < 240 && !Controller->bInvestigationArrived; ++Frame)
    {
        constexpr float Step = 1.0f / 60.0f;
        World->Tick(LEVELTICK_All, Step);
        Controller->UpdateUnrealInvestigation(Target, Acceptance);
        bStableApproach &= Controller->InvestigationMoveId == Approach;
        Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
        Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
    }
    TestTrue(TEXT("Repeated memory queries retain one request during physical approach"), bStableApproach);
    TestTrue(TEXT("Actual path following and character movement latch owned arrival"), Controller->bInvestigationArrived);
    TestTrue(TEXT("Completed investigation meets its UE overlap reach policy"),
        Following->HasReached(Controller->InvestigationDestination, EPathFollowingReachMode::OverlapAgent, Acceptance));

    Controller->ClearUnrealInvestigation();
    Movement->StopMovementImmediately();
    Body->SetActorLocation(FVector(0, 0, 96));
    int32 ImmediateSuccesses = 0;
    const FDelegateHandle ImmediateHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID, const FPathFollowingResult& Result) { ImmediateSuccesses += Result.IsSuccess() ? 1 : 0; });
    TestTrue(TEXT("An observation at the current projected feet is admitted without a multi-point path"), Start(FVector::ZeroVector));
    TestTrue(TEXT("Already-at-goal is latched without claiming an active request"),
        Controller->bInvestigationArrived && !Controller->InvestigationMoveId.IsValid());
    TestEqual(TEXT("UE reports one genuine immediate-success completion"), ImmediateSuccesses, 1);
    for (int32 Repeat = 0; Repeat < 3; ++Repeat)
    {
        World->TimeSeconds += 0.5;
        TestTrue(TEXT("Same-location arrival remains handled"), Controller->UpdateUnrealInvestigation(Target, Acceptance));
    }
    TestEqual(TEXT("Retained arrival does not resubmit immediate requests"), ImmediateSuccesses, 1);
    Following->OnRequestFinished.Remove(ImmediateHandle);
    Body->SetActorLocation(FVector(0, -650, 96));
    TestTrue(TEXT("Displacement from a completed observation starts a route back"), Controller->UpdateUnrealInvestigation(Target, Acceptance));
    TestTrue(TEXT("An old arrival cannot survive physical displacement"), !Controller->bInvestigationArrived && Controller->InvestigationMoveId.IsValid());

    // An unchanged observation retry must not let MoveToLocation's implicit
    // abort overwrite a foreign observer's new route inside the UE wrapper.
    Controller->MoveToLocation(FVector(700, -700, 0), 20, false, true, false, true, nullptr, false);
    const FAIRequestID ForeignA = Controller->GetCurrentMoveRequestID();
    FAIRequestID ForeignB;
    bool bForeignCallback = false;
    const FDelegateHandle ForeignHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Request, const FPathFollowingResult&)
        {
            if (Request == ForeignA && !bForeignCallback)
            {
                bForeignCallback = true;
                Controller->MoveToLocation(FVector(-700, -700, 0), 20, false, true, false, true, nullptr, false);
                ForeignB = Controller->GetCurrentMoveRequestID();
            }
        });
    World->TimeSeconds += 0.6;
    Hear(FVector::ZeroVector);
    TestTrue(TEXT("The interrupted retry reports a newer live movement decision"), Controller->UpdateUnrealInvestigation(Target, Acceptance));
    Following->OnRequestFinished.Remove(ForeignHandle);
    TestTrue(TEXT("Real foreign A abort creates foreign B"), bForeignCallback && ForeignB.IsValid() && ForeignB != ForeignA);
    TestTrue(TEXT("The outer retry preserves B instead of replacing or adopting it"),
        Controller->GetCurrentMoveRequestID() == ForeignB && NoOwnedInvestigation());
    Controller->StopMovement();
    Controller->ClearUnrealInvestigation();

    // Lifecycle changes made synchronously by abort observers invalidate the
    // outer invocation before it may issue a replacement navigation request.
    TestTrue(TEXT("Pause callback setup owns a real route"), Start(FVector(600, 0, 0)));
    const FAIRequestID BeforePause = Controller->InvestigationMoveId;
    bool bPauseCallback = false;
    bool bPauseReacquired = false;
    const FDelegateHandle PauseHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Request, const FPathFollowingResult&)
        {
            if (Request == BeforePause && !bPauseCallback)
            {
                bPauseCallback = true;
                Body->SetPreviewWorldPaused(true);
                bPauseReacquired = Controller->UpdateUnrealInvestigation(Target, Acceptance);
            }
        });
    TestFalse(TEXT("An outer observation update cannot continue after its abort callback pauses the body"), Start(FVector(-600, 0, 0)));
    Following->OnRequestFinished.Remove(PauseHandle);
    TestTrue(TEXT("The real pause callback ran"), bPauseCallback);
    TestFalse(TEXT("Paused callbacks cannot reacquire investigation"), bPauseReacquired);
    TestTrue(TEXT("Pause retires old ownership and leaves no replacement route"), NoOwnedInvestigation() && !Controller->GetCurrentMoveRequestID().IsValid());
    Body->SetPreviewWorldPaused(false);
    TestFalse(TEXT("Resume cannot revive the retired request"), Controller->GetCurrentMoveRequestID().IsValid());
    TestTrue(TEXT("A resumed live body can investigate a new observation"), Start(FVector(600, 0, 0)));

    const FAIRequestID BeforeRelease = Controller->InvestigationMoveId;
    bool bReleaseCallback = false;
    bool bReleaseReacquired = false;
    const FDelegateHandle ReleaseHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Request, const FPathFollowingResult&)
        {
            if (Request == BeforeRelease && !bReleaseCallback)
            {
                bReleaseCallback = true;
                Body->ReleaseRuntimeMemory();
                bReleaseReacquired = Controller->UpdateUnrealInvestigation(Target, Acceptance);
            }
        });
    TestFalse(TEXT("An outer observation update cannot continue after body memory release"), Start(FVector(-600, 300, 0)));
    Following->OnRequestFinished.Remove(ReleaseHandle);
    TestTrue(TEXT("Memory release ran during actual abort notification"), bReleaseCallback);
    TestFalse(TEXT("Released callbacks cannot reacquire investigation"), bReleaseReacquired);
    TestTrue(TEXT("Release leaves neither owned intent nor a replacement path"), NoOwnedInvestigation() && !Controller->GetCurrentMoveRequestID().IsValid());

    if (!TestTrue(TEXT("A replacement body is available for direct lifecycle checks"), NewBody())) { return false; }
    for (const bool bCover : {false, true})
    {
        const bool bStarted = bCover ? Controller->RequestUnrealCoverMove(FVector(600, 0, 0), Acceptance) : Start(FVector(600, 0, 0));
        TestTrue(TEXT("Direct pause setup has a real owned request"), bStarted && Controller->GetCurrentMoveRequestID().IsValid());
        const FAIRequestID Retiring = Controller->GetCurrentMoveRequestID();
        bool bReacquired = false;
        bool bAborted = false;
        const FDelegateHandle Handle = Following->OnRequestFinished.AddLambda(
            [&](FAIRequestID Request, const FPathFollowingResult&)
            {
                if (Request == Retiring)
                {
                    bAborted = true;
                    bReacquired |= Controller->UpdateUnrealInvestigation(Target, Acceptance);
                    bReacquired |= Controller->RequestUnrealCoverMove(FVector(-600, 0, 0), Acceptance);
                }
            });
        Body->SetPreviewWorldPaused(true);
        Following->OnRequestFinished.Remove(Handle);
        TestTrue(TEXT("Direct pause really aborts its owned navigation request"), bAborted);
        TestFalse(TEXT("Direct pause publishes unavailability before either owner can reacquire"), bReacquired);
        TestTrue(TEXT("Direct pause clears investigation and cover owners"), NoOwnedInvestigation() && !Controller->CoverMoveId.IsValid() && !Controller->bCoverMoveArrived);
        TestFalse(TEXT("Direct pause leaves no owned route active"), Controller->GetCurrentMoveRequestID().IsValid());
        Body->SetPreviewWorldPaused(false);
    }
    for (const bool bCover : {false, true})
    {
        if (!TestTrue(TEXT("Each release case starts a new live body"), NewBody())) { return false; }
        TestTrue(TEXT("Direct release setup has an owned path"), bCover ? Controller->RequestUnrealCoverMove(FVector(600, 0, 0), Acceptance) : Start(FVector(600, 0, 0)));
        const FAIRequestID Retiring = Controller->GetCurrentMoveRequestID();
        bool bReacquired = false;
        bool bAborted = false;
        const FDelegateHandle Handle = Following->OnRequestFinished.AddLambda(
            [&](FAIRequestID Request, const FPathFollowingResult&)
            {
                if (Request == Retiring)
                {
                    bAborted = true;
                    bReacquired |= Controller->UpdateUnrealInvestigation(Target, Acceptance);
                    bReacquired |= Controller->RequestUnrealCoverMove(FVector(-600, 0, 0), Acceptance);
                }
            });
        Body->ReleaseRuntimeMemory();
        Following->OnRequestFinished.Remove(Handle);
        TestTrue(TEXT("Direct release really aborts its owned path"), bAborted);
        TestFalse(TEXT("Direct release prevents synchronous decision reacquisition"), bReacquired);
        TestTrue(TEXT("Direct release clears all tested ownership"), NoOwnedInvestigation() && !Controller->CoverMoveId.IsValid() && !Controller->bCoverMoveArrived);
        TestFalse(TEXT("Direct release leaves no owned route active"), Controller->GetCurrentMoveRequestID().IsValid());
    }

    if (!TestTrue(TEXT("Foreign lifecycle checks use a fresh live body"), NewBody())) { return false; }
    Controller->MoveToLocation(FVector(700, 0, 0), 20, false, true, false, true, nullptr, false);
    const FAIRequestID ForeignLifecycle = Controller->GetCurrentMoveRequestID();
    TestTrue(TEXT("Foreign lifecycle fixture submits an actual path"), ForeignLifecycle.IsValid());
    Body->SetPreviewWorldPaused(true);
    // The established pause calls StopMovementImmediately, whose UE nav
    // implementation aborts any path. Owned cleanup must not adopt that path.
    TestTrue(TEXT("Pause retains its existing immediate-stop contract without adopting external movement"),
        !Controller->GetCurrentMoveRequestID().IsValid() && NoOwnedInvestigation());
    Body->SetPreviewWorldPaused(false);
    Controller->MoveToLocation(FVector(700, 0, 0), 20, false, true, false, true, nullptr, false);
    const FAIRequestID ForeignRelease = Controller->GetCurrentMoveRequestID();
    TestTrue(TEXT("Memory release is tested against a newly submitted external path"),
        ForeignRelease.IsValid() && ForeignRelease != ForeignLifecycle);
    Body->ReleaseRuntimeMemory();
    TestTrue(TEXT("Memory release does not claim or stop external movement"), Controller->GetCurrentMoveRequestID() == ForeignRelease && NoOwnedInvestigation());
    Controller->StopMovement();

    if (!TestTrue(TEXT("Possession callback setup uses a live body"), NewBody())) { return false; }
    TestTrue(TEXT("Possession callback setup starts an owned route"), Start(FVector(600, 0, 0)));
    const FAIRequestID OldBodyRequest = Controller->InvestigationMoveId;
    const auto* OldBody = Body;
    bool bPossessionCallback = false;
    bool bNewBodyStarted = false;
    FAIRequestID NewBodyRequest;
    const FDelegateHandle PossessionHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Request, const FPathFollowingResult&)
        {
            if (Request == OldBodyRequest && !bPossessionCallback)
            {
                bPossessionCallback = true;
                if (NewBody())
                {
                    bNewBodyStarted = Start(FVector(0, 700, 0));
                    NewBodyRequest = Controller->InvestigationMoveId;
                }
            }
        });
    Controller->UpdateUnrealInvestigation(Target, Acceptance); // unchanged queries retain the old route
    TestFalse(TEXT("The old invocation does not claim success for a different possessed body"), Start(FVector(-600, 0, 0)));
    Following->OnRequestFinished.Remove(PossessionHandle);
    TestTrue(TEXT("A real abort callback changes possession and submits a new observation route"),
        bPossessionCallback && bNewBodyStarted && Body != OldBody && NewBodyRequest.IsValid());
    TestTrue(TEXT("Old-body cleanup preserves the new body's exact route and owner"),
        Controller->GetCurrentMoveRequestID() == NewBodyRequest && Controller->InvestigationMoveId == NewBodyRequest && Controller->InvestigationPawn.Get() == Body);
    Controller->ClearUnrealInvestigation();
    Body->bCombatDead = true;
    TestFalse(TEXT("Dead bodies cannot admit investigation"), Start(FVector(500, 0, 0)));
    Body->bCombatDead = false;

    TestTrue(TEXT("Nested retirement starts with a real investigation request"), Start(FVector(500, 0, 0)));
    const FAIRequestID BeforeEndPlay = Controller->InvestigationMoveId;
    bool bNestedEndPlay = false;
    const FDelegateHandle EndPlayHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Request, const FPathFollowingResult&)
        {
            if (Request == BeforeEndPlay && !bNestedEndPlay)
            {
                bNestedEndPlay = true;
                Controller->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
            }
        });
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Following->OnRequestFinished.Remove(EndPlayHandle);
    TestTrue(TEXT("A real pipeline-reset abort can retire the retained controller"), bNestedEndPlay && !Controller->HasActorBegunPlay());
    TestTrue(TEXT("Ending play during a temporary reset remains blocked after the reset returns"), Controller->AreUnrealMovementRequestsBlocked());
    TestTrue(TEXT("An outer reset cannot renew the listener of its synchronously retired controller"),
        Controller->AIPerceptionComponent->GetListenerId() == FPerceptionListenerID::InvalidID());
    // Isolate movement retirement from listener/memory cleanup: even a cached
    // valid observation cannot authorize the retained controller to move.
    Controller->RecordThreatStimulus(Target, FVector(500, 0, 0), false, 0.0f);
    FVector RetainedObservation;
    float RetainedAge = 0;
    TestTrue(TEXT("Retirement admission is checked with otherwise valid sensory memory"),
        Controller->GetUnrealLastKnownTargetLocation(Target, RetainedObservation, RetainedAge));
    TestFalse(TEXT("The retired controller cannot reopen investigation after the setter returns"), Controller->UpdateUnrealInvestigation(Target, Acceptance));
    TestFalse(TEXT("The retired controller cannot reopen cover after the setter returns"), Controller->RequestUnrealCoverMove(FVector(500, 0, 0), Acceptance));
    TestFalse(TEXT("Retirement leaves no replacement path"), Controller->GetCurrentMoveRequestID().IsValid());
    Controller->UnregisterAllComponents();
    Controller->RegisterAllComponents();
    Controller->PreInitializeComponents();
    Controller->InitializeComponents();
    Controller->PostInitializeComponents();
    Controller->DispatchBeginPlay(true);
    Controller->SetActorTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    TestTrue(TEXT("Actual retained-controller reentry enters a new BeginPlay"), Controller->HasActorBegunPlay());
    TestFalse(TEXT("A new BeginPlay clears persistent movement retirement"), Controller->AreUnrealMovementRequestsBlocked());
    TestTrue(TEXT("Actual reentry registers a fresh perception listener"),
        Controller->AIPerceptionComponent->GetListenerId() != FPerceptionListenerID::InvalidID());
    TestTrue(TEXT("A fresh observation after real reentry can again own navigation"), Start(FVector(0, -700, 0)));
    TestTrue(TEXT("Reentry receives a new request identity"), Controller->InvestigationMoveId.IsValid() && Controller->InvestigationMoveId != BeforeEndPlay);
    Controller->ClearUnrealInvestigation();
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original never enters enhanced investigation"), Controller->UpdateUnrealInvestigation(Target, Acceptance));
    TestFalse(TEXT("Original admission leaves no navigation request"), Controller->GetCurrentMoveRequestID().IsValid());
    return true;
}
#endif
