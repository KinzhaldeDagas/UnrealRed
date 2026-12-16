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
#include "NavMesh/NavMeshBoundsVolume.h"
#include "RedFactionInstallSubsystem.h"

namespace
{
    struct FScopedScavengingFairnessWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedScavengingFairnessWorld()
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

        bool Initialize(const FString& InstallRoot, FString& OutError)
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            URedFactionInstallSubsystem* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, OutError)) { return false; }
            World->CreateAISystem();
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            World->GetWorldSettings()->NotifyBeginPlay();
            return true;
        }

        bool AddFloor(const FVector& Center, const FVector& Size)
        {
            AActor* Floor = World->SpawnActor<AActor>();
            UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Floor);
            Floor->SetRootComponent(Mesh);
            Floor->AddInstanceComponent(Mesh);
            Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
            if (!Mesh->GetStaticMesh()) { return false; }
            Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Mesh->SetCollisionResponseToAllChannels(ECR_Block);
            Mesh->SetMobility(EComponentMobility::Static);
            Mesh->SetWorldTransform(FTransform(FQuat::Identity, Center, Size / 100.0f));
            Mesh->RegisterComponent();
            return true;
        }

        UNavigationSystemV1* BuildNavigation()
        {
            // The two real collision floors have a 400 cm gap. The right floor
            // remains visible and projects to nav, but has no complete route.
            if (!AddFloor(FVector(-200, 0, -10), FVector(1000, 2000, 20)) ||
                !AddFloor(FVector(1000, 0, -10), FVector(600, 1200, 20))) { return nullptr; }
            ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(Box);
            Box->SetupAttachment(Bounds->GetRootComponent());
            Box->SetBoxExtent(FVector(1800, 1400, 500));
            Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Box->SetCanEverAffectNavigation(false);
            Box->RegisterComponent();
            FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
            UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
            if (!Navigation) { return nullptr; }
            Navigation->OnNavigationBoundsUpdated(Bounds);
            ANavigationData* Data = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
            if (!Data || !Data->SupportsRuntimeGeneration()) { return nullptr; }
            Navigation->ReleaseInitialBuildingLock();
            Navigation->Build();
            Data->EnsureBuildCompletion();
            return Navigation;
        }

        UBoxComponent* AddOccluder()
        {
            AActor* Actor = World->SpawnActor<AActor>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
            Actor->SetRootComponent(Box);
            Actor->AddInstanceComponent(Box);
            Box->SetBoxExtent(FVector(20, 220, 150));
            Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->SetCanEverAffectNavigation(false);
            Box->RegisterComponent();
            Actor->SetActorLocation(FVector(-100, 0, 110));
            return Box;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIWeaponScavengingFairnessRuntimeTest,
    "UnrealRed.AI.Alt.WeaponScavengingFairnessRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIWeaponScavengingFairnessRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("WeaponScavengingFairnessRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    FScopedScavengingFairnessWorld Fixture;
    FString Error;
    if (!TestTrue(TEXT("The actual selected-source world initializes"), Fixture.Initialize(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    UNavigationSystemV1* Navigation = Fixture.BuildNavigation();
    if (!TestNotNull(TEXT("The disconnected collision floors build actual runtime Recast navigation"), Navigation)) { return false; }
    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    ARedFactionBrowserCharacter* Body = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    ARedFactionAIController* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!Level || !Body || !Controller) { AddError(TEXT("Scavenging runtime actors failed to spawn.")); return false; }
    Level->ImportedLevel.LogicalFileName = TEXT("scavenging_fairness_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100;
    Body->PreviewEnemyLevelActor = Level;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->SetActorLocation(FVector(-400, 0, 96));
    Controller->Possess(Body);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    UCharacterMovementComponent* Movement = Body->GetCharacterMovement();
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Movement->SetComponentTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    Movement->SetMovementMode(MOVE_Walking);
    Movement->MaxWalkSpeed = 450;
    if (!TestTrue(TEXT("Real initialized synthetic actors have a ready source and recovery authority"),
        Body->HasActorBegunPlay() && Controller->HasActorBegunPlay() &&
        Level->IsImportedLevelReadyForNetworkGameplay() && Body->IsEligibleForAltAIWeaponRecovery())) { return false; }

    const auto SpawnDrop = [&](const FVector& Location) -> ARedFactionWeaponPickupActor*
    {
        FRedFactionDroppedWeaponPickup Drop;
        Drop.WeaponName = TEXT("12mm handgun");
        Drop.ItemClassName = TEXT("Handgun");
        Drop.PickupCount = 24;
        Drop.SpawnTransform = FTransform(Location);
        ARedFactionWeaponPickupActor* Pickup = Level->SpawnDroppedWeaponPickup(Drop);
        if (Pickup) { Pickup->PickupSphereComponent->SetCanEverAffectNavigation(false); }
        return Pickup;
    };
    const auto CheckBudgets = [&]()
    {
        TestTrue(TEXT("Every runtime update remains within sixteen eye observations"),
            Controller->ScavengingLastObservationChecks >= 0 && Controller->ScavengingLastObservationChecks <= 16);
        TestTrue(TEXT("Every runtime update remains within four route attempts"),
            Controller->ScavengingLastRouteAttempts >= 0 && Controller->ScavengingLastRouteAttempts <= 4);
    };
    const auto CollectByActualMovement = [&](ARedFactionWeaponPickupActor* Pickup)
    {
        const FVector Start = Body->GetActorLocation();
        const FAIRequestID Request = Controller->ScavengingMoveId;
        if (!TestTrue(TEXT("Physical collection begins with an admitted real movement request"), Request.IsValid())) { return; }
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
                TestTrue(TEXT("A fair selection retains its single real movement request"),
                    Controller->GetCurrentMoveRequestID() == Request || Controller->bScavengingArrived);
            }
        }
        Controller->UpdateUnrealWeaponScavenging();
        CheckBudgets();
        TestTrue(TEXT("Path following and CharacterMovement physically approach the selected pickup"),
            FVector::Dist2D(Start, Body->GetActorLocation()) > 500.0f);
        TestEqual(TEXT("Physical contact grants exactly one actual decoded weapon"), Body->OwnedWeapons.Num(), 1);
        TestFalse(TEXT("A collected fair-selection drop retires from the owning level"),
            Level->IsCurrentDroppedWeaponPickup(Pickup));
    };

    TArray<ARedFactionWeaponPickupActor*> Drops;
    for (int32 Index = 0; Index < 5; ++Index)
    {
        ARedFactionWeaponPickupActor* Pickup = SpawnDrop(FVector(900, 0, 40));
        if (!Pickup) { AddError(TEXT("The five route candidates failed to spawn.")); return false; }
        Drops.Add(Pickup);
    }
    Drops.Sort([](const auto& A, const auto& B) { return A.GetUniqueID() < B.GetUniqueID(); });
    for (int32 Index = 0; Index < 4; ++Index)
    {
        Drops[Index]->SetActorLocation(FVector(900, -300 + Index * 200, 40));
        TestTrue(TEXT("Each preferred unreachable candidate is genuinely observed"), Controller->CanObserveScavengingPickup(Drops[Index]));
        FNavLocation Projected;
        if (!TestTrue(TEXT("Each unreachable pickup projects onto the disconnected real nav island"),
            Navigation->ProjectPointToNavigation(Drops[Index]->GetActorLocation(), Projected, FVector(80, 80, 180)))) { return false; }
        UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
            Fixture.World, Body->GetNavAgentLocation(), Projected.Location, Controller, Controller->GetDefaultNavigationFilterClass());
        TestTrue(TEXT("The first four fail complete-route admission despite valid projection"),
            !Path || !Path->IsValid() || Path->IsPartial());
    }
    ARedFactionWeaponPickupActor* ReachableFifth = Drops[4];
    ReachableFifth->SetActorLocation(FVector(100, 500, 40));
    float Gain = 0.0f;
    TestTrue(TEXT("The fifth candidate is visible and provides real inventory benefit"),
        Controller->CanObserveScavengingPickup(ReachableFifth) && ReachableFifth->TryEvaluateAltAIRecovery(Body, Gain));
    TestFalse(TEXT("The first four unreachable routes consume only this scan's budget"), Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestEqual(TEXT("The first scan performs four failed complete-route attempts"), Controller->ScavengingLastRouteAttempts, 4);
    TestEqual(TEXT("The first scan advances through exactly its four observed candidates"), Controller->ScavengingLastObservationChecks, 4);
    const uint32 RemovedCursor = Drops[3]->GetUniqueID();
    TestEqual(TEXT("The cursor identifies the last processed candidate"), Controller->ScavengingScanCursor, RemovedCursor);
    Drops[3]->Destroy();
    ARedFactionWeaponPickupActor* NewDrop = SpawnDrop(FVector(1000, 350, 40));
    if (!NewDrop) { AddError(TEXT("The replacement population candidate failed to spawn.")); return false; }
    Drops.Add(NewDrop);
    // UE clamps an individual game-world tick to MaxUndilatedFrameTime;
    // advance real game time in small steps across the 0.75-second scan interval.
    for (int32 Step = 0; Step < 8; ++Step) { Fixture.World->Tick(LEVELTICK_All, 0.1f); }
    TestTrue(TEXT("The next observation interval has actually elapsed in game time"),
        Fixture.World->GetTimeSeconds() >= Controller->NextScavengingObservationTime);
    TestTrue(TEXT("The next scan reaches the fifth choice even after removing its cursor actor and adding a drop"),
        Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestTrue(TEXT("The reachable fifth wins among complete routes without increasing the budget"),
        Controller->ScavengingPickup.Get() == ReachableFifth);
    CollectByActualMovement(ReachableFifth);

    // Start another empty synthetic loadout so the seventeenth candidate must
    // earn its receipt through the same production benefit/contact transaction.
    Controller->ClearUnrealWeaponScavenging();
    for (ARedFactionWeaponPickupActor* Pickup : Drops)
    {
        if (IsValid(Pickup)) { Pickup->Destroy(); }
    }
    Drops.Reset();
    Body->OwnedWeapons.Reset();
    Body->WeaponAmmoPoolsByKey.Reset();
    Body->EquippedWeaponIndex = INDEX_NONE;
    Movement->StopMovementImmediately();
    Body->SetActorLocation(FVector(-400, 0, 96));
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->ScavengingScanCursor = 0;
    Controller->NextScavengingObservationTime = 0;
    UBoxComponent* Occluder = Fixture.AddOccluder();
    if (!TestNotNull(TEXT("The observation limit fixture creates a real opaque wall"), Occluder)) { return false; }
    for (int32 Index = 0; Index < 17; ++Index)
    {
        ARedFactionWeaponPickupActor* Pickup = SpawnDrop(FVector(150, 0, 40));
        if (!Pickup) { AddError(TEXT("The seventeen observation candidates failed to spawn.")); return false; }
        Drops.Add(Pickup);
    }
    Drops.Sort([](const auto& A, const auto& B) { return A.GetUniqueID() < B.GetUniqueID(); });
    for (int32 Index = 0; Index < 16; ++Index)
    {
        Drops[Index]->SetActorLocation(FVector(150, -150 + Index * 20, 40));
        TestFalse(TEXT("Each of the first sixteen candidates is actually occluded"), Controller->CanObserveScavengingPickup(Drops[Index]));
    }
    ARedFactionWeaponPickupActor* ReachableSeventeenth = Drops[16];
    ReachableSeventeenth->SetActorLocation(FVector(150, 700, 40));
    TestTrue(TEXT("The seventeenth pickup is genuinely visible beyond the wall edge"), Controller->CanObserveScavengingPickup(ReachableSeventeenth));
    TestFalse(TEXT("The first sixteen occluded drops defer this scan without inspecting a route"), Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestEqual(TEXT("The observation budget is exactly sixteen"), Controller->ScavengingLastObservationChecks, 16);
    TestEqual(TEXT("Occluded candidates never consume path queries"), Controller->ScavengingLastRouteAttempts, 0);
    // UE clamps an individual game-world tick to MaxUndilatedFrameTime;
    // advance real game time in small steps across the 0.75-second scan interval.
    for (int32 Step = 0; Step < 8; ++Step) { Fixture.World->Tick(LEVELTICK_All, 0.1f); }
    TestTrue(TEXT("The next observation interval has actually elapsed in game time"),
        Fixture.World->GetTimeSeconds() >= Controller->NextScavengingObservationTime);
    TestTrue(TEXT("The next bounded scan admits the visible seventeenth pickup"), Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestTrue(TEXT("A visible candidate beyond the old fixed window becomes the owned goal"),
        Controller->ScavengingPickup.Get() == ReachableSeventeenth);
    CollectByActualMovement(ReachableSeventeenth);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Fair scheduling never activates Original recovery"), Controller->UpdateUnrealWeaponScavenging());
    CheckBudgets();
    TestEqual(TEXT("Original performs no scavenging observations"), Controller->ScavengingLastObservationChecks, 0);
    return !HasAnyErrors();
}
#endif
