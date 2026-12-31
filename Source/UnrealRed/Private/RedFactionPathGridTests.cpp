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
#include "Perception/AISense_Sight.h"
#include "AutonTags.h"
#include "AutonWorldSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "RedFactionAdvancedCombatAI.h"
#include "RedFactionAutonomy.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionPathGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionPathGridReachTest,
    "UnrealRed.AI.PathGrid.Reach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPathGridReachTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Two ways from A to D: short over B, longer over C. E is a one-way drop.
    FRedFactionPathGrid Grid;
    const int32 A = Grid.AddNode(FVector(0, 0, 0)), B = Grid.AddNode(FVector(300, 0, 0));
    const int32 C = Grid.AddNode(FVector(0, 600, 0)), D = Grid.AddNode(FVector(600, 0, 0));
    const int32 E = Grid.AddNode(FVector(600, 0, -500));
    const auto Join = [&Grid](const int32 From, const int32 To, const float Length)
    {
        Grid.AddLink(From, To, Length);
        Grid.AddLink(To, From, Length);
    };
    Join(A, B, 300);
    Join(B, D, 300);
    Join(A, C, 600);
    Join(C, D, 850);
    Grid.AddLink(D, E, 100, true);

    FRedFactionPathGrid::FReach Reach;
    Grid.FindReach(A, 10000, Reach);
    TestEqual(TEXT("The short way is taken"), Grid.GetRoute(Reach, D), TArray<int32>{A, B, D});
    TestEqual(TEXT("A drop is part of a route"), Grid.GetRoute(Reach, E), TArray<int32>{A, B, D, E});
    TestEqual(TEXT("The nearest places come first"), Reach.Order, TArray<int32>{A, B, C, D, E});
    Grid.FindReach(A, 10000, Reach, [B](const int32 Node) { return Node == B ? 10.0f : 1.0f; });
    TestEqual(TEXT("An expensive place is walked round"), Grid.GetRoute(Reach, D), TArray<int32>{A, C, D});
    TestEqual(TEXT("The real length is kept apart from the cost"), Reach.Length[D], 1450.0f);
    Grid.FindReach(A, 400, Reach);
    TestTrue(TEXT("The search ends at its limit"), Reach.Order.Num() == 2 && Grid.GetRoute(Reach, D).IsEmpty());
    Grid.FindReach(E, 10000, Reach);
    TestEqual(TEXT("A drop does not lead back up"), Reach.Order.Num(), 1);
    Grid.FindReach(INDEX_NONE, 10000, Reach);
    TestTrue(TEXT("Nowhere leads nowhere"), Reach.Order.IsEmpty());
    TArray<int32> Near;
    Grid.FindNear(FVector(590, 0, 0), 320, Near);
    TestTrue(TEXT("Near places are on the same floor, nearest first"), Near == TArray<int32>{D, B});

    FRedFactionAltAIPatrolCandidate Fresh, Stale;
    Fresh.StableIdentifier = 1;
    Fresh.PathLengthCentimeters = 1000;
    Stale = Fresh;
    Stale.StableIdentifier = 2;
    Stale.SecondsSinceVisit = 2.0f;
    TestEqual(TEXT("A place not seen lately is preferred"),
        FRedFactionAltAIPatrolSelection::Select({Stale, Fresh}, 1000, 3000).StableIdentifier, 1);
    Fresh.NearestPeerDistanceCentimeters = 0.0f;
    Fresh.SecondsSinceVisit = Stale.SecondsSinceVisit;
    TestEqual(TEXT("A squad mate's place is left to them"),
        FRedFactionAltAIPatrolSelection::Select({Fresh, Stale}, 1000, 3000).StableIdentifier, 2);
    TestEqual(TEXT("Nothing beyond the longest walk is chosen"),
        FRedFactionAltAIPatrolSelection::Select({Fresh, Stale}, 500, 900).StableIdentifier, INDEX_NONE);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionPathGridRuntimeTest,
    "UnrealRed.AI.PathGrid.Runtime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPathGridRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("PathGrid.Runtime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedGridWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedGridWorld()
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
        AddError(Error.IsEmpty() ? TEXT("The path grid world initialization failed.") : Error);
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
    if (!TestTrue(TEXT("The path grid stands on actual collision geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
    FloorMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    FloorMesh->SetCollisionResponseToAllChannels(ECR_Block);
    FloorMesh->SetMobility(EComponentMobility::Static);
    FloorMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(40, 40, 0.2)));
    FloorMesh->RegisterComponent();
    const auto AddWall = [&](const FVector& Location, const FVector& Scale)
    {
        AActor* Wall = World->SpawnActor<AActor>();
        auto* Mesh = NewObject<UStaticMeshComponent>(Wall);
        Wall->SetRootComponent(Mesh);
        Wall->AddInstanceComponent(Mesh);
        Mesh->SetStaticMesh(FloorMesh->GetStaticMesh());
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Mesh->SetCollisionResponseToAllChannels(ECR_Block);
        Mesh->SetMobility(EComponentMobility::Static);
        Mesh->SetWorldTransform(FTransform(FQuat::Identity, Location, Scale));
        Mesh->RegisterComponent();
    };
    // A long wall with open ground at both ends, between the two sides.
    AddWall(FVector(0, 0, 150), FVector(16, 0.4, 3));
    // A screen that leaves only its left end open to the target's view.
    AddWall(FVector(-900, 500, 150), FVector(0.4, 10, 3));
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
    if (!TestNotNull(TEXT("The path grid owns a real navigation system"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("The path grid uses shipped dynamic navigation"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Paths = URedFactionPathGridSubsystem::Find(World);
    if (!TestNotNull(TEXT("A game world owns a path grid"), Paths)) { return false; }
    const auto Tick = [&](const int32 Frames)
    {
        for (int32 Frame = 0; Frame < Frames; ++Frame)
        {
            World->Tick(LEVELTICK_All, 1.0f / 30.0f);
            Paths->Tick(1.0f / 30.0f);
        }
    };
    Tick(30);
    TestFalse(TEXT("No grid is built before the Unreal AI asks"), Paths->IsBuilding() || Paths->Grid.IsValid());
    TestFalse(TEXT("Asking the first time only starts the work"), Paths->Request().IsValid());
    for (int32 Frame = 0; Frame < 300 && !Paths->Grid; ++Frame) { Tick(1); }
    const TSharedPtr<const FRedFactionPathGrid> Grid = Paths->Request();
    if (!TestTrue(TEXT("The grid is built from the real navigation mesh"), Grid && Grid->Nodes.Num() > 80)) { return false; }
    AddInfo(FString::Printf(TEXT("%d places, %.2f ms"), Grid->Nodes.Num(), Paths->GetLastBuildSeconds() * 1000.0));
    TestTrue(TEXT("Building is cheap"), Paths->GetLastBuildSeconds() < 0.1);
    int32 InWall = 0;
    for (const FRedFactionPathGridNode& Node : Grid->Nodes)
        InWall += FMath::Abs(Node.Location.X) < 800 && FMath::Abs(Node.Location.Y) < 20;
    TestEqual(TEXT("No place is inside the wall"), InWall, 0);

    const FVector South(0, -400, 0), North(0, 400, 0);
    const int32 Start = Paths->FindStart(*Grid, South), Goal = Paths->FindStart(*Grid, North);
    FRedFactionPathGrid::FReach Reach;
    Grid->FindReach(Start, 10000, Reach);
    const TArray<int32> Route = Grid->GetRoute(Reach, Goal);
    TestTrue(TEXT("The other side of the wall is reached"), Route.Num() > 3);
    TestTrue(TEXT("The route goes round the wall"), Goal != INDEX_NONE && Reach.Length[Goal] > 1500.0f);
    for (int32 Index = 1; Index < Route.Num(); ++Index)
    {
        FHitResult Hit;
        const FVector Up(0, 0, 60);
        TestFalse(TEXT("No step of the route leads through a wall"), World->LineTraceSingleByChannel(Hit,
            Grid->Nodes[Route[Index - 1]].Location + Up, Grid->Nodes[Route[Index]].Location + Up, ECC_Visibility));
    }

    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Target || !Player) { AddError(TEXT("The target failed to spawn.")); return false; }
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(0, 900, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(-1500, -1500, 96), FRotator::ZeroRotator, Spawn);
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    if (!Body || !Controller) { AddError(TEXT("The character failed to spawn.")); return false; }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100;
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Body->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
    Body->bCharacterVisualLoaded = true;
    if (!Body->HasActorBegunPlay()) { Body->DispatchBeginPlay(); }
    Controller->Possess(Body);
    if (!Controller->HasActorBegunPlay()) { Controller->DispatchBeginPlay(); }
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    Controller->GetPathFollowingComponent()->SetComponentTickEnabled(false);
    Controller->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);

    // Someone free to roam sees the whole level before coming back.
    FVector Goals[4];
    for (int32 Index = 0; Index < 4; ++Index)
    {
        if (!TestTrue(TEXT("There is always somewhere to go"), Controller->ChooseUnrealPatrolPoint(FVector::ZeroVector, 0.0f, Goals[Index]))) break;
        TestTrue(TEXT("The walk is worth it"), Controller->GetUnrealPatrolLength() >= 350.0f);
        for (int32 Other = 0; Other < Index; ++Other)
            TestTrue(TEXT("Goals do not repeat"), FVector::Dist(Goals[Index], Goals[Other]) > 300.0);
        Body->SetActorLocation(Goals[Index] + FVector(0, 0, 96));
    }
    // A guard stays around its post.
    const FVector Post(-1500, -1500, 0);
    for (int32 Index = 0; Index < 5; ++Index)
    {
        Body->SetActorLocation(Post + FVector(0, 0, 96));
        FVector Place;
        if (Controller->ChooseUnrealPatrolPoint(Post, 900.0f, Place))
            TestTrue(TEXT("A guard stays around its post"), FVector::Dist(Place, Post) <= 900.0);
        else
            AddError(TEXT("A guard finds a place around its post."));
    }

    // Beside the wall and in view of the target: go round it, not across.
    const FVector Threat = Target->GetActorLocation() + FVector(0, 0, 60);
    FRedFactionAltAICombatDecision Decision;
    Decision.Intent = ERedFactionAltAITacticalIntent::FlankRight;
    Decision.PreferredRangeCentimeters = 1000.0f;
    int32 Flanks = 0;
    for (const FVector& From : {FVector(-1300, 200, 96), FVector(-1300, 900, 96), FVector(1000, -100, 96), FVector(-1000, -200, 96)})
    {
        Body->SetActorLocation(From);
        Controller->NextFlankTime = 0.0;
        if (!Controller->StartUnrealFlank(Threat, Target, Decision)) continue;
        ++Flanks;
        const FVector End = Controller->Flank.Points.Last();
        const FVector2D Before = FVector2D(From - Threat).GetSafeNormal(), After = FVector2D(End - Threat).GetSafeNormal();
        TestTrue(TEXT("A flank ends well to the side"), FVector2D::DotProduct(Before, After) <= 0.78);
        FHitResult Hit;
        TestFalse(TEXT("A flank ends in view of the target"), World->LineTraceSingleByChannel(
            Hit, End + FVector(0, 0, 116), Threat, ECC_Visibility, FCollisionQueryParams(NAME_None, false, Target)));
        TestTrue(TEXT("The route belongs to the flank"), Controller->Flank.MoveId.IsValid() &&
            Controller->GetCurrentMoveRequestID() == Controller->Flank.MoveId);
        Controller->ClearUnrealFlank();
        TestFalse(TEXT("A flank can be given up at any time"), Controller->Flank.bActive || Controller->GetCurrentMoveRequestID().IsValid());
    }
    TestTrue(TEXT("There is a hidden way round from somewhere"), Flanks > 0);

    // Shooting from open ground, the character steps aside but not into a wall.
    Body->SetActorLocation(FVector(0, 1700, 96));
    Controller->SidestepUntil = 0.0;
    FVector Side;
    TestTrue(TEXT("There is room to step aside"), Controller->GetUnrealSidestep(Threat, Target, Side) &&
        FMath::Abs(FVector::DotProduct(Side, (Threat - Body->GetActorLocation()).GetSafeNormal2D())) < 0.01);

    // What the character remembers decides where it walks once things are quiet.
    auto* Autonomy = URedFactionAutonomySubsystem::Find(World);
    if (!TestNotNull(TEXT("Characters have a memory"), Autonomy)) return false;
    FAutonWorld& Simulation = World->GetSubsystem<UAutonWorldSubsystem>()->GetSimulation();
    const FVector Corner(-1500, -1500, 0), Noise(1500, 1500, 0);
    FVector Walk;
    Body->SetActorLocation(Corner + FVector(0, 0, 96));
    Autonomy->ForgetThreat(*Controller, *Target);
    Controller->RecordThreatStimulus(Target, Noise, false, 0.0f, 0.0f);
    Simulation.Advance(1.0);
    TestTrue(TEXT("It goes to see what the noise was"),
        Controller->ChooseUnrealPatrolPoint(FVector::ZeroVector, 0.0f, Walk) && FVector::Dist(Walk, Noise) <= 600.0);
    const FVector Looked = Walk;
    Body->SetActorLocation(Looked + FVector(0, 0, 96));
    TestTrue(TEXT("It moves on"), Controller->ChooseUnrealPatrolPoint(FVector::ZeroVector, 0.0f, Walk));
    Simulation.Advance(1.0);
    Body->SetActorLocation(Corner + FVector(0, 0, 96));
    const int32 Mind = Simulation.FindAgent(Autonomy->FindMind(*Controller));
    if (!TestTrue(TEXT("It has a mind"), Mind != INDEX_NONE)) return false;
    const auto RemembersNoise = [&]
    {
        return Simulation.Data.Minds[Mind].Knowledge.Beliefs.ContainsByPredicate(
            [](const FAutonBelief& Belief) { return Belief.Predicate == AutonTags::Belief_Disturbance; });
    };
    TestFalse(TEXT("One look is enough"), RemembersNoise());

    // A guard hears it too, but does not leave its post for it.
    Controller->RecordThreatStimulus(Target, Noise, false, 0.0f, 0.0f);
    Simulation.Advance(1.0);
    TestTrue(TEXT("A guard with a noise far away stays around its post"),
        Controller->ChooseUnrealPatrolPoint(Post, 900.0f, Walk) && FVector::Dist(Walk, Post) <= 900.0);
    Controller->RecordThreatStimulus(Target, Noise, false, 0.0f, 0.0f);
    Autonomy->ForgetThreat(*Controller, *Target);
    TestFalse(TEXT("A dead enemy is not looked for"), RemembersNoise());

    // Being hurt somewhere makes that place less attractive.
    Controller->RecordThreatStimulus(Target, Noise, false, 25.0f, 0.0f);
    TestTrue(TEXT("It remembers where it was hurt"),
        Simulation.Data.Minds[Mind].Memory.DangerAt(Corner, Simulation.Data.Now) > 0.1f);
    Autonomy->ForgetThreat(*Controller, *Target);
    TArray<FRedFactionAltAIPatrolCandidate> Places;
    int32 Hurt = INDEX_NONE, Calm = INDEX_NONE;
    for (int32 Node = 0; Node < Grid->Nodes.Num(); ++Node)
    {
        const FVector Place = Grid->Nodes[Node].Location;
        if (Hurt == INDEX_NONE && FVector::Dist(Place, Corner) < 300.0) Hurt = Node;
        if (Calm == INDEX_NONE && FVector::Dist(Place, Noise) < 600.0) Calm = Node;
    }
    if (TestTrue(TEXT("Both places are on the grid"), Hurt != INDEX_NONE && Calm != INDEX_NONE))
    {
        Places.AddDefaulted_GetRef().StableIdentifier = Hurt;
        Places.AddDefaulted_GetRef().StableIdentifier = Calm;
        TestEqual(TEXT("Nothing to look at"), Autonomy->Choose(*Controller, *Grid, Corner, Places), INDEX_NONE);
        TestTrue(TEXT("It would rather go elsewhere"), Places[0].Bias > Places[1].Bias);
    }

    // Switched off, walks come from the path grid alone.
    IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("RF.AutonomousAI"));
    Enabled->Set(0, ECVF_SetByCode);
    TestNull(TEXT("RF.AutonomousAI 0 switches it off"), URedFactionAutonomySubsystem::Find(World));
    TestTrue(TEXT("Walks go on without it"), Controller->ChooseUnrealPatrolPoint(FVector::ZeroVector, 0.0f, Walk));
    Enabled->Set(1, ECVF_SetByCode);

    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    const int32 Minds = Autonomy->NumMinds();
    Controller->RecordThreatStimulus(Target, Noise, false, 0.0f, 0.0f);
    TestFalse(TEXT("Original AI does not use the memory"), RemembersNoise());
    TestEqual(TEXT("Original AI gets no mind"), Autonomy->NumMinds(), Minds);
    FVector Unused;
    TestFalse(TEXT("Original does not use the grid to walk"), Controller->ChooseUnrealPatrolPoint(FVector::ZeroVector, 0.0f, Unused));
    Controller->NextFlankTime = 0.0;
    TestFalse(TEXT("Original does not flank"), Controller->StartUnrealFlank(Threat, Target, Decision));
    TestFalse(TEXT("Original does not step aside this way"), Controller->GetUnrealSidestep(Threat, Target, Side));
    return !HasAnyErrors();
}
#endif
