#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCombatMath.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerState.h"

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
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "ProceduralMeshComponent.h"

namespace
{
    struct FLocalMultiplayerAIWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        bool Initialize()
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            if (!World) { return false; }
            World->CreateAISystem();
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            World->TimeSeconds = 100.0;
            auto* State = World->SpawnActor<ARedFactionMultiplayerGameState>();
            if (!State) { return false; }
            World->SetGameState(State);
            State->SetLocalMultiplayerSession(true);
            State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);
            FRedFactionLocalMultiplayerMatchState Match; Match.RoundSequence = 1; Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
            State->SetLocalMultiplayerMatchState(Match);
            return true;
        }
        UBoxComponent* Box(const FVector& Location, const FVector& Extent)
        {
            AActor* Actor = World->SpawnActor<AActor>();
            auto* Shape = NewObject<UBoxComponent>(Actor);
            Actor->SetRootComponent(Shape);
            Actor->AddInstanceComponent(Shape);
            Shape->SetBoxExtent(Extent);
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Shape->SetCollisionResponseToAllChannels(ECR_Block);
            Shape->SetCanEverAffectNavigation(false);
            Shape->RegisterComponent();
            Actor->SetActorLocation(Location);
            return Shape;
        }
        UNavigationSystemV1* Navigation()
        {
            auto* Floor = World->SpawnActor<AActor>();
            auto* Mesh = NewObject<UStaticMeshComponent>(Floor);
            Floor->SetRootComponent(Mesh);
            Floor->AddInstanceComponent(Mesh);
            Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
            if (!Mesh->GetStaticMesh()) { return nullptr; }
            Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Mesh->SetCollisionResponseToAllChannels(ECR_Block);
            Mesh->SetMobility(EComponentMobility::Static);
            Mesh->SetWorldTransform(FTransform(FQuat::Identity,FVector(0,0,-10),FVector(44,44,0.2)));
            Mesh->RegisterComponent();
            auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            auto* Extent = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(Extent);
            Extent->SetupAttachment(Bounds->GetRootComponent());
            Extent->SetBoxExtent(FVector(2400,2400,500));
            Extent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Extent->SetCanEverAffectNavigation(false);
            Extent->RegisterComponent();
            FNavigationSystem::AddNavigationSystemToWorld(*World,FNavigationSystemRunMode::GameMode);
            auto* Nav = UNavigationSystemV1::GetCurrent(World);
            if (!Nav) { return nullptr; }
            Nav->OnNavigationBoundsUpdated(Bounds);
            auto* Data = Nav->GetDefaultNavDataInstance(FNavigationSystem::Create);
            if (!Data || !Data->SupportsRuntimeGeneration()) { return nullptr; }
            Nav->ReleaseInitialBuildingLock();
            Nav->Build();
            Data->EnsureBuildCompletion();
            return Nav;
        }
        ~FLocalMultiplayerAIWorld()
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
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerAIBehaviorTest,
    "UnrealRed.Multiplayer.Local.AI.ParticipationReactionAndCover",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLocalMultiplayerAIBehaviorTest::RunTest(const FString& Parameters)
{
    FLocalMultiplayerAIWorld Fixture;
    if (!TestTrue(TEXT("The local AI world initializes"),Fixture.Initialize())) { return false; }
    auto* Shooter = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Human = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Opponent = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    auto* HumanController = Fixture.World->SpawnActor<APlayerController>();
    auto* OpponentController = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!Shooter || !Human || !Opponent || !Controller || !HumanController || !OpponentController)
    { AddError(TEXT("Local AI actors failed to spawn.")); return false; }
    for (auto* Body : {Shooter,Human,Opponent})
    {
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100;
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Body->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Body->SetActorTickEnabled(false);
    }
    Shooter->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    Shooter->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Normal);
    Opponent->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    Opponent->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Normal);
    Shooter->SetActorLocation(FVector(0,0,96));
    Human->SetActorLocation(FVector(1000,0,96));
    Opponent->SetActorLocation(FVector(1200,300,96));
    Controller->PlayerState = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    Controller->PlayerState->SetIsABot(true);
    HumanController->PlayerState = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    OpponentController->PlayerState = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    OpponentController->PlayerState->SetIsABot(true);
    Controller->Possess(Shooter);
    HumanController->Possess(Human);
    OpponentController->Possess(Opponent);
    for (auto* AI : {Controller,OpponentController}) { AI->DispatchBeginPlay(); }
    TestTrue(TEXT("A configured LAN bot admits a currently possessed human"),Controller->IsEligibleUnrealCombatTarget(Human));
    TestTrue(TEXT("A configured LAN bot admits a currently possessed opponent bot"),Controller->IsEligibleUnrealCombatTarget(Opponent));
    TestFalse(TEXT("A LAN bot never targets itself"),Controller->IsEligibleUnrealCombatTarget(Shooter));
    TestNull(TEXT("Enumerating participants never reveals an unseen live position"),Controller->ResolveUnrealCombatTarget(4200));
    auto* Perception = Controller->AIPerceptionComponent.Get();
    const auto Sense = [&](APawn* Target,const UAISense& SenseType,FAIStimulus::FResult Result)
    {
        Perception->RegisterStimulus(Target,FAIStimulus(SenseType,1.0f,
            Target->GetActorLocation(),Shooter->GetActorLocation(),Result));
        Perception->ProcessStimuli();
    };
    for (const auto Skill : {ERedFactionMultiplayerBotSkill::Easy,
            ERedFactionMultiplayerBotSkill::Normal,ERedFactionMultiplayerBotSkill::Hard})
    {
        Shooter->ConfigureLocalMultiplayerBotSkill(Skill);
        Fixture.World->TimeSeconds += 10;
        Sense(Human,*GetDefault<UAISense_Sight>(),FAIStimulus::SensingSucceeded);
        const float Delay = FRedFactionMultiplayerBotSkillProfile::ForSkill(Skill).ReactionSeconds;
        TestNull(TEXT("Fresh sight cannot bypass the selected acquisition delay"),Controller->ResolveUnrealCombatTarget(4200));
        Fixture.World->TimeSeconds += Delay-0.01;
        TestFalse(TEXT("The firing gate remains closed before the same reaction deadline"),Controller->HasLocalMultiplayerReactionElapsed(Human));
        Fixture.World->TimeSeconds += 0.02;
        TestEqual(TEXT("Legitimate sight becomes selectable after the selected reaction delay"),
            Controller->ResolveUnrealCombatTarget(4200),static_cast<APawn*>(Human));
    }
    // Multiplayer bots follow the selected AI backend (docs/original_multiplayer_bots.md).
    Shooter->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestEqual(TEXT("A LAN bot follows a selected Original backend"),Shooter->GetAIPipeline(),ERedFactionAIPipeline::Original);
    Shooter->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    TestEqual(TEXT("A LAN bot returns to the selected Unreal backend"),Shooter->GetAIPipeline(),ERedFactionAIPipeline::Unreal);
    TestEqual(TEXT("The possessed bot controller keeps its advanced perception"),Controller->GetAIPipeline(),ERedFactionAIPipeline::Unreal);
    HumanController->UnPossess();
    TestFalse(TEXT("A retained human PlayerState is not a current combat body"),Controller->IsEligibleUnrealCombatTarget(Human));
    TestNull(TEXT("Retiring the only observed target clears selection"),Controller->ResolveUnrealCombatTarget(4200));
    Sense(Opponent,*GetDefault<UAISense_Sight>(),FAIStimulus::SensingSucceeded);
    Fixture.World->TimeSeconds += 1;
    TestEqual(TEXT("A non-player-controller bot is found through genuine perception"),
        Controller->ResolveUnrealCombatTarget(4200),static_cast<APawn*>(Opponent));
    const FVector LastSeen = Opponent->GetActorLocation();
    Sense(Opponent,*GetDefault<UAISense_Sight>(),FAIStimulus::SensingFailed);
    Opponent->SetActorLocation(FVector(-1700,1400,96));
    FVector Remembered; float Age = 0;
    TestTrue(TEXT("Lost bot sight retains only the last observed location"),
        Controller->GetUnrealLastKnownTargetLocation(Opponent,Remembered,Age) && Remembered.Equals(LastSeen,0));
    TestFalse(TEXT("A remembered bot is not permission to fire through a wall"),Controller->HasUnrealLineOfSightTo(Opponent));
    TestEqual(TEXT("A bot's finite memory remains selectable without live tracking"),
        Controller->ResolveUnrealCombatTarget(4200),static_cast<APawn*>(Opponent));
    OpponentController->UnPossess();
    TestFalse(TEXT("Bot retirement rejects the old body despite its retained PlayerState"),Controller->IsEligibleUnrealCombatTarget(Opponent));
    TestNull(TEXT("Bot retirement clears the remembered selection"),Controller->ResolveUnrealCombatTarget(4200));

    if (!TestNotNull(TEXT("LAN cover uses real streamed-navigation-compatible data"),Fixture.Navigation())) { return false; }
    FRedFactionAltAICombatContext Context;
    Context.bHasTarget = Context.bHasLineOfSight = Context.bUnderRecentFire = true;
    Context.HealthFraction = 0.5f;
    Context.DistanceToTargetCentimeters = 1000;
    Context.PreferredRangeCentimeters = 700;
    Context.MinimumRangeCentimeters = 100;
    Context.FireRangeCentimeters = 1800;
    Context.CoverHealthFractionThreshold = FRedFactionMultiplayerBotSkillProfile::ForSkill(
        ERedFactionMultiplayerBotSkill::Easy).CoverHealthFractionThreshold;
    TestFalse(TEXT("Easy does not trigger the hard defensive-health threshold"),
        FRedFactionAltAICombatDecision::Evaluate(Context).Intent == ERedFactionAltAITacticalIntent::TakeCover);
    Context.CoverHealthFractionThreshold = FRedFactionMultiplayerBotSkillProfile::ForSkill(
        ERedFactionMultiplayerBotSkill::Hard).CoverHealthFractionThreshold;
    const auto Decision = FRedFactionAltAICombatDecision::Evaluate(Context);
    TestEqual(TEXT("Hard actively seeks cover at its higher health threshold"),Decision.Intent,ERedFactionAltAITacticalIntent::TakeCover);
    FVector Destination;
    const FVector ThreatEye(1000,0,160);
    TestFalse(TEXT("An open floor cannot manufacture protective cover"),Controller->FindUnrealTacticalLocation(ThreatEye,nullptr,Decision,Destination));
    Fixture.Box(FVector(500,0,140),FVector(20,300,140));
    TestTrue(TEXT("The LAN bot finds a reachable evasive destination behind real geometry"),
        Controller->FindUnrealTacticalLocation(ThreatEye,nullptr,Decision,Destination));
    TestTrue(TEXT("The selected endpoint actually occludes the bot's chest and eyes"),
        Controller->IsUnrealTacticalCover(Destination,ThreatEye,nullptr));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerBotSkillFireTest,
    "UnrealRed.Multiplayer.Local.AI.SkillFireRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLocalMultiplayerBotSkillFireTest::RunTest(const FString& Parameters)
{
    FLocalMultiplayerAIWorld Fixture;
    if (!TestTrue(TEXT("The stock-weapon skill fixture initializes"),Fixture.Initialize())) { return false; }
    FString InstallRoot,Error;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!FParse::Value(FCommandLine::Get(),TEXT("RFInstallDir="),InstallRoot) || !Install ||
        !Install->SetRuntimeInstallRootOverride(InstallRoot,Error))
    { AddError(TEXT("SkillFireRuntime requires the selected Red Faction installation.")); return false; }
    auto* Shooter = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    auto* Player = Fixture.World->SpawnActor<APlayerController>();
    if (!Shooter || !Target || !Controller || !Player) { AddError(TEXT("Skill fire actors failed to spawn.")); return false; }
    for (auto* Body : {Shooter,Target})
    {
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 10000;
        Body->CurrentArmor = 0;
        Body->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        Body->SetActorTickEnabled(false);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    }
    Shooter->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    Shooter->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Easy);
    Shooter->SetMultiplayerRules(true);
    Shooter->SetActorLocation(FVector(0,0,96));
    Target->SetActorLocation(FVector(2000,0,96));
    Controller->PlayerState = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    Controller->PlayerState->SetIsABot(true);
    Player->PlayerState = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    Controller->Possess(Shooter); Player->Possess(Target); Controller->DispatchBeginPlay();
    if (!Shooter->AcquireWeaponInternal(TEXT("Assault Rifle"),FString(),FString(),100,false,false,Error))
    { AddError(Error); return false; }
    const int32 WeaponIndex = Shooter->FindOwnedWeaponIndexByName(TEXT("Assault Rifle"));
    if (WeaponIndex == INDEX_NONE) { AddError(TEXT("Stock rifle grant did not produce its inventory entry.")); return false; }
    Shooter->EquippedWeaponIndex = WeaponIndex;
    Shooter->EquippedWeaponName = Shooter->OwnedWeapons[WeaponIndex].WeaponName;
    Shooter->EquippedWeaponResolvedMeshFileName.Reset();
    Shooter->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
    Shooter->EquippedWeaponBindTransforms.Reset(); Shooter->EquippedWeaponCurrentTransforms.Reset();
    Shooter->EquippedWeaponMeshComponent->ClearAllMeshSections();
    FRedFactionWeaponRuntimeProfile Baseline;
    Shooter->GetEquippedWeaponRuntimeProfile(false,Baseline);
    const auto Prime = [&](const ERedFactionMultiplayerBotSkill Skill)
    {
        Shooter->ConfigureLocalMultiplayerBotSkill(Skill);
        Controller->AIPerceptionComponent->RegisterStimulus(Target,FAIStimulus(*GetDefault<UAISense_Sight>(),1,
            Target->GetActorLocation(),Shooter->GetActorLocation()));
        Controller->AIPerceptionComponent->ProcessStimuli();
        Shooter->UpdatePreviewEnemyCombatTarget(Target,Target->GetActorLocation()+FVector(0,0,46),
            ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
        Shooter->bPreviewEnemyWeaponReady = Shooter->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
        Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
        Shooter->PreviewEnemyCombatWeaponThinkSeconds = Shooter->PreviewEnemyCombatTargetThinkSeconds = 1000;
        Shooter->PreviewEnemyCombatStrafeSeconds = Shooter->PreviewEnemyRetargetSeconds = 1000;
        Shooter->PreviewEnemyInterestRetargetSeconds = Shooter->PreviewEnemyActionThinkSeconds = 1000;
        Shooter->NextPrimaryFireAllowedTimeSeconds = 0; Shooter->NextAltFireAllowedTimeSeconds = 1000;
        Shooter->DamageFlinchActionLockSeconds = 0;
        Shooter->SetActorRotation(FRotator::ZeroRotator);
        Shooter->bPreviewEnemyWeaponBurstActive = true;
        Shooter->bPreviewEnemyWeaponBurstAltMode = false;
        Shooter->PreviewEnemyBurstRoundsRemaining = 1;
        Shooter->ActivePreviewEnemyBurstWeaponName = Shooter->EquippedWeaponName;

    };
    Prime(ERedFactionMultiplayerBotSkill::Easy);
    const int32 Ammo = Shooter->OwnedWeapons[WeaponIndex].LoadedAmmo;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("Actual bot fire cannot consume ammo during its reaction delay"),Shooter->OwnedWeapons[WeaponIndex].LoadedAmmo,Ammo);
    Fixture.World->TimeSeconds += 1;
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("After reaction, the actual stock fire path consumes precisely its authored cost"),
        Shooter->OwnedWeapons[WeaponIndex].LoadedAmmo,Ammo-Baseline.PrimaryAmmoCost);
    const float EasyPause = Shooter->PreviewEnemyCombatFireThinkSeconds;
    TestTrue(TEXT("Easy applies its slower cadence to the actual post-burst timer"),
        EasyPause >= FMath::Max(Baseline.PrimaryCooldownSeconds*0.85f,0.18f)*1.75f-KINDA_SMALL_NUMBER);
    FRedFactionWeaponRuntimeProfile After;
    Shooter->GetEquippedWeaponRuntimeProfile(false,After);
    TestTrue(TEXT("Difficulty preserves stock weapon damage, ammunition cost and authored base spread"),
        After.Damage == Baseline.Damage && After.PrimaryAmmoCost == Baseline.PrimaryAmmoCost &&
        After.AISpreadDegrees == Baseline.AISpreadDegrees);
    Prime(ERedFactionMultiplayerBotSkill::Hard);
    const float HardDelay = FRedFactionMultiplayerBotSkillProfile::ForSkill(ERedFactionMultiplayerBotSkill::Hard).ReactionSeconds;
    Fixture.World->TimeSeconds += HardDelay+0.01;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestEqual(TEXT("Hard's shorter reaction delay reaches actual stock firing"),
        Shooter->OwnedWeapons[WeaponIndex].LoadedAmmo,Ammo-2*Baseline.PrimaryAmmoCost);
    TestTrue(TEXT("Hard's actual post-burst timer keeps the ordinary cadence ceiling"),
        Shooter->PreviewEnemyCombatFireThinkSeconds <= FMath::Max(Baseline.PrimaryCooldownSeconds*1.75f+0.24f,0.42f)+KINDA_SMALL_NUMBER);
    return !HasAnyErrors();
}
#endif
