#include "RedFactionWeaponPickupActor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "TimerManager.h"

namespace
{
    struct FScopedPickupReentryWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;

        ~FScopedPickupReentryWorld()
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

        bool Initialize(const ENetMode NetMode)
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*(TEXT("rf_pickup_reentry_") +
                FGuid::NewGuid().ToString(EGuidFormats::Digits))));
            World = Instance->GetWorld();
            if (!World) { return false; }
            World->WorldType = EWorldType::PIE;
            World->SetPlayInEditorInitialNetMode(NetMode);
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            World->GetWorldSettings()->NotifyBeginPlay();
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionPickupReentryRuntimeTest,
    "UnrealRed.Network.PickupReentryRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPickupReentryRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Tick only the two private fixture timer managers. Their per-frame guard
    // uses GFrameCounter; restore it after both worlds have been destroyed.
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    const auto AdvanceTimers = [](UWorld* World, const float Seconds)
    {
        ++GFrameCounter;
        World->GetTimerManager().Tick(Seconds);
    };
    const auto Reenter = [](ARedFactionWeaponPickupActor* Pickup)
    {
        // Exercise the exported actor lifecycle called by ULevel's streaming
        // route; the installed engine does not export RouteActorInitialize.
        Pickup->UnregisterAllComponents();
        Pickup->RegisterAllComponents();
        Pickup->PreInitializeComponents();
        Pickup->InitializeComponents();
        Pickup->PostInitializeComponents();
        Pickup->DispatchBeginPlay(true);
    };
    const auto BindingCount = [](const ARedFactionWeaponPickupActor* Pickup)
    {
        const auto Delegate = Pickup->PickupSphereComponent->OnComponentBeginOverlap.GetShared();
        int32 Count = 0;
        if (Delegate.IsValid())
        {
            for (const UObject* BoundObject : Delegate->GetAllObjects())
            {
                if (BoundObject == Pickup) { ++Count; }
            }
        }
        return Count;
    };

    FScopedPickupReentryWorld Authority;
    if (!TestTrue(TEXT("The authority world initializes"), Authority.Initialize(NM_DedicatedServer)))
    {
        return false;
    }
    TestEqual(TEXT("Authority uses the dedicated-server lifecycle without audio assets"),
        Authority.World->GetNetMode(), NM_DedicatedServer);
    auto* Pickup = Authority.World->SpawnActor<ARedFactionWeaponPickupActor>();
    if (!TestNotNull(TEXT("An actual static pickup spawns"), Pickup)) { return false; }
    Pickup->ConfigureImportedPickup(7, 107);
    Pickup->PickupCount = 3;
    Pickup->RespawnTimeSeconds = 10;
    USphereComponent* const OriginalSphere = Pickup->PickupSphereComponent;
    TestTrue(TEXT("The pickup initially begins play active"),
        Pickup->HasActorBegunPlay() && Pickup->IsPickupActive());
    TestFalse(TEXT("The static pickup remains local and is not a dynamic drop"),
        Pickup->GetIsReplicated() || Pickup->IsDynamicDroppedPickup());
    TestEqual(TEXT("The initial overlap callback is bound once"), BindingCount(Pickup), 1);

    Pickup->DeactivatePickup(false);
    for (int32 ReentryIndex = 0; ReentryIndex < 3; ++ReentryIndex)
    {
        Pickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
        TestFalse(TEXT("Removal routes the real actor EndPlay and uninitialization"),
            Pickup->HasActorBegunPlay() || Pickup->IsActorInitialized());
        TestEqual(TEXT("Removal unregisters the overlap callback"), BindingCount(Pickup), 0);
        Reenter(Pickup);
        TestTrue(TEXT("The same retained actor and sphere reenter initialized play"),
            Pickup->HasActorBegunPlay() && Pickup->IsActorInitialized() &&
                Pickup->PickupSphereComponent == OriginalSphere);
        TestFalse(TEXT("A consumed static pickup stays inactive after reentry"), Pickup->IsPickupActive());
        TestTrue(TEXT("Consumed presentation remains hidden with no collection collision"),
            Pickup->IsHidden() && !Pickup->PickupSphereComponent->IsCollisionEnabled());
        TestFalse(TEXT("A consumed pickup does not gain a respawn timer"),
            Authority.World->GetTimerManager().TimerExists(Pickup->RespawnTimerHandle));
        TestEqual(TEXT("Each reentry has exactly one overlap callback"), BindingCount(Pickup), 1);
    }
    TestEqual(TEXT("Retained source index is unchanged"), Pickup->GetSourceItemIndex(), 7);
    TestEqual(TEXT("Retained source UID is unchanged"), Pickup->GetSourceItemUid(), int64{107});
    TestEqual(TEXT("Reentry does not alter the authored pickup count"), Pickup->PickupCount, 3);

    Pickup->DeactivatePickup(true);
    AdvanceTimers(Authority.World, 0.0f); // Activate the timer manager's pending timer.
    AdvanceTimers(Authority.World, 3.0f);
    const float UnpausedRemaining = Authority.World->GetTimerManager().GetTimerRemaining(Pickup->RespawnTimerHandle);
    TestTrue(TEXT("The running authority timer has consumed three of its ten seconds"),
        FMath::IsNearlyEqual(UnpausedRemaining, 7.0f, 0.01f));
    Pickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestFalse(TEXT("An unloaded pickup has no live timer callback"),
        Authority.World->GetTimerManager().TimerExists(Pickup->RespawnTimerHandle));
    AdvanceTimers(Authority.World, 30.0f);
    TestFalse(TEXT("An unloaded pickup cannot reactivate from its former timer"), Pickup->IsPickupActive());
    Reenter(Pickup);
    AdvanceTimers(Authority.World, 0.0f);
    TestFalse(TEXT("A pending respawn remains inactive on reentry"), Pickup->IsPickupActive());
    TestTrue(TEXT("Reentry restores the remaining delay instead of restarting or expiring it"),
        FMath::IsNearlyEqual(Authority.World->GetTimerManager().GetTimerRemaining(Pickup->RespawnTimerHandle),
            UnpausedRemaining, 0.01f));
    AdvanceTimers(Authority.World, 6.0f);
    TestFalse(TEXT("Authority presentation remains inactive before the restored deadline"), Pickup->IsPickupActive());
    AdvanceTimers(Authority.World, 1.1f);
    TestTrue(TEXT("The real authority respawn callback activates at the restored deadline"),
        Pickup->IsPickupActive() && !Pickup->bRespawnPending && !Pickup->IsHidden());

    Pickup->DeactivatePickup(true);
    AdvanceTimers(Authority.World, 0.0f);
    AdvanceTimers(Authority.World, 2.0f);
    Pickup->SetPickupPaused(true);
    const float PausedRemaining = Authority.World->GetTimerManager().GetTimerRemaining(Pickup->RespawnTimerHandle);
    Pickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    AdvanceTimers(Authority.World, 30.0f);
    Reenter(Pickup);
    AdvanceTimers(Authority.World, 0.0f);
    TestTrue(TEXT("A paused authority timer stays paused across removal and reentry"),
        Pickup->IsPickupPaused() && Pickup->bRespawnTimerPaused &&
            Authority.World->GetTimerManager().IsTimerPaused(Pickup->RespawnTimerHandle));
    AdvanceTimers(Authority.World, 20.0f);
    TestTrue(TEXT("Paused time cannot consume the retained remaining delay"),
        !Pickup->IsPickupActive() && FMath::IsNearlyEqual(
            Authority.World->GetTimerManager().GetTimerRemaining(Pickup->RespawnTimerHandle),
            PausedRemaining, 0.01f));
    Pickup->SetPickupPaused(false);
    AdvanceTimers(Authority.World, 0.0f);
    AdvanceTimers(Authority.World, PausedRemaining - 0.1f);
    TestFalse(TEXT("Unpause resumes the same remaining delay"), Pickup->IsPickupActive());
    AdvanceTimers(Authority.World, 0.2f);
    TestTrue(TEXT("The restored paused timer eventually performs the real respawn"), Pickup->IsPickupActive());

    Pickup->bWeaponsStay = true;
    Pickup->WeaponsStayConsumers.Add(TEXT("fixture-consumer"));
    Pickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestTrue(TEXT("An active retained shell has no live presentation or contact while absent"),
        Pickup->IsHidden() && !Pickup->PickupSphereComponent->IsCollisionEnabled() && !Pickup->IsActorTickEnabled());
    Reenter(Pickup);
    TestTrue(TEXT("Active authority state and its weapons-stay consumer ledger survive reentry"),
        Pickup->IsPickupActive() && Pickup->WeaponsStayConsumers.Contains(TEXT("fixture-consumer")) &&
            Pickup->GetWeaponsStayConsumerCount() == 1);

    const FTransform DropTransform(FVector(1000.0f, 0.0f, 0.0f));
    auto* DeferredDrop = Authority.World->SpawnActorDeferred<ARedFactionWeaponPickupActor>(
        ARedFactionWeaponPickupActor::StaticClass(), DropTransform);
    if (!TestNotNull(TEXT("A real deferred dropped pickup spawns"), DeferredDrop)) { return false; }
    DeferredDrop->ConfigureDroppedWeaponPickup(TEXT("fixture-weapon"), TEXT("fixture-item"), FString(), 3, false);
    TestFalse(TEXT("Configuring deferred payload does not use initialized replication APIs"),
        DeferredDrop->IsActorInitialized() || DeferredDrop->GetIsReplicated());
    DeferredDrop->FinishSpawning(DropTransform);
    TestTrue(TEXT("Completing the drop's actual actor initialization enables replication"),
        DeferredDrop->IsActorInitialized() && DeferredDrop->HasActorBegunPlay() && DeferredDrop->GetIsReplicated());
    TestEqual(TEXT("The initialized drop requests a simulated client proxy"),
        DeferredDrop->GetRemoteRole(), ROLE_SimulatedProxy);
    TestFalse(TEXT("Enabling a dynamic drop leaves ordinary static pickups nonreplicated"), Pickup->GetIsReplicated());
    DeferredDrop->Destroy();

    FScopedPickupReentryWorld Client;
    if (!TestTrue(TEXT("The client world initializes"), Client.Initialize(NM_Client))) { return false; }
    TestEqual(TEXT("Client presentation executes the actual client net-mode branch"),
        Client.World->GetNetMode(), NM_Client);
    auto* ClientPickup = Client.World->SpawnActor<ARedFactionWeaponPickupActor>();
    if (!TestNotNull(TEXT("An actual client static pickup spawns"), ClientPickup)) { return false; }
    ClientPickup->ConfigureImportedPickup(7, 107);
    TestFalse(TEXT("An uncommitted client pickup starts hidden"), ClientPickup->IsPickupActive());
    ClientPickup->ApplyReplicatedPickupState(true, false, false, 0.0f, Client.World->GetTimeSeconds(), 7);
    TestTrue(TEXT("An authoritative active revision admits client presentation"), ClientPickup->IsPickupActive());
    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Reenter(ClientPickup);
    TestTrue(TEXT("An active unchanged client revision survives reentry without a network update"),
        ClientPickup->IsPickupActive() && !ClientPickup->IsHidden());
    TestEqual(TEXT("Client reentry retains the authoritative state revision"),
        ClientPickup->LastAppliedPickupStateRevision, int64{7});
    ClientPickup->ApplyReplicatedPickupState(true, false, false, 0.0f, Client.World->GetTimeSeconds(), 7);
    TestTrue(TEXT("Replaying the same active revision remains visible"), ClientPickup->IsPickupActive());
    TestEqual(TEXT("Reentry and same-revision replay do not invent a respawn sound transition"),
        ClientPickup->LastPresentedPickupRespawnSoundRevision, int64{INDEX_NONE});

    ClientPickup->ApplyReplicatedPickupState(false, false, false, 0.0f, Client.World->GetTimeSeconds(), 8);
    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Reenter(ClientPickup);
    TestFalse(TEXT("An unchanged consumed client revision stays hidden"), ClientPickup->IsPickupActive());

    ClientPickup->ApplyReplicatedPickupState(false, true, false, 10.0f, Client.World->GetTimeSeconds(), 9);
    AdvanceTimers(Client.World, 0.0f);
    AdvanceTimers(Client.World, 3.0f);
    const float ClientRemaining = Client.World->GetTimerManager().GetTimerRemaining(ClientPickup->RespawnTimerHandle);
    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    AdvanceTimers(Client.World, 30.0f);
    Reenter(ClientPickup);
    AdvanceTimers(Client.World, 0.0f);
    TestTrue(TEXT("A client pending timer retains its current remaining delay without a new revision"),
        !ClientPickup->IsPickupActive() && FMath::IsNearlyEqual(
            Client.World->GetTimerManager().GetTimerRemaining(ClientPickup->RespawnTimerHandle),
            ClientRemaining, 0.01f));
    AdvanceTimers(Client.World, ClientRemaining + 0.1f);
    TestTrue(TEXT("The restored client timer invokes the client presentation callback"), ClientPickup->IsPickupActive());
    TestFalse(TEXT("Client reactivation never enables authority collection overlap"),
        ClientPickup->PickupSphereComponent->IsCollisionEnabled());
    TestEqual(TEXT("A local client timer does not synthesize a server state revision"),
        ClientPickup->LastAppliedPickupStateRevision, int64{9});

    ClientPickup->ApplyReplicatedPickupState(false, true, true, 8.0f, Client.World->GetTimeSeconds(), 10);
    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Reenter(ClientPickup);
    AdvanceTimers(Client.World, 20.0f);
    TestTrue(TEXT("A server-paused client snapshot stays pending without inventing a local timer"),
        !ClientPickup->IsPickupActive() && ClientPickup->bRespawnPending && ClientPickup->bRespawnTimerPaused &&
            !Client.World->GetTimerManager().TimerExists(ClientPickup->RespawnTimerHandle));
    ClientPickup->ApplyReplicatedPickupState(false, true, false, 8.0f, Client.World->GetTimeSeconds(), 11);
    AdvanceTimers(Client.World, 0.0f);
    AdvanceTimers(Client.World, 8.1f);
    TestTrue(TEXT("A newer unpaused client snapshot schedules its authoritative remaining delay"),
        ClientPickup->IsPickupActive());
    TestEqual(TEXT("Repeated client reentry retains one overlap callback"), BindingCount(ClientPickup), 1);

    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Reenter(ClientPickup);
    TestTrue(TEXT("Client-predicted active presentation also survives an unchanged inactive source revision"),
        ClientPickup->IsPickupActive() && ClientPickup->LastAppliedPickupStateRevision == 11);

    ClientPickup->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    ClientPickup->ApplyReplicatedPickupState(false, true, false, 4.0f, Client.World->GetTimeSeconds(), 12);
    ClientPickup->ApplyReplicatedPickupState(true, false, false, 0.0f, Client.World->GetTimeSeconds(), 11);
    TestTrue(TEXT("A newer overlay can stage on a retained shell without activating presentation or timers"),
        !ClientPickup->IsPickupActive() && ClientPickup->IsHidden() &&
            ClientPickup->LastAppliedPickupStateRevision == 12 &&
            !Client.World->GetTimerManager().TimerExists(ClientPickup->RespawnTimerHandle));
    AdvanceTimers(Client.World, 20.0f);
    Reenter(ClientPickup);
    AdvanceTimers(Client.World, 0.0f);
    TestTrue(TEXT("Reentry restores the newer staged overlay instead of the removed actor's old activity"),
        !ClientPickup->IsPickupActive() && FMath::IsNearlyEqual(
            Client.World->GetTimerManager().GetTimerRemaining(ClientPickup->RespawnTimerHandle), 4.0f, 0.01f));
    ClientPickup->RouteEndPlay(EEndPlayReason::Quit);
    ClientPickup->ApplyReplicatedPickupState(true, false, false, 0.0f, Client.World->GetTimeSeconds(), 13);
    AdvanceTimers(Client.World, 20.0f);
    TestTrue(TEXT("Terminal EndPlay rejects later overlays and permanently retires timer work"),
        ClientPickup->IsHidden() && ClientPickup->LastAppliedPickupStateRevision == 12 &&
            !Client.World->GetTimerManager().TimerExists(ClientPickup->RespawnTimerHandle));
    TestEqual(TEXT("Terminal EndPlay removes the overlap callback"), BindingCount(ClientPickup), 0);
    return !HasAnyErrors();
}
#endif
