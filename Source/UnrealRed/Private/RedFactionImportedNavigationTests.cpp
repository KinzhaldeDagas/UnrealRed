#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionInstallSubsystem.h"
#include "AI/NavigationSystemBase.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "KismetProceduralMeshLibrary.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionImportedNavigationRuntimeTest,
    "UnrealRed.AI.ImportedNavigationRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionImportedNavigationRuntimeTest::RunTest(const FString& Parameters)
{
    struct FScopedWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedWorld()
        {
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
    TestEqual(TEXT("Streamed geometry ships with full dynamic Recast generation"),
        GetDefault<ARecastNavMesh>()->GetRuntimeGenerationMode(), ERuntimeGenerationType::Dynamic);
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("The imported-navigation game world exists"), Fixture.World)) { return false; }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    FNavigationSystem::AddNavigationSystemToWorld(*Fixture.World, FNavigationSystemRunMode::GameMode);
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(Fixture.World);
    if (!TestNotNull(TEXT("The runtime navigation system exists"), Navigation)) { return false; }
    Navigation->ReleaseInitialBuildingLock();

    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("An actual imported level actor spawns"), Level)) { return false; }
    Level->bBuildNavMeshOnImport = true;
    Level->bCreateCollision = true;
    Level->NavMeshBoundsPadding = 120.0f;
    Level->NavMeshMinimumHeight = 600.0f;
    const FVector Origin(6000, 1200, 200);
    Level->SetActorLocation(Origin);
    TArray<FVector> Positions, Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UVs;
    TArray<FProcMeshTangent> Tangents;
    UKismetProceduralMeshLibrary::GenerateBoxMesh(FVector(2000, 2000, 20),
        Positions, Indices, Normals, UVs, Tangents);
    for (FVector& Position : Positions) { Position.Z -= 20.0; }
    UProceduralMeshComponent* Mesh = Level->ProceduralMeshComponent;
    Mesh->bUseAsyncCooking = false;
    Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Mesh->CreateMeshSection_LinearColor(0, Positions, Indices, Normals, UVs,
        TArray<FLinearColor>(), Tangents, true);
    Level->ImportedMeshSections.AddDefaulted();
    Level->RefreshNavMeshBoundsVolume();

    ANavMeshBoundsVolume* Volume = Level->SpawnedNavMeshBoundsVolume;
    if (!TestNotNull(TEXT("Production refresh creates navigation bounds"), Volume)) { return false; }
    UBoxComponent* RuntimeBox = Volume->FindComponentByClass<UBoxComponent>();
    if (!TestNotNull(TEXT("The runtime volume has geometry-independent box bounds"), RuntimeBox)) { return false; }
    const FBox ExpectedBounds = Mesh->Bounds.GetBox().ExpandBy(FVector(120, 120, 0));
    const FBox ActualBounds = Volume->GetComponentsBoundingBox(true);
    TestTrue(TEXT("The actual bounds cover the translated procedural floor"),
        ActualBounds.Min.X <= ExpectedBounds.Min.X && ActualBounds.Max.X >= ExpectedBounds.Max.X &&
        ActualBounds.Min.Y <= ExpectedBounds.Min.Y && ActualBounds.Max.Y >= ExpectedBounds.Max.Y &&
        ActualBounds.GetExtent().Z >= 300.0);
    TestEqual(TEXT("Navigation bounds do not collide with characters"),
        RuntimeBox->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
    TestFalse(TEXT("The volume itself does not become a navigation obstacle"), RuntimeBox->CanEverAffectNavigation());
    // Exercise the production queued-bounds path. Do not call Build here:
    // that would hide an unavailable dynamic generator behind a test rebuild.
    Navigation->Tick(0.5f);
    ANavigationData* Data = Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
    if (!TestNotNull(TEXT("Production bounds generate real Recast data at runtime"), Data)) { return false; }
    TestTrue(TEXT("The game-world navigation generator supports streamed updates"), Data->SupportsRuntimeGeneration());
    Data->EnsureBuildCompletion();
    FNavLocation Start, End;
    const bool bStart = Navigation->ProjectPointToNavigation(Origin + FVector(-1200, 0, 30), Start);
    const bool bEnd = Navigation->ProjectPointToNavigation(Origin + FVector(1200, 0, 30), End);
    TestTrue(TEXT("Both sides of the procedural floor project onto real navigation"), bStart && bEnd);
    if (bStart && bEnd)
    {
        UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
            Fixture.World, Start.Location, End.Location);
        TestTrue(TEXT("A complete runtime route crosses streamed procedural geometry"),
            Path && Path->IsValid() && !Path->IsPartial() && Path->GetPathLength() > 2000.0);
    }
    Level->RefreshNavMeshBoundsVolume();
    TestEqual(TEXT("Reimport refresh retains the existing navigation volume"), Level->SpawnedNavMeshBoundsVolume.Get(), Volume);
    TestEqual(TEXT("Refresh retains the existing runtime bounds component"),
        Volume->FindComponentByClass<UBoxComponent>(), RuntimeBox);
    Level->SetActorLocation(Origin + FVector(0, 1000, 0));
    Level->RefreshNavMeshBoundsVolume();
    TestTrue(TEXT("Reconciliation moves the real bounds with the imported level"),
        Volume->GetComponentsBoundingBox(true).GetCenter().Equals(ActualBounds.GetCenter() + FVector(0, 1000, 0), 0.1));
    Level->bBuildNavMeshOnImport = false;
    const uint32 RetiredVolumeId = Volume->GetUniqueID();
    Level->RefreshNavMeshBoundsVolume();
    TestNull(TEXT("Disabling imported navigation retires the owned volume"), Level->SpawnedNavMeshBoundsVolume.Get());
    TestFalse(TEXT("Disabling navigation also removes mesh navigation contribution"), Mesh->CanEverAffectNavigation());
    Navigation->Tick(0.1f);
    bool bRetiredBoundsStillRegistered = false;
    for (const FNavigationBounds& Bounds : Navigation->GetNavigationBounds())
    {
        bRetiredBoundsStillRegistered |= Bounds.UniqueID == RetiredVolumeId;
    }
    TestFalse(TEXT("The navigation system retires the previous imported generation's bounds"), bRetiredBoundsStillRegistered);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionImportedMultiplayerNavigationRuntimeTest,
    "UnrealRed.AI.ImportedMultiplayerNavigationRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionImportedMultiplayerNavigationRuntimeTest::RunTest(const FString& Parameters)
{
    FString InstallRoot, Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ImportedMultiplayerNavigationRuntime requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    struct FScopedMultiplayerNavigationWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedMultiplayerNavigationWorld()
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
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("The retail multiplayer navigation world exists"), Fixture.World)) { return false; }
    URedFactionInstallSubsystem* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("The fixture owns a selected-install subsystem"), Install) ||
        !TestTrue(TEXT("The selected installation is accepted"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    FNavigationSystem::AddNavigationSystemToWorld(*Fixture.World, FNavigationSystemRunMode::GameMode);
    UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(Fixture.World);
    if (!TestNotNull(TEXT("The retail import has a real runtime navigation system"), Navigation)) { return false; }
    Navigation->ReleaseInitialBuildingLock();

    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
        ARedFactionImportedLevelActor::StaticClass(), FTransform::Identity);
    if (!TestNotNull(TEXT("The production multiplayer level actor spawns"), Level)) { return false; }
    // Match the LAN GameMode's full-world import. Keep the actual asynchronous
    // collision path: a synchronous fixture floor cannot expose stale nav data.
    Level->VirtualLevelFileName = TEXT("dm01.rfl");
    Level->RoomIndex = INDEX_NONE;
    Level->bIncludeTransparent = false;
    Level->bIncludeSkyRooms = false;
    Level->bCreateCollision = true;
    Level->bImportOnBeginPlay = false;
    Level->bEnableUnrealGeo = true;
    Level->bPartitionLargeUnrealGeoSections = true;
    Level->bBuildNavMeshOnImport = true;
    Level->FinishSpawning(FTransform::Identity);
    if (!TestTrue(TEXT("The actual selected-install dm01 RFL imports"), Level->ImportNow(Error)))
    {
        AddError(Error);
        return false;
    }

    // Let queued bounds/geometry be gathered before waiting for Chaos. Waiting
    // for collision first would hide a nav cache that sampled an unfinished cook.
    const bool bCollisionReadyImmediately = Level->IsImportedLevelReadyForNetworkGameplay();
    Navigation->Tick(0.05f);
    TestTrue(TEXT("The imported retail level is multiplayer content"), Level->ImportedLevel.LevelInfo.bMultiplayerLevel);
    TestTrue(TEXT("The real imported mesh retains production asynchronous cooking"),
        Level->ProceduralMeshComponent && Level->ProceduralMeshComponent->bUseAsyncCooking);
    const double CollisionDeadline = FPlatformTime::Seconds() + 15.0;
    while (!Level->IsImportedLevelReadyForNetworkGameplay() && FPlatformTime::Seconds() < CollisionDeadline)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 1.0f / 30.0f);
        Navigation->Tick(1.0f / 30.0f);
        FPlatformProcess::SleepNoStats(0.001f);
    }
    if (!TestTrue(TEXT("The actual retail import completes its latest collision cook"),
        Level->IsImportedLevelReadyForNetworkGameplay())) { return false; }

    // Continue ordinary actor/navigation ticks after publication so the
    // production quiet-period refresh can consume the latest collision body.
    for (int32 Frame = 0; Frame < 30; ++Frame)
    {
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 1.0f / 30.0f);
        Navigation->Tick(1.0f / 30.0f);
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
    }
    // Use only the production dynamic queued-bounds path. No global Build or
    // direct Recast generator initialization is allowed to repair this fixture.
    Navigation->Tick(0.5f);
    ANavigationData* Data = Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
    if (!TestNotNull(TEXT("The actual RFL bounds create runtime navigation data"), Data)) { return false; }
    TestTrue(TEXT("The actual RFL uses a dynamic navigation generator"), Data->SupportsRuntimeGeneration());
    Data->EnsureBuildCompletion();

    const FVector ProjectionExtent(150.0, 150.0, 300.0);
    int32 FiniteRespawns = 0, ProjectedRespawns = 0;
    for (const FRedFactionRespawnPoint& Respawn : Level->ImportedLevel.RespawnPoints)
    {
        if (Respawn.Position.ContainsNaN()) { continue; }
        ++FiniteRespawns;
        FNavLocation Projected;
        // Decoded RFL positions already use world-space UE coordinates. A
        // level-bounds-wide query could disguise an empty local gameplay floor.
        if (Navigation->ProjectPointToNavigation(Respawn.Position, Projected, ProjectionExtent))
        {
            const FVector Delta = (Projected.Location - Respawn.Position).GetAbs();
            if (!Projected.Location.ContainsNaN() && Delta.X <= ProjectionExtent.X + 0.1 &&
                Delta.Y <= ProjectionExtent.Y + 0.1 && Delta.Z <= ProjectionExtent.Z + 0.1)
            {
                ++ProjectedRespawns;
            }
        }
    }
    AddInfo(FString::Printf(TEXT("Retail dm01 navigation: collision_ready_immediately=%d authored_finite_respawns=%d projected_respawns=%d extent=%s"),
        bCollisionReadyImmediately ? 1 : 0, FiniteRespawns, ProjectedRespawns, *ProjectionExtent.ToString()));
    TestTrue(TEXT("The actual retail multiplayer map supplies finite authored respawns"), FiniteRespawns > 0);
    TestTrue(TEXT("At least one authored multiplayer respawn projects onto a nearby real RFL navigation floor"),
        ProjectedRespawns > 0);
    return !HasAnyErrors();
}
#endif
