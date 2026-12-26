#include "RedFactionAIController.h"
#include "RedFactionAIPipeline.h"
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

namespace
{
    struct FScopedMapItemWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedMapItemWorld()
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIMapItemRuntimeTest,
    "UnrealRed.AI.Alt.MapItemRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIMapItemRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("MapItemRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    FScopedMapItemWorld Fixture;
    FString Error;
    if (!TestTrue(TEXT("The fixture builds real collision and navigation"), Fixture.Initialize(InstallRoot, Error)))
    {
        if (!Error.IsEmpty()) { AddError(Error); }
        return false;
    }
    UWorld* World = Fixture.World;
    ARedFactionImportedLevelActor* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Level) { AddError(TEXT("The level actor failed to spawn.")); return false; }
    Level->ImportedLevel.LogicalFileName = TEXT("map_item_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;

    struct FBot { ARedFactionBrowserCharacter* Body = nullptr; ARedFactionAIController* Controller = nullptr; };
    const auto SpawnBot = [&](const FVector& Location) -> FBot
    {
        FBot Bot;
        Bot.Body = World->SpawnActor<ARedFactionBrowserCharacter>();
        Bot.Controller = World->SpawnActor<ARedFactionAIController>();
        Bot.Body->bPreviewEnemy = Bot.Body->bLocalMultiplayerBot = true;
        Bot.Body->bUseMultiplayerWeaponRules = true;
        Bot.Body->AIPipeline = ERedFactionAIPipeline::Unreal;
        Bot.Body->bLifeInitialized = Bot.Body->bArmorInitialized = true;
        Bot.Body->CurrentLife = Bot.Body->MaximumLife = 100;
        Bot.Body->CurrentArmor = Bot.Body->MaximumArmor = 100;
        Bot.Body->PreviewEnemyLevelActor = Level;
        Bot.Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Bot.Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Bot.Body->SetActorLocation(Location);
        Bot.Body->SetActorTickEnabled(false);
        Bot.Body->GetCharacterMovement()->SetComponentTickEnabled(false);
        Bot.Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        Bot.Body->GetCharacterMovement()->MaxWalkSpeed = 450;
        Bot.Controller->Possess(Bot.Body);
        Bot.Controller->SetControlRotation(FRotator::ZeroRotator);
        // Trips across the level have their own part further down.
        Bot.Controller->NextSupplyScanTime = 1.0e9;
        return Bot;
    };
    enum class EItem { Health, Armor, Weapon, Ammo };
    const auto SpawnItem = [&](const EItem Kind, const FVector& Location, const TCHAR* Weapon = TEXT(""),
        const int32 Count = 50, const bool bStay = false) -> ARedFactionWeaponPickupActor*
    {
        const FTransform Transform(Location);
        auto* Item = World->SpawnActorDeferred<ARedFactionWeaponPickupActor>(
            ARedFactionWeaponPickupActor::StaticClass(), Transform, Level, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        Item->bRestoresLife = Kind == EItem::Health;
        Item->bRepairsArmor = Kind == EItem::Armor;
        Item->bWeaponPickup = Kind == EItem::Weapon;
        Item->WeaponName = Weapon;
        Item->PickupCount = Count;
        Item->bMultiplayerRules = Item->bRespawns = true;
        Item->bWeaponsStay = bStay;
        Item->RespawnTimeSeconds = 20;
        Item->bSpinAndHover = false;
        UGameplayStatics::FinishSpawningActor(Item, Transform);
        Item->PickupSphereComponent->SetCanEverAffectNavigation(false);
        return Item;
    };
    const auto Rescan = [&](const FBot& Bot)
    {
        Bot.Controller->ClearUnrealWeaponScavenging();
        Bot.Controller->NextScavengingObservationTime = 0;
        Bot.Controller->UpdateUnrealWeaponScavenging();
        return Bot.Controller->ScavengingPickup.Get();
    };
    const auto Run = [&](const FBot& Bot, const float Seconds, TFunctionRef<bool()> Done)
    {
        constexpr float Step = 1.0f / 30.0f;
        UPathFollowingComponent* Following = Bot.Controller->GetPathFollowingComponent();
        UCharacterMovementComponent* Movement = Bot.Body->GetCharacterMovement();
        for (float Time = 0; Time < Seconds; Time += Step)
        {
            World->Tick(LEVELTICK_All, Step);
            Bot.Controller->UpdateUnrealWeaponScavenging();
            Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
            Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
            if (Done()) { return true; }
        }
        return false;
    };
    const FVector Start(-1500, 0, 96);

    // Health: ignored at full life, worth a trip when hurt.
    const FBot Bot = SpawnBot(Start);
    float Gain = 0;
    ARedFactionWeaponPickupActor* Health = SpawnItem(EItem::Health, Start + FVector(1200, 0, -56));
    TestFalse(TEXT("A bot with full life has no use for health"), Health->TryEvaluateAltAIRecovery(Bot.Body, Gain));
    TestNull(TEXT("A bot with full life does not go for health"), Rescan(Bot));
    Bot.Body->CurrentLife = 30;
    TestTrue(TEXT("A hurt bot goes for the health it can see"), Rescan(Bot) == Health);
    TestTrue(TEXT("The route is active"), Bot.Controller->IsUnrealScavengingRouteActive());
    TestTrue(TEXT("The bot runs there and collects it"), Run(Bot, 8, [&]() { return Bot.Body->CurrentLife > 30; }));
    TestEqual(TEXT("The health item gives its own amount"), Bot.Body->CurrentLife, 80.0f);
    TestFalse(TEXT("The collected item is gone"), Health->IsPickupActive());
    TestTrue(TEXT("The collected item will respawn"), Health->bRespawnPending);
    Bot.Controller->UpdateUnrealWeaponScavenging();
    TestFalse(TEXT("The finished trip releases movement"), Bot.Controller->IsUnrealScavengingRouteActive());

    // Out of sight stays unknown.
    Bot.Body->CurrentLife = 30;
    Bot.Body->SetActorLocation(Start);
    ARedFactionWeaponPickupActor* Behind = SpawnItem(EItem::Health, Start + FVector(-500, 0, -56));
    TestNull(TEXT("A bot does not know about an item behind it"), Rescan(Bot));
    Behind->Destroy();

    // Whoever is in need knows where the items of the level are.
    const FBot Needy = SpawnBot(Start + FVector(0, -900, 0));
    const auto Supply = [&]()
    {
        Needy.Controller->NextSupplyScanTime = 0;
        Needy.Controller->FailedMapItems.Reset();
        return Rescan(Needy);
    };
    Needy.Body->CurrentLife = 30;
    ARedFactionWeaponPickupActor* Distant = SpawnItem(EItem::Health, Start + FVector(3300, 600, -56));
    TestTrue(TEXT("A badly hurt bot crosses the level for health"), Supply() == Distant && Needy.Controller->bScavengingSupplyRun);
    TestTrue(TEXT("and gets there"), Run(Needy, 14, [&]() { return Needy.Body->CurrentLife > 30; }));
    Needy.Controller->UpdateUnrealWeaponScavenging();
    TestFalse(TEXT("The trip is over then"), Needy.Controller->bScavengingSupplyRun);
    Distant->Destroy();
    Needy.Body->SetActorLocation(Start + FVector(0, -900, 0));
    Needy.Body->CurrentLife = 100;
    ARedFactionWeaponPickupActor* DistantGun = SpawnItem(EItem::Weapon, Start + FVector(3300, 0, -56), TEXT("Assault Rifle"), 84);
    TestTrue(TEXT("Without a good gun a bot crosses the level for one"), Supply() == DistantGun);
    Needy.Body->bPreviewEnemyHasCombatTarget = Needy.Body->bPreviewEnemyCombatHasLineOfSight = true;
    TestNull(TEXT("but not with an enemy in view"), Supply());

    // Running away.
    const auto Decide = [&]()
    {
        for (int32 Try = 0; Try < 60; ++Try)
        {
            Needy.Controller->NextRetreatDecisionTime = 0;
            if (Needy.Controller->UpdateUnrealRetreat()) { return true; }
        }
        return false;
    };
    Needy.Body->PreviewEnemyCombatTargetLocation = Start + FVector(1200, -900, 0);
    TestFalse(TEXT("A healthy bot never runs from a fight"), Decide());
    Needy.Body->CurrentLife = 20;
    Needy.Controller->NextRetreatDecisionTime = 1.0e9;
    TestFalse(TEXT("A bot decides only now and then"), Needy.Controller->UpdateUnrealRetreat());
    TestTrue(TEXT("A badly hurt bot runs sooner or later"), Decide());
    ARedFactionWeaponPickupActor* BeyondEnemy = SpawnItem(EItem::Health, Start + FVector(2400, -900, -56));
    TestNull(TEXT("It runs neither past the enemy nor for a gun"), Supply());
    ARedFactionWeaponPickupActor* Safe = SpawnItem(EItem::Health, Start + FVector(-500, 400, -56));
    TestTrue(TEXT("It runs for the health on the safe side"), Supply() == Safe);
    Needy.Body->CurrentLife = 90;
    TestFalse(TEXT("Healed, it fights again"), Needy.Controller->UpdateUnrealRetreat());
    Needy.Controller->ClearUnrealWeaponScavenging();
    for (AActor* Used : TArray<AActor*>{BeyondEnemy, Safe, DistantGun, Needy.Controller, Needy.Body}) { Used->Destroy(); }

    // Contact, without a trip, also in the middle of a fight.
    Bot.Body->CurrentArmor = 20;
    Bot.Body->bPreviewEnemyHasCombatTarget = Bot.Body->bPreviewEnemyCombatHasLineOfSight = true;
    ARedFactionWeaponPickupActor* Armor = SpawnItem(EItem::Armor, Start + FVector(0, 400, -56), TEXT(""), 30);
    Bot.Body->SetActorLocation(Start + FVector(0, 400, 0));
    TestEqual(TEXT("Running over armour during a fight collects it"), Bot.Body->CurrentArmor, 50.0f);
    TestFalse(TEXT("The armour is used up"), Armor->IsPickupActive());
    Bot.Body->SetActorLocation(Start);
    Bot.Body->CurrentLife = Bot.Body->CurrentArmor = 100;

    // Weapons: a short detour with an enemy in view, a longer trip without.
    ARedFactionWeaponPickupActor* FarGun = SpawnItem(EItem::Weapon, Start + FVector(1500, 0, -56), TEXT("Assault Rifle"), 84);
    TestNull(TEXT("With an enemy in view a bot does not cross the map for a gun"), Rescan(Bot));
    Bot.Body->bPreviewEnemyCombatHasLineOfSight = false;
    TestTrue(TEXT("Once the enemy is out of view it does"), Rescan(Bot) == FarGun);
    Bot.Controller->ClearUnrealWeaponScavenging();
    FarGun->Destroy();
    Bot.Body->bPreviewEnemyCombatHasLineOfSight = true;
    ARedFactionWeaponPickupActor* Ammo = SpawnItem(EItem::Ammo, Start + FVector(300, 300, -56), TEXT("Assault Rifle"), 42);
    TestFalse(TEXT("Ammunition is useless without its weapon"), Ammo->TryEvaluateAltAIRecovery(Bot.Body, Gain));
    ARedFactionWeaponPickupActor* Gun = SpawnItem(EItem::Weapon, Start + FVector(600, 0, -56), TEXT("Assault Rifle"), 84, true);
    TestTrue(TEXT("A nearby gun is worth a detour during a fight"), Rescan(Bot) == Gun);
    TestTrue(TEXT("The bot reaches the gun"), Run(Bot, 6, [&]() { return !Bot.Body->OwnedWeapons.IsEmpty(); }));
    TestTrue(TEXT("With weapons-stay on, the gun remains for others"), Gun->IsPickupActive());
    TestFalse(TEXT("The same bot cannot take a staying gun twice in one life"), Gun->TryEvaluateAltAIRecovery(Bot.Body, Gain));
    TestTrue(TEXT("Its ammunition is useful now"), Ammo->TryEvaluateAltAIRecovery(Bot.Body, Gain));
    const FBot Second = SpawnBot(Start + FVector(0, -500, 0));
    TestTrue(TEXT("Another bot can still take the staying gun"), Gun->TryEvaluateAltAIRecovery(Second.Body, Gain));

    // Two bots do not run for the same item.
    Bot.Controller->ClearUnrealWeaponScavenging();
    Gun->Destroy();
    Ammo->Destroy();
    Bot.Body->bPreviewEnemyHasCombatTarget = Bot.Body->bPreviewEnemyCombatHasLineOfSight = false;
    Bot.Body->SetActorLocation(Start);
    Bot.Body->CurrentLife = Second.Body->CurrentLife = 40;
    ARedFactionWeaponPickupActor* Shared = SpawnItem(EItem::Health, Start + FVector(900, -250, -56));
    TestTrue(TEXT("The first bot claims the health"), Rescan(Bot) == Shared);
    TestNull(TEXT("The second bot leaves it to the first"), Rescan(Second));

    // An item that could not be reached is left alone for a while.
    Bot.Controller->ScavengingDeadline = 0;
    Bot.Controller->UpdateUnrealWeaponScavenging();
    TestNull(TEXT("A failed item is not chosen again at once"), Rescan(Bot));
    TestTrue(TEXT("It is free for the other bot"), Rescan(Second) == Shared);
    Second.Controller->ClearUnrealWeaponScavenging();
    for (auto& Failed : Bot.Controller->FailedMapItems) { Failed.Value = 0; }
    TestTrue(TEXT("It is considered again later"), Rescan(Bot) == Shared);
    Bot.Controller->ClearUnrealWeaponScavenging();

    // Dropped guns belong to whoever touches them first.
    const auto Drop = [&](const FVector& Location)
    {
        FRedFactionDroppedWeaponPickup Dropped;
        Dropped.WeaponName = TEXT("12mm handgun");
        Dropped.ItemClassName = TEXT("Handgun");
        Dropped.PickupCount = 24;
        Dropped.bMultiplayerRules = true;
        Dropped.SpawnTransform = FTransform(Location);
        return Level->SpawnDroppedWeaponPickup(Dropped);
    };
    const FVector DropSpot = Start + FVector(0, 700, -56);
    TWeakObjectPtr<ARedFactionWeaponPickupActor> Dropped = Drop(DropSpot);
    uint32 Lease = 0;
    if (TestTrue(TEXT("Another bot can claim a dropped gun"), Dropped.IsValid() && Dropped->TryReserveForAltAI(Second.Body, 3, Lease)))
    {
        const int32 Guns = Bot.Body->OwnedWeapons.Num();
        Bot.Body->SetActorLocation(DropSpot + FVector(0, 0, 56));
        TestEqual(TEXT("The bot that touches the gun gets it"), Bot.Body->OwnedWeapons.Num(), Guns + 1);
        TestFalse(TEXT("The dropped gun is gone"), Dropped.IsValid() && Dropped->IsPickupActive());
    }
    Bot.Body->SetActorLocation(Start);

    // Campaign characters and Original AI leave map items to the player.
    Bot.Body->bLocalMultiplayerBot = false;
    TestFalse(TEXT("A campaign character does not use map items"), Shared->TryEvaluateAltAIRecovery(Bot.Body, Gain));
    TestNull(TEXT("A campaign character does not go for map items"), Rescan(Bot));
    Bot.Body->SetActorLocation(Shared->GetActorLocation() + FVector(0, 0, 56));
    TestEqual(TEXT("A campaign character gets nothing by contact"), Bot.Body->CurrentLife, 40.0f);
    Bot.Body->SetActorLocation(Start);
    Second.Body->AIPipeline = ERedFactionAIPipeline::Original;
    Second.Body->SetActorLocation(Shared->GetActorLocation() + FVector(0, 0, 56));
    TestEqual(TEXT("An Original AI bot gets nothing by contact"), Second.Body->CurrentLife, 40.0f);
    TestTrue(TEXT("The item is still there"), Shared->IsPickupActive());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionBotCharactersTest, "UnrealRed.Multiplayer.BotCharacters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionBotCharactersTest::RunTest(const FString&)
{
    FString InstallRoot, Error;
    FScopedMapItemWorld Fixture;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot) || !Fixture.Initialize(InstallRoot, Error))
    {
        AddError(TEXT("The fixture needs a Red Faction installation. ") + Error);
        return false;
    }
    UWorld* World = Fixture.World;
    auto* Pipeline = Fixture.Instance->GetSubsystem<URedFactionAIPipelineSubsystem>();
    TestTrue(TEXT("Match bots play with the Unreal AI unless told otherwise"),
        URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(World) == ERedFactionAIPipeline::Unreal);
    Pipeline->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestTrue(TEXT("Choosing the Original AI also counts for them"),
        URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(World) == ERedFactionAIPipeline::Original);

    // Sixteen bots: every one with a character of its own, all equally tough.
    TSet<FString> Names;
    for (int32 Index = 0; Index < 16; ++Index)
    {
        const FTransform Where(FVector(-1500 + 200 * Index, 0, 96));
        auto* Bot = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(ARedFactionBrowserCharacter::StaticClass(), Where);
        Bot->RequestedCharacterIndex = ARedFactionBrowserCharacter::PickUnusedMultiplayerCharacter(World);
        Bot->ConfigureFreePlayBot();
        Bot->SetMultiplayerRules(true);
        UGameplayStatics::FinishSpawningActor(Bot, Where);
        if (!Bot->bCharacterVisualLoaded) { TestTrue(TEXT("The character loads"), Bot->RefreshRedFactionVisual(true)); }
        TestEqual(Bot->LoadedCharacterName + TEXT(" has the life of a match player"), Bot->MaximumLife, 100.0f);
        Names.Add(Bot->LoadedCharacterName);
    }
    return TestEqual(TEXT("No two bots look alike"), Names.Num(), 16);
}
#endif
