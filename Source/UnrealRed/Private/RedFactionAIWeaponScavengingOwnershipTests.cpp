#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionWeaponPickupActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NavigationSystemBase.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "RedFactionInstallSubsystem.h"

namespace
{
    struct FScopedScavengingOwnershipWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedScavengingOwnershipWorld()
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

        bool Initialize(const FString& InstallRoot, FString& Error)
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            URedFactionInstallSubsystem* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error)) { return false; }
            World->CreateAISystem();
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            World->GetWorldSettings()->NotifyBeginPlay();
            AActor* Floor = World->SpawnActor<AActor>();
            UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Floor);
            Floor->SetRootComponent(Mesh);
            Floor->AddInstanceComponent(Mesh);
            Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
            if (!Mesh->GetStaticMesh()) { return false; }
            Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Mesh->SetCollisionResponseToAllChannels(ECR_Block);
            Mesh->SetMobility(EComponentMobility::Static);
            Mesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(44, 44, 0.2)));
            Mesh->RegisterComponent();
            ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(Box);
            Box->SetupAttachment(Bounds->GetRootComponent());
            Box->SetBoxExtent(FVector(2400, 2400, 500));
            Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Box->SetCanEverAffectNavigation(false);
            Box->RegisterComponent();
            FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
            UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
            if (!Navigation) { return false; }
            Navigation->OnNavigationBoundsUpdated(Bounds);
            ANavigationData* Data = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
            if (!Data || !Data->SupportsRuntimeGeneration()) { return false; }
            Navigation->ReleaseInitialBuildingLock();
            Navigation->Build();
            Data->EnsureBuildCompletion();
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIWeaponScavengingOwnershipRuntimeTest,
    "UnrealRed.AI.Alt.WeaponScavengingOwnershipRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIWeaponScavengingOwnershipRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("WeaponScavengingOwnershipRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    FScopedScavengingOwnershipWorld Fixture;
    FString Error;
    if (!TestTrue(TEXT("The source-backed ownership fixture builds actual collision and navigation"), Fixture.Initialize(InstallRoot, Error)))
    {
        if (!Error.IsEmpty()) { AddError(Error); }
        return false;
    }
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!Level || !Controller) { AddError(TEXT("Ownership fixture actors failed to spawn.")); return false; }
    Level->ImportedLevel.LogicalFileName = TEXT("scavenging_callback_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    const auto SpawnBody = [&](const FVector& Location)
    {
        auto* Body = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (Body)
        {
            Body->bPreviewEnemy = true;
            Body->AIPipeline = ERedFactionAIPipeline::Unreal;
            Body->bLifeInitialized = true;
            Body->CurrentLife = Body->MaximumLife = 100;
            Body->PreviewEnemyLevelActor = Level;
            Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
            Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
            Body->SetActorLocation(Location);
            Body->SetActorTickEnabled(false);
            Body->GetCharacterMovement()->SetComponentTickEnabled(false);
            Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        }
        return Body;
    };
    ARedFactionBrowserCharacter* Body = SpawnBody(FVector(0, 0, 96));
    ARedFactionBrowserCharacter* OtherBody = SpawnBody(FVector(-800, 400, 96));
    if (!Body || !OtherBody) { AddError(TEXT("Recovery claimants failed to spawn.")); return false; }
    Controller->Possess(Body);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->SetActorTickEnabled(false);
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    Following->SetComponentTickEnabled(false);
    FRedFactionDroppedWeaponPickup Drop;
    Drop.WeaponName = TEXT("12mm handgun");
    Drop.ItemClassName = TEXT("Handgun");
    Drop.PickupCount = 24;
    Drop.SpawnTransform = FTransform(FVector(800, 0, 40));
    ARedFactionWeaponPickupActor* Pickup = Level->SpawnDroppedWeaponPickup(Drop);
    if (!TestNotNull(TEXT("The real level factory creates the source-owned drop"), Pickup)) { return false; }
    Pickup->PickupSphereComponent->SetCanEverAffectNavigation(false);
    float Gain = 0;
    if (!TestTrue(TEXT("The live synthetic claimant observes a useful source-owned weapon"),
        Controller->HasActorBegunPlay() && Body->HasActorBegunPlay() &&
        Controller->CanObserveScavengingPickup(Pickup) && Pickup->TryEvaluateAltAIRecovery(Body, Gain))) { return false; }
    const auto StartPriorMove = [&]() -> FAIRequestID
    {
        Controller->ClearUnrealWeaponScavenging();
        Controller->ClearUnrealInvestigation();
        Controller->ClearUnrealCoverMove();
        Controller->StopMovement();
        Controller->NextScavengingObservationTime = 0;
        const auto Result = Controller->MoveToLocation(FVector(0, -800, 0), 20, true, true, false, false, nullptr, false);
        TestEqual(TEXT("The fixture starts an actual prior navigation request"), Result, EPathFollowingRequestResult::RequestSuccessful);
        return Controller->GetCurrentMoveRequestID();
    };
    const auto CheckNoOrphanLease = [&]()
    {
        uint32 OtherToken = 0;
        TestTrue(TEXT("A superseded provisional claim leaves the pickup available to a competing eligible body"),
            Pickup->TryReserveForAltAI(OtherBody, 3, OtherToken));
        Pickup->ReleaseAltAIReservation(OtherBody, OtherToken);
        TestEqual(TEXT("Movement callbacks never manufacture a pickup receipt"), Body->OwnedWeapons.Num(), 0);
    };

    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("The first takeover fixture begins with a real owned cover route"),
        Controller->RequestUnrealCoverMove(FVector(0, -800, 0), 20));
    FAIRequestID PriorMove = Controller->GetCurrentMoveRequestID();
    if (!TestTrue(TEXT("The first abort fixture has a valid request ID"), PriorMove.IsValid())) { return false; }
    FAIRequestID CallbackMove;
    bool bCallbackRan = false;
    FDelegateHandle CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted)
            {
                bCallbackRan = true;
                Controller->MoveToLocation(FVector(0, 900, 0), 20, true, true, false, false, nullptr, false);
                CallbackMove = Controller->GetCurrentMoveRequestID();
            }
        });
    TestTrue(TEXT("Scavenging reports a synchronous newer movement decision as handled"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestTrue(TEXT("The real completion observer submitted a distinct live request"), bCallbackRan && CallbackMove.IsValid() && CallbackMove != PriorMove);
    TestTrue(TEXT("The outer acquisition does not abort the callback's newer move"), Controller->GetCurrentMoveRequestID() == CallbackMove);
    TestFalse(TEXT("The superseded acquisition publishes no scavenging owner"), Controller->ScavengingPickup.IsValid());
    CheckNoOrphanLease();

    PriorMove = StartPriorMove();
    uint32 ProvisionalToken = 0;
    uint32 AdoptedToken = 0;
    FAIRequestID AdoptedMove;
    bool bNestedAcquisition = false;
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted)
            {
                // Observe the already-held same-claimant token, then explicitly
                // admit a newer observation turn for the nested acquisition.
                TestTrue(TEXT("The outer transaction really holds a provisional reservation"),
                    Pickup->TryReserveForAltAI(Body, 3, ProvisionalToken));
                Controller->NextScavengingObservationTime = 0;
                bNestedAcquisition = Controller->UpdateUnrealWeaponScavenging();
                AdoptedToken = Controller->ScavengingLeaseGeneration;
                AdoptedMove = Controller->ScavengingMoveId;
            }
        });
    TestTrue(TEXT("The outer update preserves a reentrant same-pickup acquisition"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestTrue(TEXT("The nested call creates a real owned route"), bNestedAcquisition && AdoptedMove.IsValid());
    TestEqual(TEXT("Same-claimant renewal adopts the same reservation generation"), AdoptedToken, ProvisionalToken);
    TestTrue(TEXT("Outer cleanup cannot release the token adopted by a newer request"),
        Pickup->IsReservedByAltAI(Body, AdoptedToken) && Controller->ScavengingPickup.Get() == Pickup &&
        Controller->GetCurrentMoveRequestID() == AdoptedMove);
    TestTrue(TEXT("The next ordinary update retains the callback-owned route"), Controller->UpdateUnrealWeaponScavenging());
    TestTrue(TEXT("The adopted request remains stable after the outer stack unwinds"), Controller->ScavengingMoveId == AdoptedMove);
    Controller->ClearUnrealWeaponScavenging();
    CheckNoOrphanLease();

    // Test callback invalidation independently of newer movement. A benign
    // cancellation must not leave an idle controller claiming to handle a tick.
    PriorMove = StartPriorMove();
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted)
            {
                Controller->ClearUnrealWeaponScavenging();
            }
        });
    TestFalse(TEXT("A callback that cancels without replacement does not trap idle movement"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestFalse(TEXT("Benign reentrant cancellation leaves no current request"), Controller->GetCurrentMoveRequestID().IsValid());
    CheckNoOrphanLease();

    PriorMove = StartPriorMove();
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted)
            {
                Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(2);
            }
        });
    TestFalse(TEXT("A callback's level-generation change rejects the captured reservation before route publication"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestFalse(TEXT("Source invalidation leaves neither a stale move nor a scavenging claim"),
        Controller->GetCurrentMoveRequestID().IsValid() || Controller->ScavengingPickup.IsValid());
    CheckNoOrphanLease();

    PriorMove = StartPriorMove();
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted) { Controller->UnPossess(); }
        });
    TestFalse(TEXT("Possession loss inside completion cannot republish an old body's pickup intent"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestNull(TEXT("The controller remains unpossessed after the outer acquisition returns"), Controller->GetPawn());
    TestFalse(TEXT("Possession loss retires scavenging state"), Controller->ScavengingPickup.IsValid());
    CheckNoOrphanLease();
    Controller->Possess(Body);
    Controller->SetControlRotation(FRotator::ZeroRotator);

    PriorMove = StartPriorMove();
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == PriorMove && Result.Code == EPathFollowingResult::Aborted)
            {
                Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
            }
        });
    TestFalse(TEXT("Switching to Original during completion retires the outer Unreal acquisition"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestEqual(TEXT("The callback's Original selection is preserved"), Controller->GetAIPipeline(), ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original owns no inherited scavenging request"), Controller->ScavengingPickup.IsValid() || Controller->GetCurrentMoveRequestID().IsValid());
    CheckNoOrphanLease();
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);

    // Already-at-goal takes UE's synchronous successful completion path. Move
    // the goal to the standing body to exercise that callback. Coincident
    // endpoints need no travel and may produce an invalid one-point Recast
    // path; reached-goal admission must still reach UE's completion boundary.
    Pickup->SetActorLocation(FVector(0, 0, 40));
    Controller->StopMovement();
    Controller->NextScavengingObservationTime = 0;
    FNavLocation ImmediateGoal;
    auto* Navigation = UNavigationSystemV1::GetCurrent(Fixture.World);
    if (!TestTrue(TEXT("The immediate-completion candidate is freshly observed and useful"),
        Controller->CanObserveScavengingPickup(Pickup) && Pickup->TryEvaluateAltAIRecovery(Body, Gain)) ||
        !TestTrue(TEXT("The stationary immediate goal projects onto real navigation"),
            Navigation && Navigation->ProjectPointToNavigation(Pickup->GetActorLocation(), ImmediateGoal, FVector(80, 80, 180))))
    {
        return false;
    }
    if (!TestTrue(TEXT("The admitted stationary goal is inside the actual capsule reach band"),
        Following->HasReached(ImmediateGoal.Location, EPathFollowingReachMode::OverlapAgent, 0)))
    {
        return false;
    }
    bCallbackRan = false;
    CallbackMove = FAIRequestID::InvalidRequest;
    CallbackHandle = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (!bCallbackRan && Result.IsSuccess())
            {
                bCallbackRan = true;
                Controller->MoveToLocation(FVector(0, 900, 0), 20, true, true, false, false, nullptr, false);
                CallbackMove = Controller->GetCurrentMoveRequestID();
            }
        });
    TestTrue(TEXT("A successful immediate completion can hand control to a newer real move"), Controller->UpdateUnrealWeaponScavenging());
    Following->OnRequestFinished.Remove(CallbackHandle);
    TestTrue(TEXT("The fixture executes the real immediate-completion callback"), bCallbackRan && CallbackMove.IsValid());
    TestTrue(TEXT("Returned move identity prevents claiming the callback's foreign request as scavenging"),
        Controller->GetCurrentMoveRequestID() == CallbackMove && !Controller->ScavengingPickup.IsValid());
    CheckNoOrphanLease();
    Controller->StopMovement();
    Pickup->SetActorLocation(FVector(800, 0, 40));
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("After all callback invalidations a fresh valid acquisition still works"), Controller->UpdateUnrealWeaponScavenging());
    TestTrue(TEXT("The fresh acquisition owns its exact real route and token"),
        Controller->ScavengingMoveId.IsValid() && Controller->GetCurrentMoveRequestID() == Controller->ScavengingMoveId &&
        Pickup->IsReservedByAltAI(Body, Controller->ScavengingLeaseGeneration));
    Controller->ClearUnrealWeaponScavenging();
    CheckNoOrphanLease();
    Pickup->SetActorLocation(FVector(0, 0, 40));
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("A stationary overlapping pickup is admitted without a nonzero route"),
        Controller->UpdateUnrealWeaponScavenging());
    TestTrue(TEXT("The no-travel recovery owns an actual reached goal"),
        Controller->bScavengingArrived && Controller->ScavengingPickup.Get() == Pickup);
    TestEqual(TEXT("Reached-goal admission alone never grants inventory"), Body->OwnedWeapons.Num(), 0);
    TestTrue(TEXT("The next update collects only through the real capsule/sphere contact transaction"),
        Controller->UpdateUnrealWeaponScavenging());
    TestEqual(TEXT("Stationary physical contact grants exactly one decoded weapon"), Body->OwnedWeapons.Num(), 1);
    TestFalse(TEXT("The collected stationary drop retires from its owning level"), Level->IsCurrentDroppedWeaponPickup(Pickup));
    return !HasAnyErrors();
}
#endif
