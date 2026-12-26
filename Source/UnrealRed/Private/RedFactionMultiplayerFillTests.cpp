#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserGameMode.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"

namespace
{
    struct FRedFactionFillWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        bool Initialize(FString& OutError)
        {
            FString InstallRoot;
            if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
            {
                OutError = TEXT("Multiplayer fill tests require -RFInstallDir=<selected Red Faction installation>.");
                return false;
            }
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FString::Printf(
                TEXT("rf_fill_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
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

        ~FRedFactionFillWorld()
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

    TArray<ARedFactionBrowserCharacter*> LivingBodies(UWorld* World)
    {
        TArray<ARedFactionBrowserCharacter*> Bodies;
        for (TActorIterator<ARedFactionBrowserCharacter> It(World); It; ++It)
        {
            if (IsValid(*It) && !It->IsCombatDead() && !It->IsMultiplayerCorpse()) Bodies.Add(*It);
        }
        return Bodies;
    }

    bool HasFloor(UWorld* World, const ARedFactionBrowserCharacter* Body, const float Depth)
    {
        FCollisionQueryParams Params;
        for (ARedFactionBrowserCharacter* Other : LivingBodies(World)) Params.AddIgnoredActor(Other);
        FHitResult Hit;
        const FVector Start = Body->GetActorLocation();
        return World->LineTraceSingleByChannel(Hit, Start,
            Start - FVector::UpVector * (Body->GetSimpleCollisionHalfHeight() + Depth), ECC_Pawn, Params);
    }

    void CheckPlacement(FAutomationTestBase& Test, UWorld* World,
        const ARedFactionImportedLevelActor* Level, const TArray<ARedFactionBrowserCharacter*>& Bodies)
    {
        FCollisionQueryParams Params;
        for (ARedFactionBrowserCharacter* Body : Bodies) Params.AddIgnoredActor(Body);
        int32 Overlaps = 0, Embedded = 0, Unsupported = 0;
        for (int32 First = 0; First < Bodies.Num(); ++First)
        {
            const ARedFactionBrowserCharacter* A = Bodies[First];
            const float Radius = A->GetSimpleCollisionRadius();
            const float HalfHeight = A->GetSimpleCollisionHalfHeight();
            if (World->OverlapBlockingTestByChannel(A->GetActorLocation(), FQuat::Identity, ECC_Pawn,
                    FCollisionShape::MakeCapsule(Radius - 4.0f, HalfHeight - 4.0f), Params))
            {
                ++Embedded;
                Test.AddInfo(FString::Printf(TEXT("Embedded body at %s"), *A->GetActorLocation().ToCompactString()));
            }
            // Some authored dm02 points sit about 1.7 m up and drop the body,
            // so the settled check below is the stricter one.
            if (!HasFloor(World, A, 250.0f))
            {
                ++Unsupported;
                FHitResult Down;
                const bool bDown = World->LineTraceSingleByChannel(Down, A->GetActorLocation(),
                    A->GetActorLocation() - FVector::UpVector * 3000.0, ECC_Pawn, Params);
                Test.AddInfo(FString::Printf(TEXT("No floor under body at %s (nearest %.0f cm below center, falling=%d)"),
                    *A->GetActorLocation().ToCompactString(), bDown ? Down.Distance : -1.0f,
                    A->GetMovementComponent() && A->GetMovementComponent()->IsFalling()));
            }
            for (int32 Second = First + 1; Second < Bodies.Num(); ++Second)
            {
                const ARedFactionBrowserCharacter* B = Bodies[Second];
                if (FVector::DistXY(A->GetActorLocation(), B->GetActorLocation()) < Radius * 2.0f - 2.0f &&
                    FMath::Abs(A->GetActorLocation().Z - B->GetActorLocation().Z) < HalfHeight * 2.0f - 2.0f)
                {
                    ++Overlaps;
                    Test.AddInfo(FString::Printf(TEXT("Overlapping bodies at %s and %s"),
                        *A->GetActorLocation().ToCompactString(), *B->GetActorLocation().ToCompactString()));
                }
            }
        }
        Test.TestEqual(TEXT("No two spawned capsules overlap"), Overlaps, 0);
        Test.TestEqual(TEXT("No spawned capsule is inside level geometry"), Embedded, 0);
        Test.TestEqual(TEXT("Every spawned body stands over level floor"), Unsupported, 0);
        TSet<int32> UsedRespawns;
        for (const FRedFactionRespawnPoint& Point : Level->ImportedLevel.RespawnPoints)
        {
            for (const ARedFactionBrowserCharacter* Body : Bodies)
            {
                if (FVector::Dist(Body->GetActorLocation(), Point.Position) < 150.0f)
                {
                    UsedRespawns.Add(Point.RespawnId);
                    break;
                }
            }
        }
        Test.AddInfo(FString::Printf(TEXT("%d of %d authored respawns are occupied"),
            UsedRespawns.Num(), Level->ImportedLevel.RespawnPoints.Num()));
    }

    // Stops all decisions so only gravity and collision act: a body spawned
    // over a hole or outside the map keeps falling, a good one lands.
    void CheckStaysInLevel(FAutomationTestBase& Test, FRedFactionFillWorld& Fixture,
        const ARedFactionImportedLevelActor* Level, const int32 ExpectedBodies)
    {
        for (ARedFactionBrowserCharacter* Body : LivingBodies(Fixture.World))
        {
            Body->SetActorTickEnabled(false);
            if (Body->GetController()) Body->GetController()->SetActorTickEnabled(false);
            Body->GetMovementComponent()->StopMovementImmediately();
        }
        const FBox Bounds = Level->GetComponentsBoundingBox(true);
        Fixture.Tick(3.0f);
        const TArray<ARedFactionBrowserCharacter*> Bodies = LivingBodies(Fixture.World);
        Test.TestEqual(TEXT("Every body survives settling in the level"), Bodies.Num(), ExpectedBodies);
        int32 Outside = 0;
        for (const ARedFactionBrowserCharacter* Body : Bodies)
        {
            if (!Bounds.IsInsideOrOn(Body->GetActorLocation()) ||
                !Body->GetMovementComponent()->IsMovingOnGround())
            {
                ++Outside;
                Test.AddInfo(FString::Printf(TEXT("Body did not settle in the level: %s at %s mode=%s velocity=%s"),
                    *Body->GetName(), *Body->GetActorLocation().ToCompactString(),
                    *Body->GetCharacterMovement()->GetMovementName(), *Body->GetVelocity().ToCompactString()));
            }
        }
        Test.TestEqual(TEXT("No body falls out of the level"), Outside, 0);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMultiplayerFillDirectLoadTest,
    "UnrealRed.Multiplayer.Fill.DirectLoad",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerFillDirectLoadTest::RunTest(const FString& Parameters)
{
    for (const TCHAR* LevelFile : {TEXT("dm02.rfl"), TEXT("l1s1.rfl")})
    {
        FRedFactionFillWorld Fixture;
        FString Error;
        if (!Fixture.Initialize(Error)) { AddError(Error); return false; }
        Fixture.World->InitializeActorsForPlay(FURL());
        Fixture.World->BeginPlay();
        Fixture.World->GetWorldSettings()->NotifyBeginPlay();
        auto* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
        auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (!Controller || !Player) { AddError(TEXT("No fixture player.")); return false; }
        Controller->Possess(Player);
        if (!Controller->LoadLevelPreview(LevelFile, Error)) { AddError(Error); return false; }

        const ARedFactionImportedLevelActor* Level = nullptr;
        for (TActorIterator<ARedFactionImportedLevelActor> It(Fixture.World); It; ++It)
        {
            if (IsValid(*It)) Level = *It;
        }
        if (!TestNotNull(TEXT("The level actor exists"), Level)) return false;
        const bool bMultiplayer = Level->ImportedLevel.LevelInfo.bMultiplayerLevel;
        // Stop on the frame that fills the level, before bots have walked off.
        for (int32 Frame = 0; bMultiplayer && Frame < 400 && LivingBodies(Fixture.World).Num() < 2; ++Frame)
        {
            Fixture.Tick(0.05f);
        }
        const TArray<ARedFactionBrowserCharacter*> Bodies = LivingBodies(Fixture.World);
        if (bMultiplayer)
        {
            TestEqual(TEXT("dm02 spawns seven bots plus the player"), Bodies.Num(), 8);
            TestTrue(TEXT("The player body is one of them"), Bodies.Contains(Controller->GetPawn()));
            CheckPlacement(*this, Fixture.World, Level, Bodies);
            CheckStaysInLevel(*this, Fixture, Level, Bodies.Num());
        }
        else
        {
            int32 Authored = 0;
            for (const FRedFactionLevelEntity& Entity : Level->ImportedLevel.Entities)
            {
                if (Level->ResolveRuntimeCharacterForImportedEntity(Entity.EntityUid)) ++Authored;
            }
            int32 Others = 0;
            for (TActorIterator<ARedFactionBrowserCharacter> It(Fixture.World); It; ++It)
            {
                // The dead of the level lie there without being anybody.
                if (IsValid(*It) && *It != Controller->GetPawn() && !It->IsPlacedByLevel()) ++Others;
            }
            TestTrue(TEXT("The campaign level has authored characters"), Authored > 0);
            TestEqual(TEXT("A campaign level spawns only its authored characters"), Others, Authored);
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMultiplayerFillOfflineMatchTest,
    "UnrealRed.Multiplayer.Fill.OfflineMatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerFillOfflineMatchTest::RunTest(const FString& Parameters)
{
    // The default, and a full level, which has to find floor for everyone.
    for (const int32 BotCount : {RedFactionRetailPlayerLimits::DefaultBots, RedFactionRetailPlayerLimits::MaximumBots})
    {
        FRedFactionFillWorld Fixture;
        FString Error;
        if (!Fixture.Initialize(Error)) { AddError(Error); return false; }
        auto* Session = Fixture.Instance->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
        FRedFactionLocalMultiplayerHostOptions Options;
        Options.LogicalLevelFileName = TEXT("dm02.rfl");
        Options.bOfflinePractice = true;
        TestEqual(TEXT("A host that selects no count gets seven bots"), Options.BotCount, 7);
        Options.BotCount = BotCount;
        if (!Session || !Session->HostGame(Options, Error)) { AddError(Error); return false; }
        TestEqual(TEXT("The session keeps the requested bot count"), Session->GetHostOptions().BotCount, BotCount);

        // Stand in for the travel HostGame queued: same URL options, same mode.
        FURL URL(nullptr, TEXT("/Engine/Maps/Entry"), TRAVEL_Absolute);
        URL.AddOption(TEXT("RFLocalMultiplayer=1"));
        URL.AddOption(TEXT("game=/Script/UnrealRed.RedFactionBrowserGameMode"));
        if (!TestTrue(TEXT("The production game mode is selected"), Fixture.World->SetGameMode(URL))) return false;
        Fixture.World->InitializeActorsForPlay(URL);
        Fixture.World->BeginPlay();
        AGameModeBase* Mode = Fixture.World->GetAuthGameMode();
        APlayerController* Player = Mode->Login(nullptr, ROLE_SimulatedProxy, FString(),
            TEXT("?Name=Player"), FUniqueNetIdRepl(), Error);
        if (!Player) { AddError(Error); return false; }
        Player->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        Mode->PostLogin(Player);

        auto* State = Fixture.World->GetGameState<ARedFactionMultiplayerGameState>();
        if (!TestNotNull(TEXT("The multiplayer game state exists"), State)) return false;
        for (int32 Frame = 0; Frame < 400 && !State->IsLocalMultiplayerGameplayActive(); ++Frame)
        {
            Fixture.Tick(0.05f);
            const auto Snapshot = State->GetSessionSnapshot();
            auto* Participant = Player->GetPlayerState<ARedFactionMultiplayerPlayerState>();
            if (Participant && Snapshot.IsValid() && !Participant->IsReadyForSession(Snapshot))
            {
                State->TryAcknowledgePlayerLevelReady(Participant, Snapshot.ImportedLevelActor,
                    Snapshot.SessionRevision, Snapshot.LevelIdentity.Generation,
                    Snapshot.LevelIdentity.ContentByteCount, Snapshot.LevelIdentity.ContentHash);
            }
        }
        if (!TestTrue(TEXT("The offline round starts playing"), State->IsLocalMultiplayerGameplayActive())) return false;

        int32 Bots = 0;
        for (const APlayerState* Participant : State->PlayerArray)
        {
            if (Participant && Participant->IsABot()) ++Bots;
        }
        TestEqual(TEXT("The match holds the requested bots"), Bots, BotCount);
        TestEqual(TEXT("The match holds the bots plus the player"), State->PlayerArray.Num(), BotCount + 1);
        const TArray<ARedFactionBrowserCharacter*> Bodies = LivingBodies(Fixture.World);
        TestEqual(TEXT("Every participant has a living body"), Bodies.Num(), BotCount + 1);
        const ARedFactionImportedLevelActor* Level = State->GetSessionSnapshot().ImportedLevelActor.Get();
        if (!TestNotNull(TEXT("The match level exists"), Level)) return false;
        CheckPlacement(*this, Fixture.World, Level, Bodies);
        CheckStaysInLevel(*this, Fixture, Level, Bodies.Num());
    }
    return !HasAnyErrors();
}
#endif
