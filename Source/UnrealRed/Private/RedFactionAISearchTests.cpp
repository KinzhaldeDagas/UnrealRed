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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAISearchRuntimeTest,
    "UnrealRed.AI.Alt.SearchRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAISearchRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("SearchRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedSearchWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedSearchWorld()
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
        AddError(Error.IsEmpty() ? TEXT("The search world initialization failed.") : Error);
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
    if (!TestTrue(TEXT("The search runs on actual collision geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
    FloorMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    FloorMesh->SetCollisionResponseToAllChannels(ECR_Block);
    FloorMesh->SetMobility(EComponentMobility::Static);
    FloorMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(48, 48, 0.2)));
    FloorMesh->RegisterComponent();
    // A long wall beyond the last known position hides the area behind it.
    AActor* Wall = World->SpawnActor<AActor>();
    auto* WallMesh = NewObject<UStaticMeshComponent>(Wall);
    Wall->SetRootComponent(WallMesh);
    Wall->AddInstanceComponent(WallMesh);
    WallMesh->SetStaticMesh(FloorMesh->GetStaticMesh());
    WallMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    WallMesh->SetCollisionResponseToAllChannels(ECR_Block);
    WallMesh->SetMobility(EComponentMobility::Static);
    WallMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(900, 300, 150), FVector(0.4, 9, 3)));
    WallMesh->RegisterComponent();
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
    if (!TestNotNull(TEXT("The search owns a real navigation system"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("The search uses shipped dynamic navigation"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Target || !Player) { AddError(TEXT("The search target failed to spawn.")); return false; }
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(2000, 1500, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    struct FSearcher
    {
        ARedFactionBrowserCharacter* Body = nullptr;
        ARedFactionAIController* Controller = nullptr;
    };
    const auto SpawnSearcher = [&](const FVector& Location) -> FSearcher
    {
        FSearcher Result;
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Result.Body = World->SpawnActor<ARedFactionBrowserCharacter>(Location, FRotator::ZeroRotator, Spawn);
        Result.Controller = World->SpawnActor<ARedFactionAIController>();
        if (!Result.Body || !Result.Controller) { return FSearcher(); }
        auto* Body = Result.Body;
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
        Result.Controller->Possess(Body);
        if (!Result.Controller->HasActorBegunPlay()) { Result.Controller->DispatchBeginPlay(); }
        Body->SetActorTickEnabled(false);
        Result.Controller->SetActorTickEnabled(false);
        Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
        Result.Controller->GetPathFollowingComponent()->SetComponentTickEnabled(false);
        Result.Controller->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
        return Result;
    };
    const auto Hear = [&](const FSearcher& Searcher, const FVector& Location)
    {
        Searcher.Controller->AIPerceptionComponent->RegisterStimulus(Target, FAIStimulus(
            *GetDefault<UAISense_Hearing>(), 1.0f, Location, Searcher.Body->GetActorLocation()));
        Searcher.Controller->AIPerceptionComponent->ProcessStimuli();
    };
    // Drive the real character decision, path following and walking.
    const auto Step = [&](const TArray<FSearcher>& Searchers)
    {
        constexpr float Delta = 1.0f / 30.0f;
        World->Tick(LEVELTICK_All, Delta);
        for (const FSearcher& Searcher : Searchers)
        {
            Searcher.Body->UpdatePreviewEnemyMovement(Delta);
            UPathFollowingComponent* Following = Searcher.Controller->GetPathFollowingComponent();
            Following->TickComponent(Delta, LEVELTICK_All, &Following->PrimaryComponentTick);
            UCharacterMovementComponent* Movement = Searcher.Body->GetCharacterMovement();
            Movement->SetComponentTickEnabled(false);
            Movement->TickComponent(Delta, LEVELTICK_All, &Movement->PrimaryComponentTick);
        }
    };

    const FVector Heard(650, 0, 0);
    const FSearcher First = SpawnSearcher(FVector(0, 0, 96));
    if (!TestNotNull(TEXT("A real enhanced body searches"), First.Body)) { return false; }
    Hear(First, Heard);
    TArray<FVector> Places;
    bool bSearchedBeforeArrival = false;
    bool bLookedLeft = false;
    bool bLookedRight = false;
    double SearchStart = -1.0;
    double SearchEnd = -1.0;
    for (int32 Frame = 0; Frame < 900 && SearchEnd < 0.0; ++Frame)
    {
        // The unseen target keeps moving. Nothing below may react to it.
        Target->SetActorLocation(FVector(2000, 1500 - Frame, 96));
        Step({First});
        const auto& Search = First.Controller->Search;
        if (Search.bActive && SearchStart < 0.0)
        {
            SearchStart = World->GetTimeSeconds();
            bSearchedBeforeArrival = FVector::Dist2D(First.Body->GetActorLocation(), Heard) > 200.0f;
        }
        if (Search.bActive && !Search.MoveId.IsValid())
        {
            const float Yaw = FRotator::NormalizeAxis(
                First.Body->GetActorRotation().Yaw - Search.Heading.Rotation().Yaw);
            bLookedLeft |= Yaw < -40.0f;
            bLookedRight |= Yaw > 30.0f;
        }
        FVector Destination;
        if (First.Controller->GetUnrealSearchDestination(Destination) &&
            (Places.IsEmpty() || !Places.Last().Equals(Destination, 1.0f)))
        {
            Places.Add(Destination);
        }
        if (SearchStart >= 0.0 && !Search.bActive) { SearchEnd = World->GetTimeSeconds(); }
    }
    TestTrue(TEXT("Losing the target starts a search"), SearchStart >= 0.0);
    TestFalse(TEXT("The last known position is reached before searching"), bSearchedBeforeArrival);
    TestTrue(TEXT("The body turns to look to one side"), bLookedLeft);
    TestTrue(TEXT("The body turns to look to the other side"), bLookedRight);
    TestTrue(TEXT("The search checks more than one place"), Places.Num() >= 2);
    TestTrue(TEXT("The search checks a bounded number of places"), Places.Num() <= 3);
    TestTrue(TEXT("The search ends within its time limit"), SearchEnd >= 0.0 && SearchEnd - SearchStart <= 14.5);
    for (int32 Index = 0; Index < Places.Num(); ++Index)
    {
        TestTrue(TEXT("Every place is away from the searched position"), FVector::Dist(Places[Index], Heard) >= 250.0f);
        for (int32 Other = 0; Other < Index; ++Other)
        {
            TestTrue(TEXT("No place is checked twice"), FVector::Dist(Places[Index], Places[Other]) >= 300.0f);
        }
    }
    for (const FVector& Place : Places) { AddInfo(FString::Printf(TEXT("Searched %s"), *Place.ToString())); }
    TestTrue(TEXT("The first place is hidden behind the wall"),
        !Places.IsEmpty() && Places[0].X > 900.0f);

    // Two squad mates with the same evidence split up.
    First.Body->SetActorLocation(FVector(0, -100, 96));
    const FSearcher Second = SpawnSearcher(FVector(0, 100, 96));
    if (!TestNotNull(TEXT("A squad mate searches too"), Second.Body)) { return false; }
    Hear(First, Heard);
    Hear(Second, Heard);
    bool bSplit = false;
    float Separation = 0.0f;
    for (int32 Frame = 0; Frame < 300 && !bSplit; ++Frame)
    {
        Step({First, Second});
        FVector A, B;
        bSplit = First.Controller->GetUnrealSearchDestination(A) && Second.Controller->GetUnrealSearchDestination(B);
        if (bSplit) { Separation = FVector::Dist(A, B); }
    }
    TestTrue(TEXT("Both squad mates search"), bSplit);
    TestTrue(TEXT("Squad mates check different places"), Separation >= 400.0f);

    // Fresh evidence replaces the search with an investigation.
    Hear(First, FVector(-700, -700, 0));
    Step({First, Second});
    TestFalse(TEXT("New evidence ends the search"), First.Controller->Search.bActive);
    TestTrue(TEXT("New evidence is investigated"), First.Controller->InvestigationMoveId.IsValid() &&
        First.Controller->InvestigationObservation.Equals(FVector(-700, -700, 0), 10.0f));

    // A route from anyone else ends a search and is never replaced by it.
    if (TestTrue(TEXT("The squad mate still searches"), Second.Controller->Search.bActive))
    {
        Second.Controller->MoveToLocation(FVector(-700, 700, 0), 20, false, true, false, true, nullptr, false);
        const FAIRequestID Foreign = Second.Controller->GetCurrentMoveRequestID();
        TestFalse(TEXT("A foreign route ends the search"), Second.Controller->Search.bActive);
        TestTrue(TEXT("A finished search stays finished for the same evidence"),
            Second.Controller->UpdateUnrealSearch(Target) && !Second.Controller->Search.bActive);
        TestTrue(TEXT("The foreign route survives"), Foreign.IsValid() &&
            Second.Controller->GetCurrentMoveRequestID() == Foreign);
    }
    Second.Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original never searches"), Second.Controller->UpdateUnrealSearch(Target));
    return !HasAnyErrors();
}
#endif
