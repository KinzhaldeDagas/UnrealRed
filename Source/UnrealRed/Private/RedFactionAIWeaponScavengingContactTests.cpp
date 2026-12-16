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
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "RedFactionInstallSubsystem.h"

namespace
{
    struct FScopedScavengingContactWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedScavengingContactWorld()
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
            // A finite physical floor supplies a genuine eastern navigation edge.
            Mesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(20, 24, 0.2)));
            Mesh->RegisterComponent();
            ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(Box);
            Box->SetupAttachment(Bounds->GetRootComponent());
            Box->SetBoxExtent(FVector(1400, 1500, 500));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIWeaponScavengingContactRuntimeTest,
    "UnrealRed.AI.Alt.WeaponScavengingContactRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIWeaponScavengingContactRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("WeaponScavengingContactRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    FScopedScavengingContactWorld Fixture;
    FString Error;
    if (!TestTrue(TEXT("The selected-install fixture builds actual collision and Recast navigation"),
        Fixture.Initialize(InstallRoot, Error)))
    {
        if (!Error.IsEmpty()) { AddError(Error); }
        return false;
    }
    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    ARedFactionAIController* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!Level || !Controller) { AddError(TEXT("Recovery fixture actors failed to spawn.")); return false; }
    Level->ImportedLevel.LogicalFileName = TEXT("scavenging_contact_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    const auto SpawnBody = [&](const FVector& Location) -> ARedFactionBrowserCharacter*
    {
        ARedFactionBrowserCharacter* Result = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (Result)
        {
            Result->bPreviewEnemy = true;
            Result->AIPipeline = ERedFactionAIPipeline::Unreal;
            Result->bLifeInitialized = true;
            Result->CurrentLife = Result->MaximumLife = 100;
            Result->PreviewEnemyLevelActor = Level;
            Result->GetCapsuleComponent()->SetCapsuleSize(42, 96);
            Result->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
            Result->SetActorLocation(Location);
            Result->SetActorTickEnabled(false);
            Result->GetCharacterMovement()->SetComponentTickEnabled(false);
            Result->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        }
        return Result;
    };
    ARedFactionBrowserCharacter* Body = SpawnBody(FVector(0, 0, 96));
    ARedFactionBrowserCharacter* OtherBody = SpawnBody(FVector(-500, -500, 96));
    if (!Body || !OtherBody) { AddError(TEXT("Recovery claimants failed to spawn.")); return false; }
    Controller->Possess(Body);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->SetActorTickEnabled(false);
    UCharacterMovementComponent* Movement = Body->GetCharacterMovement();
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    Following->SetComponentTickEnabled(false);
    Movement->MaxWalkSpeed = 450;
    Movement->bOrientRotationToMovement = true;
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(Fixture.World);
    const ANavigationData* NavData = Navigation->GetNavDataForProps(
        Body->GetNavAgentPropertiesRef(), Body->GetNavAgentLocation());
    if (!TestNotNull(TEXT("The claimant uses the actual built navigation data"), NavData)) { return false; }
    const FSharedConstNavQueryFilter Filter = UNavigationQueryFilter::GetQueryFilter(
        *NavData, Controller, Controller->GetDefaultNavigationFilterClass());

    // Locate the generated edge rather than assuming a Recast tile's erosion
    // coordinates. The production projection extent admits a drop 65–79 cm
    // beyond this point; standing 40 cm inward is reached but outside the
    // unchanged 42 cm capsule + 56 cm pickup contact radius.
    FNavLocation EdgeProjection;
    FVector EdgeDropLocation = FVector::ZeroVector;
    bool bFoundEdge = false;
    for (int32 X = 850; X <= 1100; X += 2)
    {
        const FVector Probe(X, 0, 40);
        FNavLocation Projected;
        if (Navigation->ProjectPointToNavigation(Probe, Projected, FVector(80, 80, 180), NavData, Filter))
        {
            const double HorizontalSnap = Probe.X - Projected.Location.X;
            if (HorizontalSnap >= 65.0 && HorizontalSnap <= 79.0 && FMath::Abs(Projected.Location.Y) < 1.0)
            {
                EdgeProjection = Projected;
                EdgeDropLocation = Probe;
                bFoundEdge = true;
                break;
            }
        }
    }
    if (!TestTrue(TEXT("A real nav edge projects a visible drop beyond pickup reach"), bFoundEdge)) { return false; }
    Body->SetActorLocation(EdgeProjection.Location + FVector(-40, 0, 96));
    const FVector ApproachStart = Body->GetActorLocation();
    const auto SpawnDrop = [&](const FVector& Location) -> ARedFactionWeaponPickupActor*
    {
        FRedFactionDroppedWeaponPickup Drop;
        Drop.WeaponName = TEXT("12mm handgun");
        Drop.ItemClassName = TEXT("Handgun");
        Drop.PickupCount = 24;
        Drop.SpawnTransform = FTransform(Location);
        ARedFactionWeaponPickupActor* Result = Level->SpawnDroppedWeaponPickup(Drop);
        if (Result) { Result->PickupSphereComponent->SetCanEverAffectNavigation(false); }
        return Result;
    };
    ARedFactionWeaponPickupActor* EdgeDrop = SpawnDrop(EdgeDropLocation);
    if (!TestNotNull(TEXT("The level factory registers the edge drop"), EdgeDrop)) { return false; }
    float EdgeGain = 0;
    if (!TestTrue(TEXT("The unreachable-contact drop is freshly visible and genuinely useful"),
        Controller->CanObserveScavengingPickup(EdgeDrop) && EdgeDrop->TryEvaluateAltAIRecovery(Body, EdgeGain)) ||
        !TestTrue(TEXT("UE considers the actual projected goal already reached"),
            Following->HasReached(EdgeProjection.Location, EPathFollowingReachMode::OverlapAgent, 0.0f)) ||
        !TestFalse(TEXT("UE reach does not imply physical capsule/sphere pickup contact"),
            EdgeDrop->HasPhysicalAltAICollectionContact(Body))) { return false; }
    AddInfo(FString::Printf(TEXT("Nav-edge contact fixture: drop=%s projected=%s feet=%s radius=%.1f pickup_radius=%.1f"),
        *EdgeDrop->GetActorLocation().ToString(), *EdgeProjection.Location.ToString(), *Body->GetNavAgentLocation().ToString(),
        Body->GetCapsuleComponent()->GetScaledCapsuleRadius(), EdgeDrop->PickupSphereComponent->GetScaledSphereRadius()));
    uint32 ContactProbeLease = 0;
    if (!TestTrue(TEXT("The edge fixture can obtain a real source-bound reservation"),
        EdgeDrop->TryReserveForAltAI(Body, 3, ContactProbeLease))) { return false; }
    TestFalse(TEXT("The actual collection transaction rejects this noncontacting reached goal"),
        EdgeDrop->TryCollectByAltAI(Body, ContactProbeLease, Error));
    EdgeDrop->ReleaseAltAIReservation(Body, ContactProbeLease);
    TestEqual(TEXT("A rejected real contact transaction preserves inventory"), Body->OwnedWeapons.Num(), 0);

    const auto CheckBudgets = [&]()
    {
        TestTrue(TEXT("Contact admission retains the sixteen-observation cap"),
            Controller->ScavengingLastObservationChecks >= 0 && Controller->ScavengingLastObservationChecks <= 16);
        TestTrue(TEXT("Contact admission retains the four-route cap"),
            Controller->ScavengingLastRouteAttempts >= 0 && Controller->ScavengingLastRouteAttempts <= 4);
    };
    TestFalse(TEXT("A lone reached goal without real contact does not create a useless acquisition"),
        Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestFalse(TEXT("Rejected contact owns neither a move nor a pickup claim"),
        Controller->GetCurrentMoveRequestID().IsValid() || Controller->ScavengingPickup.IsValid());

    ARedFactionWeaponPickupActor* ReachableDrop = SpawnDrop(FVector(ApproachStart.X, 700, 40));
    if (!TestNotNull(TEXT("The real level factory also creates a collectible runner-up"), ReachableDrop)) { return false; }
    float ReachableGain = 0;
    FNavLocation ReachableProjection;
    if (!TestTrue(TEXT("The equally useful runner-up is freshly visible and projects to navigation"),
        Controller->CanObserveScavengingPickup(ReachableDrop) &&
        ReachableDrop->TryEvaluateAltAIRecovery(Body, ReachableGain) &&
        Navigation->ProjectPointToNavigation(ReachableDrop->GetActorLocation(), ReachableProjection,
            FVector(80, 80, 180), NavData, Filter))) { return false; }
    TestEqual(TEXT("The rejected zero-cost drop has the same real inventory utility as its alternative"), EdgeGain, ReachableGain);
    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        Fixture.World, Body->GetNavAgentLocation(), ReachableProjection.Location,
        Controller, Controller->GetDefaultNavigationFilterClass());
    if (!TestTrue(TEXT("The runner-up requires a real complete route longer than 500 cm"),
        Path && Path->IsValid() && !Path->IsPartial() && Path->GetPathLength() > 500.0)) { return false; }
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original never enters the new contact-aware discovery path"), Controller->UpdateUnrealWeaponScavenging());
    TestEqual(TEXT("Original performs no pickup observations"), Controller->ScavengingLastObservationChecks, 0);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);

    // The same-backend reset's final StopMovement broadcasts synchronously.
    // While its scope blocks movement, a real observer must not be able to
    // repopulate scavenging after the earlier owned-decision clear.
    const auto ResetPriorResult = Controller->MoveToLocation(
        FVector(ApproachStart.X - 400, -200, 0), 20, true, true, false, false, nullptr, false);
    const FAIRequestID ResetPriorRequest = Controller->GetCurrentMoveRequestID();
    if (!TestTrue(TEXT("The reset fixture starts a real foreign navigation request"),
        ResetPriorResult == EPathFollowingRequestResult::RequestSuccessful && ResetPriorRequest.IsValid())) { return false; }
    bool bResetCallbackRan = false;
    bool bResetCallbackAcquired = true;
    FDelegateHandle ResetCallback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == ResetPriorRequest && Result.Code == EPathFollowingResult::Aborted)
            {
                bResetCallbackRan = true;
                bResetCallbackAcquired = Controller->UpdateUnrealWeaponScavenging();
            }
        });
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Following->OnRequestFinished.Remove(ResetCallback);
    TestTrue(TEXT("A same-Unreal reset executes the actual foreign-request abort observer"), bResetCallbackRan);
    TestFalse(TEXT("A movement reset rejects reentrant scavenging acquisition"), bResetCallbackAcquired);
    TestEqual(TEXT("Reset callbacks perform no pickup observations"), Controller->ScavengingLastObservationChecks, 0);
    TestEqual(TEXT("Reset callbacks perform no pickup route queries"), Controller->ScavengingLastRouteAttempts, 0);
    TestFalse(TEXT("The completed reset leaves no callback-created route or claim"),
        Controller->GetCurrentMoveRequestID().IsValid() || Controller->ScavengingPickup.IsValid());
    TestFalse(TEXT("The reset releases its temporary movement-admission block"), Controller->bUnrealMovementRequestsBlocked);
    float UnclaimedGain = 0;
    TestTrue(TEXT("Reset rejection leaves the useful runner-up unreserved for other claimants"),
        ReachableDrop->TryEvaluateAltAIRecovery(OtherBody, UnclaimedGain));
    if (!TestTrue(TEXT("The collectible runner-up wins instead of the impossible zero-cost goal"),
        Controller->UpdateUnrealWeaponScavenging())) { return false; }
    CheckBudgets();
    if (!TestTrue(TEXT("The admitted real movement request owns the runner-up's source-bound lease"),
        Controller->ScavengingPickup.Get() == ReachableDrop && Controller->ScavengingMoveId.IsValid() &&
        ReachableDrop->IsReservedByAltAI(Body, Controller->ScavengingLeaseGeneration))) { return false; }
    const FAIRequestID ApproachRequest = Controller->ScavengingMoveId;
    float OtherGain = 0;
    TestTrue(TEXT("Skipping unreachable contact leaves the edge drop available to another eligible claimant"),
        EdgeDrop->TryEvaluateAltAIRecovery(OtherBody, OtherGain));

    // No relocation after acquisition: actual path following and physical
    // CharacterMovement must reach the runner-up and invoke the real receipt.
    for (int32 Frame = 0; Frame < 240 && Body->OwnedWeapons.IsEmpty(); ++Frame)
    {
        constexpr float Step = 1.0f / 30.0f;
        Fixture.World->Tick(LEVELTICK_All, Step);
        Controller->UpdateUnrealWeaponScavenging();
        CheckBudgets();
        Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
        Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
        if (Body->OwnedWeapons.IsEmpty() && Controller->ScavengingPickup.IsValid())
        {
            TestTrue(TEXT("Physical approach retains the runner-up request instead of retrying the edge drop"),
                Controller->ScavengingPickup.Get() == ReachableDrop &&
                (Controller->GetCurrentMoveRequestID() == ApproachRequest || Controller->bScavengingArrived));
        }
    }
    Controller->UpdateUnrealWeaponScavenging();
    CheckBudgets();
    TestTrue(TEXT("UE navigation and movement physically approach the selected alternative"),
        FVector::Dist2D(ApproachStart, Body->GetActorLocation()) > 500.0);
    TestEqual(TEXT("Physical runner-up contact grants exactly one actual decoded weapon"), Body->OwnedWeapons.Num(), 1);
    TestFalse(TEXT("The collected runner-up retires from the level's actual drop registry"),
        Level->IsCurrentDroppedWeaponPickup(ReachableDrop));
    TestFalse(TEXT("Collection retires the controller's pickup claim"), Controller->ScavengingPickup.IsValid());
    TestTrue(TEXT("The unreachable edge item remains active and owned by the current level"),
        IsValid(EdgeDrop) && EdgeDrop->IsPickupActive() && Level->IsCurrentDroppedWeaponPickup(EdgeDrop));
    TestEqual(TEXT("The untouched edge item preserves its pickup count"), EdgeDrop->PickupCount, 24);
    TestTrue(TEXT("The untouched edge item preserves its actual location"), EdgeDrop->GetActorLocation().Equals(EdgeDropLocation, 0.01f));
    uint32 OtherLease = 0;
    TestTrue(TEXT("No unreachable-item reservation is leaked after the runner-up collection"),
        EdgeDrop->TryReserveForAltAI(OtherBody, 3, OtherLease));
    EdgeDrop->ReleaseAltAIReservation(OtherBody, OtherLease);

    // Use the still-unarmed body for teardown so a missing lifetime guard
    // cannot be concealed by the first body's now-owned handgun.
    OtherBody->SetActorLocation(ApproachStart + FVector(-200, 0, 0));
    Controller->Possess(OtherBody);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    if (!TestTrue(TEXT("The teardown claimant has a live source and a freshly visible useful edge drop"),
        OtherBody->IsEligibleForAltAIWeaponRecovery() && Controller->CanObserveScavengingPickup(EdgeDrop) &&
        EdgeDrop->TryEvaluateAltAIRecovery(OtherBody, OtherGain))) { return false; }
    const auto EndPriorResult = Controller->MoveToLocation(
        FVector(OtherBody->GetActorLocation().X, -500, 0), 20, true, true, false, false, nullptr, false);
    const FAIRequestID EndPriorRequest = Controller->GetCurrentMoveRequestID();
    if (!TestTrue(TEXT("The retained-controller EndPlay fixture starts a real foreign navigation request"),
        Controller->HasActorBegunPlay() && EndPriorResult == EPathFollowingRequestResult::RequestSuccessful &&
        EndPriorRequest.IsValid())) { return false; }
    bool bEndCallbackRan = false;
    bool bEndCallbackAcquired = true;
    FDelegateHandle EndCallback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == EndPriorRequest && Result.Code == EPathFollowingResult::Aborted)
            {
                bEndCallbackRan = true;
                bEndCallbackAcquired = Controller->UpdateUnrealWeaponScavenging();
            }
        });
    Controller->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Following->OnRequestFinished.Remove(EndCallback);
    TestTrue(TEXT("Controller EndPlay executes the actual foreign-request abort observer"), bEndCallbackRan);
    TestFalse(TEXT("Controller teardown rejects reentrant scavenging acquisition"), bEndCallbackAcquired);
    TestEqual(TEXT("Teardown callbacks perform no pickup observations"), Controller->ScavengingLastObservationChecks, 0);
    TestEqual(TEXT("Teardown callbacks perform no pickup route queries"), Controller->ScavengingLastRouteAttempts, 0);
    TestFalse(TEXT("Controller teardown leaves no callback-created movement or claim"),
        Controller->GetCurrentMoveRequestID().IsValid() || Controller->ScavengingPickup.IsValid());
    TestTrue(TEXT("A retained controller keeps movement admission blocked after EndPlay"),
        Controller->AreUnrealMovementRequestsBlocked() && !Controller->HasActorBegunPlay());
    TestFalse(TEXT("A direct later update cannot restart scavenging on the retained controller shell"),
        Controller->UpdateUnrealWeaponScavenging());
    TestEqual(TEXT("Teardown never manufactures inventory for the eligible claimant"), OtherBody->OwnedWeapons.Num(), 0);
    TestTrue(TEXT("Teardown leaves the uncollected edge item active in the current level"),
        EdgeDrop->IsPickupActive() && Level->IsCurrentDroppedWeaponPickup(EdgeDrop));
    return !HasAnyErrors();
}
#endif
