#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionAIRouteObstacle.h"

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
#include "Kismet/GameplayStatics.h"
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
#include "EngineUtils.h"

namespace
{
    struct FScopedRouteWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedRouteWorld()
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
            Mesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(50, 24, 0.2)));
            Mesh->RegisterComponent();
            ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(Box);
            Box->SetupAttachment(Bounds->GetRootComponent());
            Box->SetBoxExtent(FVector(2800, 1500, 500));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIRouteObstacleRuntimeTest,
    "UnrealRed.AI.Alt.RouteObstacleRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIRouteObstacleRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // The policy: without a position, a character moves sideways instead.
    using EIntent = ERedFactionAltAITacticalIntent;
    const auto Without = [](const EIntent Intent, const int32 Direction)
    {
        FRedFactionAltAICombatDecision Decision;
        Decision.Intent = Intent;
        Decision.LateralDirection = Direction;
        return FRedFactionAltAICombatDecision::WithoutPosition(Decision);
    };
    TestTrue(TEXT("Without cover, go left"), Without(EIntent::TakeCover, -1).Intent == EIntent::FlankLeft);
    TestTrue(TEXT("Without cover, go right"), Without(EIntent::TakeCover, 1).Intent == EIntent::FlankRight);
    TestTrue(TEXT("Without a way back, go sideways"), Without(EIntent::Retreat, 1).Intent == EIntent::FlankRight);
    TestTrue(TEXT("Without room on the left, go right"), Without(EIntent::FlankLeft, -1).Intent == EIntent::FlankRight);
    TestTrue(TEXT("Without room on the right, go left"), Without(EIntent::FlankRight, 1).Intent == EIntent::FlankLeft);
    TestEqual(TEXT("The side matches the intent"), Without(EIntent::FlankLeft, -1).LateralDirection, 1);
    TestTrue(TEXT("Other decisions stay as they are"), Without(EIntent::Hold, 1).Intent == EIntent::Hold);

    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("RouteObstacleRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    FScopedRouteWorld Fixture;
    FString Error;
    if (!TestTrue(TEXT("The fixture builds real collision and navigation"), Fixture.Initialize(InstallRoot, Error)))
    {
        if (!Error.IsEmpty()) { AddError(Error); }
        return false;
    }
    UWorld* World = Fixture.World;
    ANavigationData* NavData = UNavigationSystemV1::GetCurrent(World)->GetDefaultNavDataInstance();
    const auto SpawnBlock = [&](const FVector& Center, const FVector& Size, const bool bNavigation)
    {
        AActor* Actor = World->SpawnActor<AActor>();
        UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Mesh);
        Actor->AddInstanceComponent(Mesh);
        Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Mesh->SetCollisionResponseToAllChannels(ECR_Block);
        Mesh->SetWorldTransform(FTransform(FQuat::Identity, Center, Size / 100));
        Mesh->RegisterComponent();
        Mesh->SetCanEverAffectNavigation(bNavigation);
        return Mesh;
    };
    const auto Settle = [&]()
    {
        for (int32 Tick = 0; Tick < 10; ++Tick) { World->Tick(LEVELTICK_All, 0.05f); }
        NavData->EnsureBuildCompletion();
    };
    // A wall at X=0 with a doorway straight ahead and an open gap to one side.
    // The door is closed, and the navigation mesh does not know about it.
    SpawnBlock(FVector(0, -720, 150), FVector(40, 1160, 300), true);
    SpawnBlock(FVector(0, 420, 150), FVector(40, 560, 300), true);
    UStaticMeshComponent* Door = SpawnBlock(FVector(0, 0, 150), FVector(30, 276, 300), false);
    Settle();

    ARedFactionBrowserCharacter* Body = World->SpawnActor<ARedFactionBrowserCharacter>();
    ARedFactionAIController* Controller = World->SpawnActor<ARedFactionAIController>();
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->SetActorTickEnabled(false);
    UCharacterMovementComponent* Movement = Body->GetCharacterMovement();
    Movement->SetComponentTickEnabled(false);
    Movement->MaxWalkSpeed = 450;
    const FVector Start(-500, 0, 97);
    const FVector Goal(500, 0, 0);
    Body->SetActorLocation(Start);
    Controller->Possess(Body);
    Movement->SetMovementMode(MOVE_Walking);
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    TestNotNull(TEXT("The controller owns the Alt AI path follower"), Cast<URedFactionPathFollowingComponent>(Following));

    TOptional<EPathFollowingResult::Type> Result;
    Following->OnRequestFinished.AddLambda([&](FAIRequestID, const FPathFollowingResult& Finished) { Result = Finished.Code; });
    // Returns how long the move took.
    const auto Move = [&](const float Seconds)
    {
        constexpr float Step = 1.0f / 30.0f;
        Result.Reset();
        if (Controller->MoveToLocation(Goal, 30, true, true, true, false, nullptr, false) != EPathFollowingRequestResult::RequestSuccessful)
        { return -1.0f; }
        float Time = 0;
        for (; Time < Seconds && !Result.IsSet(); Time += Step)
        {
            World->Tick(LEVELTICK_All, Step);
            Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
            Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
        }
        return Time;
    };
    const auto Obstacles = [&]()
    {
        int32 Count = 0;
        for (TActorIterator<ARedFactionAIRouteObstacle> It(World); It; ++It) { Count += It->IsActorBeingDestroyed() ? 0 : 1; }
        return Count;
    };

    // Original AI keeps the engine's behaviour.
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestNull(TEXT("Original AI has no navigation filter"), Controller->GetDefaultNavigationFilterClass().Get());
    const float OriginalTime = Move(9);
    TestTrue(TEXT("Original AI walks into the closed door"), Result.IsSet() && *Result == EPathFollowingResult::Blocked);
    TestTrue(TEXT("Original AI gives up as late as the engine does"), OriginalTime > 4.5f);
    TestEqual(TEXT("Original AI marks nothing"), Obstacles(), 0);

    // Alt AI gives up early, remembers the door and takes the open gap.
    Body->SetActorLocation(Start);
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    const float BlockedTime = Move(9);
    TestTrue(TEXT("The first route also leads into the door"), Result.IsSet() && *Result == EPathFollowingResult::Blocked);
    TestTrue(TEXT("Alt AI gives up much earlier"), BlockedTime > 0 && BlockedTime < 3.5f && BlockedTime < OriginalTime - 1.5f);
    TestEqual(TEXT("The door is marked once"), Obstacles(), 1);
    ARedFactionAIRouteObstacle* Marked = ARedFactionAIRouteObstacle::Report(*Body, Goal);
    TestTrue(TEXT("The mark belongs to the door"), Marked && Marked->GetBlocker() == Door);
    TestEqual(TEXT("A second report of the same door is the same mark"), Obstacles(), 1);
    Settle();
    Move(12);
    TestTrue(TEXT("The next route goes around the door"), Result.IsSet() && *Result == EPathFollowingResult::Success);
    TestTrue(TEXT("The character reached the other side"), Body->GetActorLocation().X > 400);

    // The mark changes nothing for the other backends.
    Body->SetActorLocation(Start);
    const auto PathLength = [&]()
    {
        const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Body->GetNavAgentLocation(),
            Goal, Controller, Controller->GetDefaultNavigationFilterClass());
        return Path && Path->IsValid() && !Path->IsPartial() ? Path->GetPathLength() : -1.0;
    };
    TestTrue(TEXT("Alt AI plans the detour from the start"), PathLength() > 1200);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    const double OriginalLength = PathLength();
    TestTrue(TEXT("Original AI still plans straight ahead"), OriginalLength > 900 && OriginalLength < 1100);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);

    // Another character is not an obstacle; it moves by itself.
    ARedFactionBrowserCharacter* Other = World->SpawnActor<ARedFactionBrowserCharacter>();
    Other->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Other->SetActorTickEnabled(false);
    Other->SetActorLocation(Start + FVector(100, 0, 0));
    TestNull(TEXT("A character in the way is not marked"), ARedFactionAIRouteObstacle::Report(*Body, Goal));
    TestNull(TEXT("Open floor is not marked"), ARedFactionAIRouteObstacle::Report(*Body, Start + FVector(0, 300, 0)));
    Other->Destroy();

    // Once somebody opens the door, the short way is open again.
    Door->SetWorldLocation(FVector(0, 0, 500));
    if (IsValid(Marked)) { Marked->Tick(0.25f); }
    Settle();
    TestEqual(TEXT("An opened door loses its mark"), Obstacles(), 0);
    const double OpenLength = PathLength();
    TestTrue(TEXT("The straight route is back"), OpenLength > 900 && OpenLength < 1100);
    Move(8);
    TestTrue(TEXT("The character walks through the open door"), Result.IsSet() && *Result == EPathFollowingResult::Success);
    return !HasAnyErrors();
}
#endif
