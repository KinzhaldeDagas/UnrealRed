#include "RedFactionMultiplayerBodyCredit.h"
#include "RedFactionMultiplayerState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

namespace
{
    struct FBodyCreditWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FBodyCreditWorld()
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
        bool Initialize()
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            return World != nullptr;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMultiplayerBodyCreditHistoryTest,
    "UnrealRed.Network.LocalMultiplayer.BodyCreditHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerBodyCreditHistoryTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FBodyCreditWorld Fixture;
    if (!TestTrue(TEXT("Body-credit test world initializes"), Fixture.Initialize())) { return false; }
    auto* Player = Fixture.World->SpawnActor<ARedFactionMultiplayerPlayerState>();
    if (!TestNotNull(TEXT("Persistent player record"), Player)) { return false; }
    Player->EnsureSessionPlayerIdentity();
    FRedFactionMultiplayerBodyCreditHistory History;
    TArray<TWeakObjectPtr<AActor>> Identities;
    for (int32 Index = 0; Index < 65; ++Index)
    {
        AActor* Body = Fixture.World->SpawnActor<AActor>();
        if (!TestNotNull(TEXT("Body identity allocation"), Body)) { return false; }
        Identities.Add(Body);
        TestTrue(TEXT("Finalized body enters the history"), History.Remember(Body, Player));
        TestFalse(TEXT("Repeated finalization cannot consume another slot"), History.Remember(Body, Player));
        Body->Destroy();
        TestFalse(TEXT("Destroyed body no longer resolves"), Identities.Last().IsValid());
        TestTrue(TEXT("Destroyed identity still resolves its retained player"), History.Resolve(Identities.Last()) == Player);
    }
    TestNull(TEXT("The 65th body evicts the first"), History.Resolve(Identities[0]));
    TestTrue(TEXT("The second body remains in the 64-entry window"), History.Resolve(Identities[1]) == Player);
    AActor* Unrecorded = Fixture.World->SpawnActor<AActor>();
    TestNull(TEXT("An unrecorded body cannot borrow a player's credit"), History.Resolve(TWeakObjectPtr<AActor>(Unrecorded)));
    History.Reset();
    for (const auto& Identity : Identities)
    {
        TestNull(TEXT("Level reset removes every historical identity"), History.Resolve(Identity));
    }
    TestFalse(TEXT("An absent body cannot enroll"), History.Remember(nullptr, Player));
    TestFalse(TEXT("An absent player cannot enroll"), History.Remember(Unrecorded, nullptr));
    return !HasAnyErrors();
}
#endif
