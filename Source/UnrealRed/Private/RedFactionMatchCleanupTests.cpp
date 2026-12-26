#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionCasingLitter.h"
#include "RedFactionClutterDebrisActor.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"

namespace
{
    struct FRedFactionLitterWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        bool Initialize(FString& OutError)
        {
            FString InstallRoot;
            if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
            {
                OutError = TEXT("Match cleanup tests require -RFInstallDir=<selected Red Faction installation>.");
                return false;
            }
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FString::Printf(
                TEXT("rf_litter_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
            World = Instance->GetWorld();
            auto* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            return World && Install && Install->SetRuntimeInstallRootOverride(InstallRoot, OutError);
        }

        void Tick(const float Seconds)
        {
            for (float Elapsed = 0.0f; Elapsed < Seconds; Elapsed += 0.05f)
            {
                ++GFrameCounter;
                // Level collision cooks asynchronously and lands on this thread.
                FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
                World->Tick(LEVELTICK_All, 0.05f);
                FPlatformProcess::SleepNoStats(0.001f);
            }
        }

        ~FRedFactionLitterWorld()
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

    // An offline match on dm02 that has started playing.
    APlayerController* StartMatch(FAutomationTestBase& Test, FRedFactionLitterWorld& Fixture, const int32 BotCount)
    {
        FString Error;
        if (!Fixture.Initialize(Error)) { Test.AddError(Error); return nullptr; }
        Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
        FRedFactionLocalMultiplayerHostOptions Options;
        Options.LogicalLevelFileName = TEXT("dm02.rfl");
        Options.bOfflinePractice = true;
        Options.BotCount = BotCount;
        Options.TimeLimitMinutes = 20;
        if (!Fixture.Instance->GetSubsystem<URedFactionLocalMultiplayerSubsystem>()->HostGame(Options, Error)) { Test.AddError(Error); return nullptr; }
        FURL URL(nullptr, TEXT("/Engine/Maps/Entry"), TRAVEL_Absolute);
        URL.AddOption(TEXT("RFLocalMultiplayer=1"));
        URL.AddOption(TEXT("game=/Script/UnrealRed.RedFactionBrowserGameMode"));
        Fixture.World->SetGameMode(URL);
        Fixture.World->InitializeActorsForPlay(URL);
        Fixture.World->BeginPlay();
        AGameModeBase* Mode = Fixture.World->GetAuthGameMode();
        APlayerController* Player = Mode->Login(nullptr, ROLE_SimulatedProxy, FString(), TEXT("?Name=Player"), FUniqueNetIdRepl(), Error);
        if (!Player) { Test.AddError(Error); return nullptr; }
        Player->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        Mode->PostLogin(Player);
        auto* State = Fixture.World->GetGameState<ARedFactionMultiplayerGameState>();
        for (int32 Frame = 0; Frame < 400 && !State->IsLocalMultiplayerGameplayActive(); ++Frame)
        {
            Fixture.Tick(0.05f);
            const auto Snapshot = State->GetSessionSnapshot();
            auto* Participant = Player->GetPlayerState<ARedFactionMultiplayerPlayerState>();
            if (Participant && Snapshot.IsValid() && !Participant->IsReadyForSession(Snapshot))
                State->TryAcknowledgePlayerLevelReady(Participant, Snapshot.ImportedLevelActor, Snapshot.SessionRevision,
                    Snapshot.LevelIdentity.Generation, Snapshot.LevelIdentity.ContentByteCount, Snapshot.LevelIdentity.ContentHash);
        }
        return Test.TestTrue(TEXT("The match plays"), State->IsLocalMultiplayerGameplayActive()) ? Player : nullptr;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMatchBodyLimitTest, "UnrealRed.Multiplayer.BodyLimit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMatchBodyLimitTest::RunTest(const FString& Parameters)
{
    FRedFactionLitterWorld Fixture;
    constexpr int32 Bots = 2;
    if (!StartMatch(*this, Fixture, Bots)) return false;
    const auto LivingBots = [&Fixture]()
    {
        TArray<ARedFactionBrowserCharacter*> Living;
        for (TActorIterator<ARedFactionBrowserCharacter> It(Fixture.World); It; ++It)
            if (It->IsLocalMultiplayerBot() && !It->IsMultiplayerCorpse() && !It->IsCombatDead()) Living.Add(*It);
        return Living;
    };
    int32 Killed = 0;
    for (int32 Round = 0; Round < 4; ++Round)
    {
        for (int32 Frame = 0; Frame < 400 && LivingBots().Num() < Bots; ++Frame) Fixture.Tick(0.05f);
        Fixture.Tick(3.5f); // Fresh bodies are protected for a moment.
        for (ARedFactionBrowserCharacter* Bot : LivingBots())
        {
            FString Error;
            Bot->ApplyDecodedWeaponDamage(10000.0f, nullptr, Error);
            Killed += Bot->IsCombatDead();
        }
    }
    TestTrue(TEXT("More bots died than bodies may stay"), Killed > Bots * 2);
    for (int32 Frame = 0; Frame < 400 && LivingBots().Num() < Bots; ++Frame) Fixture.Tick(0.05f);
    for (ARedFactionBrowserCharacter* Bot : LivingBots()) Bot->SetCanBeDamaged(false);
    Fixture.Tick(8.0f);
    int32 Bodies = 0, OldCharacters = 0;
    for (TActorIterator<ARedFactionBrowserCharacter> It(Fixture.World); It; ++It)
    {
        if (It->IsMultiplayerCorpse()) ++Bodies;
        else if (It->IsCombatDead() && !It->GetController()) ++OldCharacters;
    }
    TestEqual(TEXT("Two bodies stay for every bot"), Bodies, Bots * 2);
    TestEqual(TEXT("No dead character stays after its bot respawned"), OldCharacters, 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCasingLitterTest, "UnrealRed.Weapon.CasingLitter",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCasingLitterTest::RunTest(const FString& Parameters)
{
    FRedFactionLitterWorld Fixture;
    APlayerController* Player = StartMatch(*this, Fixture, 0);
    if (!Player || !TestTrue(TEXT("The player has a body"), Player->GetPawn() != nullptr)) return false;
    auto* Litter = URedFactionCasingLitterSubsystem::Find(Fixture.World);
    if (!TestNotNull(TEXT("The casing litter exists"), Litter)) return false;
    TestEqual(TEXT("Casings stay for half of the 20 minute round"), Litter->GetStaySeconds(), 600.0f);

    FRedFactionMeshAsset Shell;
    FString Error;
    if (!URedFactionImportLibrary::LoadVirtualMesh(Fixture.World, TEXT("fp_glock_shell.v3d"), Shell, Error)) { AddError(Error); return false; }
    constexpr int32 Count = 20;
    const auto Eject = [&]()
    {
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const FRotator Direction(35.0f, Index * 18.0f, 0.0f);
            ARedFactionClutterDebrisActor::SpawnWeaponShell(Player->GetPawn(), Shell,
                FTransform(Direction, Player->GetPawn()->GetActorLocation()), Direction.Vector() * 250.0f,
                FVector(400.0f, 200.0f, 0.0f), 1.2f, FString());
        }
        Fixture.Tick(7.0f);
    };
    Eject();
    TestEqual(TEXT("Every casing comes to rest on the floor"), Litter->Num(), Count);
    int32 Physical = 0;
    for (TActorIterator<ARedFactionClutterDebrisActor> It(Fixture.World); It; ++It) if (!It->IsActorBeingDestroyed()) ++Physical;
    TestEqual(TEXT("A resting casing is no longer a physical object"), Physical, 0);

    Fixture.World->TimeSeconds += 580.0;
    Fixture.Tick(0.5f);
    TestEqual(TEXT("Casings are still there shortly before half time"), Litter->Num(), Count);
    Fixture.World->TimeSeconds += 30.0;
    Fixture.Tick(0.5f);
    TestEqual(TEXT("Casings are gone after half of the round"), Litter->Num(), 0);

    Eject();
    TestEqual(TEXT("New casings are kept again"), Litter->Num(), Count);
    Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>()->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Fixture.Tick(0.5f);
    TestEqual(TEXT("The original look keeps no casings"), Litter->Num(), 0);
    return !HasAnyErrors();
}

#endif
