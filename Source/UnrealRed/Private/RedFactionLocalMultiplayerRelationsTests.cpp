#include "RedFactionAIController.h"
#include "RedFactionAIShotPlan.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/TaskGraphInterfaces.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerRelationsRuntimeTest,
    "UnrealRed.Multiplayer.Local.AI.DeathmatchRelationsRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLocalMultiplayerRelationsRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot, Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("DeathmatchRelationsRuntime requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    struct FScopedRelationsWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedRelationsWorld()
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
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("The relations fixture could not initialize its selected installation.") : Error);
        return false;
    }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    World->TimeSeconds = 100.0;
    auto* State = World->SpawnActor<ARedFactionMultiplayerGameState>();
    if (!TestNotNull(TEXT("The encounter owns actual multiplayer game state"), State)) { return false; }
    World->SetGameState(State);
    State->SetLocalMultiplayerSession(true);
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);

    // Retain the production content and collision owner used by physical and
    // piercing shot admission. The encounter is placed beyond its world bounds
    // so that only the deliberately positioned participants affect these rays.
    auto* Level = World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
        ARedFactionImportedLevelActor::StaticClass(), FTransform::Identity);
    if (!TestNotNull(TEXT("The stock multiplayer level owner spawns"), Level)) { return false; }
    Level->VirtualLevelFileName = TEXT("dm01.rfl");
    Level->RoomIndex = INDEX_NONE;
    Level->bImportOnBeginPlay = false;
    Level->bCreateCollision = true;
    Level->bBuildNavMeshOnImport = false;
    Level->FinishSpawning(FTransform::Identity);
    if (!TestTrue(TEXT("The selected-install multiplayer map imports"), Level->ImportNow(Error)))
    {
        AddError(Error);
        return false;
    }
    const double CollisionDeadline = FPlatformTime::Seconds() + 10.0;
    while (!Level->IsImportedLevelReadyForNetworkGameplay() && FPlatformTime::Seconds() < CollisionDeadline)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        FPlatformProcess::SleepNoStats(0.001f);
    }
    if (!TestTrue(TEXT("The real map completes its collision publication"), Level->IsImportedLevelReadyForNetworkGameplay()))
    {
        return false;
    }

    FRedFactionLocalMultiplayerMatchState Match; Match.RoundSequence = 1; Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
    State->SetLocalMultiplayerMatchState(Match);

    const auto SpawnBot = [&](const FVector& Location, ARedFactionAIController*& OutController)
        -> ARedFactionBrowserCharacter*
    {
        const FTransform Transform(FRotator::ZeroRotator, Location);
        auto* Body = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
            ARedFactionBrowserCharacter::StaticClass(), Transform);
        if (!Body) { return nullptr; }
        Body->RequestedCharacterIndex = 0;
        Body->bUseRandomMultiplayerCharacter = false;
        Body->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
        Body->AutoPossessAI = EAutoPossessAI::Disabled;
        Body->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Easy);
        Body->SetMultiplayerRules(true);
        Body->FinishSpawning(Transform);
        if (!Body->RefreshRedFactionVisual() || !Body->ResetForMultiplayerRespawn(Error)) { return nullptr; }
        OutController = World->SpawnActor<ARedFactionAIController>();
        if (!OutController) { return nullptr; }
        auto* Player = World->SpawnActor<ARedFactionMultiplayerPlayerState>();
        if (!Player) { return nullptr; }
        Player->SetIsABot(true);
        Player->EnsureSessionPlayerIdentity();
        OutController->PlayerState = Player;
        OutController->Possess(Body);
        OutController->DispatchBeginPlay();
        OutController->SetActorTickEnabled(false);
        // No fixture tick may introduce sight/hearing evidence. Only normal
        // damage admission below is allowed to create the first observation.
        OutController->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
        OutController->AIPerceptionComponent->SetSenseEnabled(UAISense_Hearing::StaticClass(), false);
        Body->PreviewEnemyLevelActor = Level;
        Body->CurrentArmor = 0.0f;
        Body->SetActorTickEnabled(false);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
        Body->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Body->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
        return Body;
    };
    const FVector EncounterOrigin(30000, 0, 2000);
    ARedFactionAIController *ShooterController = nullptr, *TargetController = nullptr, *OtherController = nullptr;
    auto* Shooter = SpawnBot(EncounterOrigin, ShooterController);
    auto* Target = SpawnBot(EncounterOrigin + FVector(-1000, 0, 0), TargetController);
    auto* Other = SpawnBot(EncounterOrigin + FVector(0, 5000, 0), OtherController);
    if (!TestNotNull(TEXT("The defending bot has its stock initialized body"), Shooter) ||
        !TestNotNull(TEXT("The attacking bot has its stock initialized body"), Target) ||
        !TestNotNull(TEXT("The third opponent has its stock initialized body"), Other))
    {
        AddError(Error);
        return false;
    }
    World->TimeSeconds += 5.0; // Let the normal respawn protection deadline pass.
    auto* PerceptionSystem = UAIPerceptionSystem::GetCurrent(World);
    if (!TestNotNull(TEXT("Damage delivery uses UE's actual perception system"), PerceptionSystem)) { return false; }
    PerceptionSystem->Tick(0.01f);
    TestFalse(TEXT("A bot attacker is not a human player-controlled pawn"), Target->IsPlayerControlled());
    TestTrue(TEXT("Two living Deathmatch bots are current opponents"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    APlayerState* RemovedPlayer = Target->GetPlayerState();
    State->RemovePlayerState(RemovedPlayer);
    TestEqual(TEXT("Roster retirement can precede controller body cleanup"), TargetController->GetPawn().Get(), static_cast<APawn*>(Target));
    TestFalse(TEXT("A still-possessed disconnected bot cannot remain a combat target"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    TestFalse(TEXT("A still-possessed disconnected observer cannot claim opponents"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Target, Shooter));
    State->AddPlayerState(RemovedPlayer);
    TestTrue(TEXT("Registered living participants recover their relationship"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Intermission;
    State->SetLocalMultiplayerMatchState(Match);
    TestFalse(TEXT("Round intermission retires the combat opponent relationship"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
    State->SetLocalMultiplayerMatchState(Match);
    TestTrue(TEXT("The same registered bodies are opponents when gameplay resumes"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    TestNull(TEXT("The unobserved behind-the-bot attacker is not known before damage"),
        ShooterController->ResolveUnrealCombatTarget(4200));
    const FVector DamageObservation = Target->GetActorLocation();
    const float BeforeDamageLife = Shooter->GetCombatHealthFraction();
    if (!TestTrue(TEXT("A public decoded bot hit applies normal nonfatal damage"),
        Shooter->ApplyDecodedWeaponDamage(10.0f, TEXT("energy"), Target, Error)))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("The public hit changes the defending bot's actual life"), Shooter->GetCombatHealthFraction() < BeforeDamageLife);
    // ReportDamageEvent queues a sense event; ticking the real system dispatches
    // it to the controller. No test-created FAIStimulus supplies this evidence.
    PerceptionSystem->Tick(0.01f);
    FVector Remembered;
    float Age = 0.0f;
    TestTrue(TEXT("An unseen bot's damage creates its damage-time position memory"),
        ShooterController->GetUnrealLastKnownTargetLocation(Target, Remembered, Age) &&
        Remembered.Equals(DamageObservation, 0.01));
    const auto* DamageMemory = ShooterController->ThreatMemoryByPawn.Find(Target);
    TestTrue(TEXT("The real damage sense records threat strength and recent-fire time"),
        DamageMemory && DamageMemory->AccumulatedDamage > 0.0f && DamageMemory->LastDamageTimeSeconds >= World->GetTimeSeconds() - 0.01);
    TestTrue(TEXT("Bot damage also reaches the character's defensive recent-fire clock"),
        Shooter->PreviewEnemyTargetLastDamageTimeSeconds >= World->GetTimeSeconds() - 0.01);
    TestFalse(TEXT("Damage evidence is not permission to shoot an unseen opponent"),
        ShooterController->HasUnrealLineOfSightTo(Target));
    TestFalse(TEXT("A surprise bot hit cannot bypass Easy's reaction gate"),
        ShooterController->HasLocalMultiplayerReactionElapsed(Target));
    Target->SetActorLocation(EncounterOrigin + FVector(-7000, 3000, 0), false, nullptr, ETeleportType::TeleportPhysics);
    World->TimeSeconds += FRedFactionMultiplayerBotSkillProfile::ForSkill(ERedFactionMultiplayerBotSkill::Easy).ReactionSeconds + 0.01;
    PerceptionSystem->Tick(0.01f);
    TestTrue(TEXT("The real damage observation opens the reaction gate at its deadline"),
        ShooterController->HasLocalMultiplayerReactionElapsed(Target));
    TestEqual(TEXT("Remembered selection uses damage-time range, not the silently relocated live position"),
        ShooterController->ResolveUnrealCombatTarget(4200), static_cast<APawn*>(Target));
    TestTrue(TEXT("Silent movement after a hit does not rewrite the damage observation"),
        ShooterController->GetUnrealLastKnownTargetLocation(Target, Remembered, Age) &&
        Remembered.Equals(DamageObservation, 0.01));

    // Retained bodies may still cause ordinary damage, but cannot supply a new
    // living participant identity or renew a retired bot's threat observation.
    ShooterController->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    ShooterController->AIPerceptionComponent->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    ShooterController->AIPerceptionComponent->SetSenseEnabled(UAISense_Hearing::StaticClass(), false);
    TargetController->UnPossess();
    Shooter->PreviewEnemyTargetLastDamageTimeSeconds = -1.0;
    TestFalse(TEXT("An unpossessed body is no longer a Deathmatch opponent"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Target));
    TestTrue(TEXT("The retired-source control still goes through actual damage admission"),
        Shooter->ApplyDecodedWeaponDamage(1.0f, TEXT("energy"), Target, Error));
    PerceptionSystem->Tick(0.01f);
    TestFalse(TEXT("Retired source damage cannot create fresh target memory"),
        ShooterController->GetUnrealLastKnownTargetLocation(Target, Remembered, Age));
    TestEqual(TEXT("Retired source damage cannot renew the defensive attacker clock"),
        Shooter->PreviewEnemyTargetLastDamageTimeSeconds, -1.0);
    TargetController->Possess(Target);

    const auto SelectStockWeapon = [&](const TCHAR* Name, FRedFactionWeaponRuntimeProfile& OutProfile)
    {
        if (!Shooter->AcquireWeaponInternal(Name, FString(), FString(), 100, false, false, Error)) { return false; }
        const int32 Index = Shooter->FindOwnedWeaponIndexByName(Name);
        if (Index == INDEX_NONE || !Shooter->EquipOwnedWeaponByIndex(Index, false, Error)) { return false; }
        Shooter->GetEquippedWeaponRuntimeProfile(false, OutProfile);
        return true;
    };
    FRedFactionWeaponRuntimeProfile Rocket;
    if (!TestTrue(TEXT("Blast admission reads the selected installation's actual rocket profile"),
        SelectStockWeapon(TEXT("Rocket Launcher"), Rocket)))
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("The stock rocket has a finite positive splash radius"),
        FMath::IsFinite(Rocket.Radius) && Rocket.Radius > 100.0f)) { return false; }
    const float BlastDistance = FMath::Max(2000.0f, Rocket.Radius * 4.0f + 500.0f);
    Target->SetActorLocation(EncounterOrigin + FVector(BlastDistance, 0, 0));
    const FVector BlastAim = Target->GetActorLocation() + FVector(0, 0, 46);
    Other->SetActorLocation(Target->GetActorLocation() + FVector(0, Rocket.Radius * 0.55f, 0));
    TestFalse(TEXT("An off-axis Deathmatch opponent inside the blast does not become a protected squadmate"),
        Shooter->IsAltAIWeaponActionObstructed(Target, BlastAim, Rocket, false));
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::TeamDeathmatch);
    TestFalse(TEXT("Deathmatch opponent classification is closed outside the implemented mode"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Other));
    auto* ShooterState = Shooter->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    auto* OtherState = Other->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!TestTrue(TEXT("Both bots own multiplayer identities"), ShooterState && OtherState)) { return false; }
    TestFalse(TEXT("Bots without a team are not squad mates"), Shooter->IsAltAISquadMate(Other));
    ShooterState->SetRedFactionTeam(0);
    OtherState->SetRedFactionTeam(1);
    TestFalse(TEXT("Bots on different teams are not squad mates"), Shooter->IsAltAISquadMate(Other));
    OtherState->SetRedFactionTeam(0);
    TestTrue(TEXT("Bots on the same team are squad mates"), Shooter->IsAltAISquadMate(Other));
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);
    TestFalse(TEXT("Deathmatch has no squad mates"), Shooter->IsAltAISquadMate(Other));
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::TeamDeathmatch);
    ShooterState->SetRedFactionTeam(INDEX_NONE);
    OtherState->SetRedFactionTeam(INDEX_NONE);
    TestTrue(TEXT("A non-Deathmatch session retains the conservative blast guard"),
        Shooter->IsAltAIWeaponActionObstructed(Target, BlastAim, Rocket, false));
    State->SetRetailHUDMode(ERedFactionMultiplayerHUDMode::Deathmatch);
    Shooter->bLocalMultiplayerBot = false;
    TestTrue(TEXT("An ordinary preview shooter retains its existing squad blast policy"),
        Shooter->IsAltAIWeaponActionObstructed(Target, BlastAim, Rocket, false));
    Shooter->bLocalMultiplayerBot = true;
    OtherController->UnPossess();
    TestTrue(TEXT("Unowned preview bodies cannot claim a living Deathmatch-opponent exception"),
        Shooter->IsAltAIWeaponActionObstructed(Target, BlastAim, Rocket, false));
    OtherController->Possess(Other);
    TestTrue(TEXT("Self splash remains unsafe even during Deathmatch"), Shooter->IsAltAIWeaponActionObstructed(
        Target, EncounterOrigin + FVector(100, 0, 46), Rocket, false));

    // Use the actual zero-spread retail rail profile so that the complete
    // cached contact chain reaches a selected bot and then another opponent.
    FRedFactionWeaponRuntimeProfile Rail;
    if (!TestTrue(TEXT("Piercing admission reads the actual selected-install rail profile"),
        SelectStockWeapon(TEXT("rail_gun"), Rail)))
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("The stock rail profile supplies deterministic penetration"),
        Rail.bPiercing && Rail.PiercingPower > 0.0f && Rail.AISpreadDegrees == 0.0f && Rail.bUseMultiplayerRules))
    {
        return false;
    }
    Target->SetActorLocation(EncounterOrigin + FVector(2000, 0, 0));
    const FVector RailOrigin = Shooter->ResolveAltAIWeaponFireOrigin(Rail, false);
    const FVector RailAim = Target->GetActorLocation() + FVector(0, 0, 46);
    const FVector RailDirection = (RailAim - RailOrigin).GetSafeNormal();
    Other->SetActorLocation(RailOrigin + RailDirection * 2600.0f - FVector(0, 0, 46));
    FCollisionQueryParams ShotQuery(SCENE_QUERY_STAT(RedFactionDeathmatchRelations), true, Shooter);
    TArray<FRedFactionPiercingContact> Contacts;
    TestTrue(TEXT("The production trace resolves a real multiplayer penetration chain"),
        RedFactionWeaponTrace::TracePiercingShot(World, Level, RailOrigin, RailDirection, 20000.0f, Rail, ShotQuery, Contacts));
    const bool bHasTarget = Contacts.ContainsByPredicate([&](const FRedFactionPiercingContact& Contact)
        { return Contact.HitCharacter == Target; });
    const bool bHasOther = Contacts.ContainsByPredicate([&](const FRedFactionPiercingContact& Contact)
        { return Contact.HitCharacter == Other; });
    if (!TestTrue(TEXT("The real contacts include both the selected and nonselected bot"), bHasTarget && bHasOther))
    {
        return false;
    }
    FRedFactionAltAIShotPlan Plan;
    TestTrue(TEXT("A nonselected Deathmatch opponent does not veto the cached rail shot"),
        Shooter->TryPrepareAltAIWeaponShotPlan(Target, RailAim, FVector::ZeroVector, Rail, false, Plan));
    TestTrue(TEXT("Accepted admission retains the nonselected opponent's actual contact"),
        Plan.Shots.ContainsByPredicate([&](const FRedFactionAltAIPlannedShot& Shot)
        {
            return Shot.PiercingContacts.ContainsByPredicate([&](const FRedFactionPiercingContact& Contact)
                { return Contact.HitCharacter == Other; });
        }));
    State->SetLocalMultiplayerSession(false);
    TestFalse(TEXT("Leaving the LAN session immediately closes its combat exception"),
        RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(Shooter, Other));
    TestFalse(TEXT("Outside LAN Deathmatch the same secondary preview contact remains protected"),
        Shooter->TryPrepareAltAIWeaponShotPlan(Target, RailAim, FVector::ZeroVector, Rail, false, Plan));
    TestTrue(TEXT("Rejected secondary contacts do not expose an executable partial plan"), Plan.Shots.IsEmpty());
    State->SetLocalMultiplayerSession(true);
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Intermission;
    Match.IntermissionEndServerWorldTimeSeconds = World->GetTimeSeconds()+10;
    State->SetLocalMultiplayerMatchState(Match);
    const auto& Snapshot = State->GetSessionSnapshot();
    auto* ShooterPlayer = ShooterController->GetPlayerState<ARedFactionMultiplayerPlayerState>();
    TestTrue(TEXT("Content acknowledgement remains possible during intermission"),
        State->TryAcknowledgePlayerLevelReady(ShooterPlayer,Level,Snapshot.SessionRevision,
            Snapshot.LevelIdentity.Generation,Snapshot.LevelIdentity.ContentByteCount,Snapshot.LevelIdentity.ContentHash));
    TestTrue(TEXT("Content readiness is independent from match permission"),
        State->IsPlayerReadyForImportedLevel(ShooterPlayer,Level,Snapshot.LevelIdentity.Generation));
    TestFalse(TEXT("A ready player cannot mutate during intermission"),
        State->CanPlayerMutateImportedLevel(ShooterPlayer,Level,Snapshot.LevelIdentity.Generation));
    const float FrozenLife = Shooter->CurrentLife;
    TestFalse(TEXT("Direct authority damage cannot mutate final results"),Shooter->ApplyDecodedWeaponDamage(10,TEXT("energy"),Target,Error));
    TestEqual(TEXT("Rejected intermission damage retains life"),Shooter->CurrentLife,FrozenLife);
    const int32 FrozenAmmo = Shooter->OwnedWeapons[Shooter->EquippedWeaponIndex].LoadedAmmo;
    TestTrue(TEXT("The intermission fire control has real loaded ammunition"),FrozenAmmo>0);
    TestFalse(TEXT("Direct authority fire cost is rejected between rounds"),Shooter->ConsumeEquippedWeaponFireCost(false,nullptr,Error));
    TestEqual(TEXT("Rejected intermission fire retains ammo"),Shooter->OwnedWeapons[Shooter->EquippedWeaponIndex].LoadedAmmo,FrozenAmmo);
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
    Match.IntermissionEndServerWorldTimeSeconds = 0;
    State->SetLocalMultiplayerMatchState(Match);
    TestTrue(TEXT("The same acknowledged identity regains permission on play admission"),
        State->CanPlayerMutateImportedLevel(ShooterPlayer,Level,Snapshot.LevelIdentity.Generation));
    return !HasAnyErrors();
}
#endif
