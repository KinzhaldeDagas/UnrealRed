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
#include "GameFramework/ProjectileMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionWeaponProjectileActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIEvasionRuntimeTest,
    "UnrealRed.AI.Alt.EvasionRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIEvasionRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("EvasionRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedEvasionWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedEvasionWorld()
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
        AddError(Error.IsEmpty() ? TEXT("The evasion world initialization failed.") : Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    // Real damage needs body identities, which need a published level.
    if (!TestNotNull(TEXT("A displaced retail level publishes body ownership"),
            RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, Error))) { AddError(Error); return false; }
    AActor* Floor = World->SpawnActor<AActor>();
    auto* FloorMesh = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(FloorMesh);
    Floor->AddInstanceComponent(FloorMesh);
    FloorMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!TestTrue(TEXT("The evasion runs on actual collision geometry"), FloorMesh->GetStaticMesh() != nullptr)) { return false; }
    FloorMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    FloorMesh->SetCollisionResponseToAllChannels(ECR_Block);
    FloorMesh->SetMobility(EComponentMobility::Static);
    FloorMesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(48, 48, 0.2)));
    FloorMesh->RegisterComponent();
    // A long wall gives real shelter on its far side.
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
    if (!TestNotNull(TEXT("The evasion owns a real navigation system"), Navigation)) { return false; }
    Navigation->OnNavigationBoundsUpdated(Bounds);
    ANavigationData* NavData = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
    if (!TestTrue(TEXT("The evasion uses shipped dynamic navigation"), NavData && NavData->SupportsRuntimeGeneration())) { return false; }
    Navigation->ReleaseInitialBuildingLock();
    Navigation->Build();
    NavData->EnsureBuildCompletion();

    auto* Target = World->SpawnActor<ACharacter>();
    auto* Player = World->SpawnActor<APlayerController>();
    if (!Target || !Player) { AddError(TEXT("The evasion target failed to spawn.")); return false; }
    Target->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Target->SetActorLocation(FVector(2000, 1500, 96));
    Player->Possess(Target);
    Target->SetPlayerState(World->SpawnActor<APlayerState>());
    struct FFighter
    {
        ARedFactionBrowserCharacter* Body = nullptr;
        ARedFactionAIController* Controller = nullptr;
    };
    const auto SpawnFighter = [&](const FVector& Location) -> FFighter
    {
        FFighter Result;
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Result.Body = World->SpawnActor<ARedFactionBrowserCharacter>(Location, FRotator::ZeroRotator, Spawn);
        Result.Controller = World->SpawnActor<ARedFactionAIController>();
        if (!Result.Body || !Result.Controller) { return FFighter(); }
        auto* Body = Result.Body;
        // Initialize the installed character first: damage needs its class.
        if (!Body->HasActorBegunPlay()) { Body->DispatchBeginPlay(); }
        Body->SetWeaponMultiplayerRules(true);
        Body->bPreviewEnemy = true;
        Body->AIPipeline = ERedFactionAIPipeline::Unreal;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100;
        Body->CurrentArmor = 0;
        Body->PreviewEnemyDesiredMoveSpeed = 450;
        Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Body->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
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
    // Drive the real character decision, path following and walking.
    const auto Step = [&](const TArray<FFighter>& Fighters)
    {
        constexpr float Delta = 1.0f / 30.0f;
        World->Tick(LEVELTICK_All, Delta);
        for (const FFighter& Fighter : Fighters)
        {
            Fighter.Body->UpdatePreviewEnemyMovement(Delta);
            UPathFollowingComponent* Following = Fighter.Controller->GetPathFollowingComponent();
            Following->TickComponent(Delta, LEVELTICK_All, &Following->PrimaryComponentTick);
            UCharacterMovementComponent* Movement = Fighter.Body->GetCharacterMovement();
            Movement->SetComponentTickEnabled(false);
            Movement->TickComponent(Delta, LEVELTICK_All, &Movement->PrimaryComponentTick);
        }
    };

    // Real weapon profiles, thrown by the player's character.
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Thrower = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(-2000, -2000, 96), FRotator::ZeroRotator, Spawn);
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Thrower || !Level) { AddError(TEXT("The thrower or level owner failed to spawn.")); return false; }
    Level->ImportedLevel.LogicalFileName = TEXT("evasion_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Thrower->CurrentLife = Thrower->MaximumLife = 100;
    Thrower->bLifeInitialized = true;
    const auto ReadProfile = [&](const TCHAR* Name, FRedFactionWeaponRuntimeProfile& Out)
    {
        if (!Thrower->AcquireWeaponInternal(Name, FString(), FString(), 8, false, false, Error)) { return false; }
        Thrower->EquippedWeaponIndex = Thrower->FindOwnedWeaponIndexByName(Name);
        Thrower->EquippedWeaponName = Name;
        Thrower->GetEquippedWeaponRuntimeProfile(false, Out);
        return Thrower->EquippedWeaponIndex != INDEX_NONE;
    };
    FRedFactionWeaponRuntimeProfile Grenade;
    FRedFactionWeaponRuntimeProfile Rocket;
    FRedFactionWeaponRuntimeProfile Charge;
    if (!TestTrue(TEXT("The retail explosives resolve"), ReadProfile(TEXT("Grenade"), Grenade) &&
            ReadProfile(TEXT("Rocket Launcher"), Rocket) && ReadProfile(TEXT("Remote Charge"), Charge)))
    {
        AddError(Error);
        return false;
    }
    AddInfo(FString::Printf(TEXT("EVASION grenade radius=%.0f fuse=%.2f damage=%.0f; charge radius=%.0f remote=%d; rocket contact=%d"),
        Grenade.Radius, Grenade.ProjectileLifetimeSeconds, Grenade.Damage, Charge.Radius, Charge.bRemoteCharge, Rocket.bProjectileExplodesOnImpact));
    const auto Drop = [&](const FRedFactionWeaponRuntimeProfile& Profile, const FVector& Location)
    {
        FActorSpawnParameters Parameters2 = Spawn;
        Parameters2.Owner = Thrower;
        Parameters2.Instigator = Thrower;
        auto* Explosive = World->SpawnActor<ARedFactionWeaponProjectileActor>(Location, FRotator::ZeroRotator, Parameters2);
        if (Explosive && !Explosive->ConfigureProjectile(Profile, Level, FVector::ForwardVector, nullptr, Error))
        {
            AddError(Error);
            Explosive = nullptr;
        }
        if (Explosive)
        {
            if (!Explosive->HasActorBegunPlay()) { Explosive->DispatchBeginPlay(); }
            Explosive->SetActorTickEnabled(false);
            Explosive->ProjectileMovementComponent->StopMovementImmediately();
            Explosive->ProjectileMovementComponent->Deactivate();
            Explosive->ProjectileMovementComponent->SetComponentTickEnabled(false);
        }
        return Explosive;
    };
    FVector BlastOrigin;
    float BlastRadius = 0.0f;

    // One reacts, one never moves, and one runs the Original AI.
    const FFighter Runner = SpawnFighter(FVector(-900, 0, 96));
    const FFighter Original = SpawnFighter(FVector(-900, 0, 96));
    auto* Stayed = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(-900, 0, 96), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("All characters exist"), Runner.Body && Original.Body && Stayed)) { return false; }
    if (!Stayed->HasActorBegunPlay()) { Stayed->DispatchBeginPlay(); }
    Stayed->SetWeaponMultiplayerRules(true);
    Stayed->bLifeInitialized = true;
    Stayed->CurrentLife = Stayed->MaximumLife = 1000;
    Stayed->CurrentArmor = 0;
    Stayed->SetActorTickEnabled(false);
    Stayed->GetCharacterMovement()->SetComponentTickEnabled(false);
    Stayed->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
    Stayed->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
    Original.Body->AIPipeline = ERedFactionAIPipeline::Original;
    Original.Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    ARedFactionWeaponProjectileActor* Live = Drop(Grenade, FVector(-750, 0, 20));
    if (!TestNotNull(TEXT("A real grenade is live"), Live)) { return false; }
    TestTrue(TEXT("A live grenade reports its pending blast"), Live->GetPendingTimedBlast(BlastOrigin, BlastRadius));
    TestEqual(TEXT("It reports the authored radius"), BlastRadius, Grenade.Radius);
    const double Dropped = World->GetTimeSeconds();
    double Reacted = -1.0;
    double Safe = -1.0;
    bool bHeldUntilBlast = true;
    bool bExploded = false;
    for (int32 Frame = 0; Frame < 300 && !bExploded; ++Frame)
    {
        Step({Runner});
        const double Elapsed = World->GetTimeSeconds() - Dropped;
        // This fixture drives actor ticks itself, including the real fuse.
        if (IsValid(Live)) { Live->TickActor(1.0f / 30.0f, LEVELTICK_All, Live->PrimaryActorTick); }
        TestFalse(TEXT("Original AI does not evade"), Original.Controller->UpdateUnrealEvasion());
        bExploded = !IsValid(Live) || !Live->GetPendingTimedBlast(BlastOrigin, BlastRadius);
        if (Runner.Controller->Evasion.bActive && Reacted < 0.0) { Reacted = Elapsed; }
        const bool bOutside = FVector::Dist(Runner.Body->GetActorLocation(), FVector(-750, 0, 20)) > Grenade.Radius;
        if (bOutside && Safe < 0.0) { Safe = Elapsed; }
        if (Safe >= 0.0 && !bExploded) { bHeldUntilBlast &= bOutside && Runner.Controller->Evasion.bActive; }
    }
    AddInfo(FString::Printf(TEXT("EVASION reacted=%.2fs safe=%.2fs fuse=%.2fs life runner=%.1f stayed=%.1f"),
        Reacted, Safe, Grenade.ProjectileLifetimeSeconds, Runner.Body->CurrentLife, Stayed->CurrentLife));
    TestTrue(TEXT("The real fuse detonates the grenade"), bExploded);
    TestTrue(TEXT("There is a human reaction delay"), Reacted >= 0.3 && Reacted < 0.7);
    TestTrue(TEXT("The character is out of the blast before it goes off"), Safe > 0.0 && Safe < Grenade.ProjectileLifetimeSeconds);
    TestTrue(TEXT("The character stays out until it goes off"), bHeldUntilBlast);
    TestEqual(TEXT("The blast does not hurt the character who ran"), Runner.Body->CurrentLife, 100.0f);
    TestTrue(TEXT("The same blast hurts the character who stayed"), Stayed->CurrentLife < 1000.0f);
    // Prove the runner was spared by distance, not by the fixture.
    const float RunnerLife = Runner.Body->CurrentLife;
    Runner.Body->CurrentLife = Runner.Body->MaximumLife = 1000;
    ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(World, Thrower, Thrower,
        Runner.Body->GetActorLocation() + FVector(150, 0, 0), Grenade.Radius, Grenade.Damage, Grenade.DamageTypeName, 1.0f, 0.0f);
    TestTrue(TEXT("The runner can be hurt by the same blast up close"), Runner.Body->CurrentLife < 1000.0f);
    Runner.Body->MaximumLife = 100;
    Runner.Body->CurrentLife = RunnerLife;
    Step({Runner});
    TestFalse(TEXT("Evasion ends with the explosion"), Runner.Controller->Evasion.bActive);
    TestFalse(TEXT("No evasion route remains"), Runner.Controller->Evasion.MoveId.IsValid());

    const auto Reset = [&](const FVector& Location, const float Yaw)
    {
        Runner.Controller->ClearUnrealEvasion();
        Runner.Controller->KnownExplosives.Reset();
        Runner.Controller->NextExplosiveScanTime = 0.0;
        Runner.Body->SetActorLocationAndRotation(Location, FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
        Runner.Controller->SetControlRotation(FRotator(0, Yaw, 0));
        Runner.Body->GetCharacterMovement()->StopMovementImmediately();
    };
    const auto Notices = [&]()
    {
        Runner.Controller->ObserveUnrealExplosives();
        return Runner.Controller->KnownExplosives.Num() > 0;
    };

    // The wall spans x 880 to 920 and y -150 to 750.
    auto* BehindWall = Drop(Grenade, FVector(1000, 300, 20));
    if (!TestNotNull(TEXT("A grenade lies behind the wall"), BehindWall)) { return false; }
    Reset(FVector(780, 300, 96), 0.0f);
    TestFalse(TEXT("A grenade behind a wall is not noticed"), Notices());
    BehindWall->SetActorLocation(FVector(700, 300, 20));
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionEvasionTest), true, Runner.Body);
    const ARedFactionAIController::FKnownBlast Blast{FVector(700, 300, 20), Grenade.Radius};
    TestTrue(TEXT("Open ground near the grenade is dangerous"),
        Runner.Controller->GetUnrealBlastClearance(FVector(600, 300, 96), MakeArrayView(&Blast, 1), Query) < 0.0f);
    TestTrue(TEXT("The far side of the wall is shelter"),
        Runner.Controller->GetUnrealBlastClearance(FVector(980, 300, 96), MakeArrayView(&Blast, 1), Query) >= 0.0f);
    BehindWall->Destroy();

    // Notice what is seen, or heard landing close by.
    FRedFactionWeaponRuntimeProfile Wide = Grenade;
    Wide.Radius = 900.0f;
    auto* Behind = Drop(Wide, FVector(-1700, -900, 20));
    if (!TestNotNull(TEXT("A grenade lies far behind"), Behind)) { return false; }
    Reset(FVector(-1000, -900, 96), 0.0f);
    TestFalse(TEXT("A distant grenade behind the character is not noticed"), Notices());
    Reset(FVector(-1000, -900, 96), 180.0f);
    TestTrue(TEXT("Turning toward it reveals it"), Notices());
    Behind->SetActorLocation(FVector(-1300, -900, 20));
    Reset(FVector(-1000, -900, 96), 0.0f);
    TestTrue(TEXT("One landing close behind is heard"), Notices());
    Behind->Destroy();

    auto* Contact = Drop(Rocket, FVector(-1000, 0, 60));
    if (!TestNotNull(TEXT("A real rocket exists"), Contact)) { return false; }
    TestFalse(TEXT("A rocket has no fuse to run from"), Contact->GetPendingTimedBlast(BlastOrigin, BlastRadius));
    Contact->Destroy();

    // Scripted movement keeps its owner.
    auto* Scripted = Drop(Grenade, FVector(-750, 0, 20));
    Reset(FVector(-900, 0, 96), 0.0f);
    for (int32 Frame = 0; Frame < 18; ++Frame) { Step({Runner}); }
    TestTrue(TEXT("The character evades before the mission takes over"), Runner.Controller->Evasion.bActive);
    Runner.Body->bPreviewEnemyOriginalGotoActive = true;
    Runner.Body->PreviewEnemyOriginalNumericAIMode = 2;
    Runner.Body->PreviewEnemyOriginalGotoDestination = Runner.Body->GetActorLocation() + FVector(0, 800, 0);
    Step({Runner});
    TestFalse(TEXT("A scripted route ends the evasion"), Runner.Controller->Evasion.bActive);
    Runner.Body->bPreviewEnemyOriginalGotoActive = false;
    Runner.Body->PreviewEnemyOriginalNumericAIMode = 0;
    if (IsValid(Scripted)) { Scripted->Destroy(); }

    // A remote charge may never go off, so it cannot hold anyone forever.
    auto* Remote = Drop(Charge, FVector(-750, 0, 20));
    if (!TestNotNull(TEXT("A real remote charge is live"), Remote)) { return false; }
    Reset(FVector(-900, 0, 96), 0.0f);
    bool bEvadedCharge = false;
    double LastEvasion = 0.0;
    const double ChargeStart = World->GetTimeSeconds();
    for (int32 Frame = 0; Frame < 270; ++Frame)
    {
        Step({Runner});
        if (Runner.Controller->Evasion.bActive) { bEvadedCharge = true; LastEvasion = World->GetTimeSeconds() - ChargeStart; }
    }
    TestTrue(TEXT("The charge is still live"), IsValid(Remote) && Remote->GetPendingTimedBlast(BlastOrigin, BlastRadius));
    TestTrue(TEXT("A remote charge is evaded for a limited time"), bEvadedCharge && LastEvasion > 3.0 && LastEvasion < 7.0);
    return !HasAnyErrors();
}
#endif
