#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMultiplayerReloadRuntimeTest,
    "UnrealRed.Network.MultiplayerReloadRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMultiplayerReloadRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("MultiplayerReloadRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedReloadWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedReloadWorld()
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
        bool Initialize(const ENetMode NetMode, const FString& Root, FString& Error)
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            if (!World) { return false; }
            World->WorldType = EWorldType::PIE;
            World->SetPlayInEditorInitialNetMode(NetMode);
            auto* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            return Install && Install->SetRuntimeInstallRootOverride(Root, Error);
        }
        void BeginPlay()
        {
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            World->GetWorldSettings()->NotifyBeginPlay();
        }
    };
    FString Error;
    int64 NextUid = 9700;
    const auto MakeBody = [&](FScopedReloadWorld& Fixture, const ENetRole Role, const bool bLocal)
        -> ARedFactionBrowserCharacter*
    {
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Body = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
        if (!Body) { return nullptr; }
        FRedFactionLevelEntity Source;
        Source.EntityUid = ++NextUid;
        Source.ClassName = TEXT("guard1");
        Source.PrimaryWeapon = Source.SecondaryWeapon = TEXT("none");
        if (!Body->PrepareAuthoredEntity(Source, ERedFactionAIPipeline::Original, Error) ||
            !Body->RefreshRedFactionVisual())
        {
            AddError(Error.IsEmpty() ? TEXT("The reload fixture's actual guard assets failed to load.") : Error);
            return nullptr;
        }
        // Use real decoded visuals for ordinary switch/snapshot presentation,
        // with player inventory ownership as the explicit fixture input.
        Body->bPreviewEnemy = false;
        Body->AutoPossessAI = EAutoPossessAI::Disabled;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100.0f;
        Body->SetActorTickEnabled(false);
        if (bLocal)
        {
            auto* Controller = Fixture.World->SpawnActor<APlayerController>();
            if (!Controller) { return nullptr; }
            Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
            Controller->Possess(Body);
            Controller->SetRole(Role);
        }
        Body->SetRole(Role);
        return Body;
    };
    const auto SelectWeapon = [&](ARedFactionBrowserCharacter* Body, const TCHAR* Name,
        const int32 PickupCount, const int32 LoadedAmmo, const bool bMultiplayerTables)
    {
        Body->CancelEquippedWeaponReload();
        Body->OwnedWeapons.Reset();
        Body->WeaponAmmoPoolsByKey.Reset();
        Body->EquippedWeaponIndex = INDEX_NONE;
        Body->EquippedWeaponName.Reset();
        Body->EquippedWeaponResolvedMeshFileName.Reset();
        Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Body->bPlayerWeaponHolstered = false;
        Body->SetWeaponMultiplayerRules(bMultiplayerTables);
        if (!Body->AcquireWeaponInternal(Name, FString(), FString(), PickupCount, false, false, Error))
        {
            AddError(Error);
            return false;
        }
        Body->EquippedWeaponIndex = Body->FindOwnedWeaponIndexByName(Name);
        if (!Body->OwnedWeapons.IsValidIndex(Body->EquippedWeaponIndex)) { return false; }
        Body->EquippedWeaponName = Body->OwnedWeapons[Body->EquippedWeaponIndex].WeaponName;
        Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo = LoadedAmmo;
        return true;
    };
    const auto CheckAmmo = [&](ARedFactionBrowserCharacter* Body, const TCHAR* Label,
        const int32 Loaded, const int32 Reserve)
    {
        const auto& Weapon = Body->OwnedWeapons[Body->EquippedWeaponIndex];
        TestEqual(FString(Label) + TEXT(" loaded"), Weapon.LoadedAmmo, Loaded);
        TestEqual(FString(Label) + TEXT(" reserve"), Weapon.AmmoCount, Reserve);
        TestEqual(FString(Label) + TEXT(" pickup reserve cache"), Weapon.PickupCount, Reserve);
        FRedFactionHUDStatusSnapshot Ammo;
        Body->GetRetailHUDStatusSnapshot(Ammo);
        TestEqual(FString(Label) + TEXT(" shared reserve pool"), Ammo.ReserveAmmo, Reserve);
    };
    const auto FinishReload = [](ARedFactionBrowserCharacter* Body)
    {
        // Clip debris is a separate presentation owner, outside this fixture.
        Body->WeaponReloadClipEjectTimeSeconds = 0.0;
        Body->GetWorld()->TimeSeconds = Body->WeaponReloadCompletionTimeSeconds + 0.01;
        Body->UpdateEquippedWeaponReload();
    };
    FRedFactionCharacterCombatSnapshot ActiveAuthoritySnapshot;
    for (const ENetMode Mode : {NM_ListenServer, NM_DedicatedServer})
    {
        FScopedReloadWorld Server;
        if (!Server.Initialize(Mode, InstallRoot, Error)) { AddError(Error); return false; }
        auto* Body = MakeBody(Server, ROLE_Authority, Mode == NM_ListenServer);
        if (!TestNotNull(TEXT("The server reload body loads"), Body)) { return false; }
        Server.BeginPlay();
        TestEqual(TEXT("The authority fixture uses the actual requested UE net mode"), Body->GetNetMode(), Mode);
        TestTrue(TEXT("Reload snapshot capture has a begun authority actor"), Body->HasAuthority() && Body->HasActorBegunPlay());
        if (!SelectWeapon(Body, TEXT("12mm handgun"), 100, 5, true) ||
            !TestTrue(TEXT("Authority admits the actual stock reload"), Body->TryStartEquippedWeaponReload())) { return false; }
        CheckAmmo(Body, TEXT("Admission immediately transfers eleven rounds on the server"), 16, 73);
        const int32 Handgun = Body->EquippedWeaponIndex;
        TestEqual(TEXT("Immediate inventory transfer retains the reload lock"), Body->ReloadWeaponIndex, Handgun);
        TestTrue(TEXT("The original reload presentation deadline remains in the future"),
            Body->WeaponReloadCompletionTimeSeconds > Server.World->GetTimeSeconds());
        const auto& Snapshot = Body->AuthoritativeCombatSnapshot;
        if (!TestTrue(TEXT("Admission publishes a complete authoritative inventory snapshot"),
            Snapshot.Revision > 0 && Snapshot.OwnedWeapons.IsValidIndex(Handgun))) { return false; }
        TestEqual(TEXT("The admission snapshot already contains the committed clip"), Snapshot.OwnedWeapons[Handgun].LoadedAmmo, 16);
        TestEqual(TEXT("The admission snapshot already contains the committed reserve"), Snapshot.OwnedWeapons[Handgun].ReserveAmmo, 73);
        TestEqual(TEXT("The snapshot independently retains active presentation ownership"), Snapshot.ReloadWeaponIndex, Handgun);
        ActiveAuthoritySnapshot = Snapshot;
        FRedFactionWeaponRuntimeProfile Applied;
        TestFalse(TEXT("Immediate ammo availability does not bypass active reload fire admission"),
            Body->ConsumeEquippedWeaponFireCost(false, &Applied, Error));
        CheckAmmo(Body, TEXT("Rejected fire does not spend the committed magazine"), 16, 73);
        const double Deadline = Body->WeaponReloadCompletionTimeSeconds;
        TestFalse(TEXT("A repeated reload request is rejected"), Body->TryStartEquippedWeaponReload());
        TestEqual(TEXT("A repeat neither commits again nor extends its deadline"), Body->WeaponReloadCompletionTimeSeconds, Deadline);
        CheckAmmo(Body, TEXT("Repeated admission cannot transfer twice"), 16, 73);

        if (!TestTrue(TEXT("A real same-weapon receipt adds reserve during the active reload"),
            Body->AcquireWeaponInternal(TEXT("12mm handgun"), FString(), FString(), 10, false, false, Error))) { return false; }
        CheckAmmo(Body, TEXT("The pickup follows the already-committed reserve"), 16, 83);
        // Existing receipts also maintain pending counters. Make those counters
        // deliberately obsolete to discriminate timer retirement from another
        // inventory copy; this does not claim pickups produce stale staging.
        Body->PendingReloadLoadedAmmo = 2;
        Body->PendingReloadReserveAmmo = 3;
        FinishReload(Body);
        CheckAmmo(Body, TEXT("Completion ignores obsolete staging and preserves the real pickup"), 16, 83);
        TestEqual(TEXT("Completion retires only the reload owner"), Body->ReloadWeaponIndex, INDEX_NONE);

        if (!SelectWeapon(Body, TEXT("12mm handgun"), 100, 5, true) || !Body->TryStartEquippedWeaponReload()) { return false; }
        Body->CancelEquippedWeaponReload();
        CheckAmmo(Body, TEXT("Cancellation does not roll back an authority commit"), 16, 73);
        TestEqual(TEXT("Cancellation releases the presentation owner"), Body->ReloadWeaponIndex, INDEX_NONE);

        if (!SelectWeapon(Body, TEXT("12mm handgun"), 100, 5, true) || !Body->TryStartEquippedWeaponReload()) { return false; }
        const int32 PreviousWeapon = Body->EquippedWeaponIndex;
        if (!Body->AcquireWeaponInternal(TEXT("Assault Rifle"), FString(), FString(), 84, false, false, Error)) { AddError(Error); return false; }
        const int32 Rifle = Body->FindOwnedWeaponIndexByName(TEXT("Assault Rifle"));
        if (!TestTrue(TEXT("The actual equip path switches to the real rifle"), Body->EquipOwnedWeaponByIndex(Rifle, false, Error))) { AddError(Error); return false; }
        TestEqual(TEXT("A weapon switch cancels the old reload owner"), Body->ReloadWeaponIndex, INDEX_NONE);
        TestEqual(TEXT("Switching preserves the committed outgoing magazine"), Body->OwnedWeapons[PreviousWeapon].LoadedAmmo, 16);
        TestEqual(TEXT("Switching preserves the committed outgoing reserve"), Body->OwnedWeapons[PreviousWeapon].AmmoCount, 73);

        if (!SelectWeapon(Body, TEXT("Riot Stick"), 130, 80, true) || !Body->TryStartEquippedWeaponReload()) { return false; }
        CheckAmmo(Body, TEXT("Special-family multiplayer reload also commits immediately"), 100, 10);
        TestEqual(TEXT("A multiplayer reload never arms the standalone zero-drain event"), Body->WeaponReloadZeroDrainTimeSeconds, 0.0);
        Body->WeaponReloadZeroDrainTimeSeconds = Server.World->GetTimeSeconds() + 0.01;
        Server.World->TimeSeconds += 0.02;
        Body->UpdateEquippedWeaponReload();
        CheckAmmo(Body, TEXT("An obsolete zero-drain timer cannot erase multiplayer committed ammo"), 100, 10);
        FinishReload(Body);
        CheckAmmo(Body, TEXT("Special-family completion remains inventory-neutral"), 100, 10);

        if (!SelectWeapon(Body, TEXT("12mm handgun"), 100, 5, false) || !Body->TryStartEquippedWeaponReload()) { return false; }
        CheckAmmo(Body, TEXT("Real server authority remains eager with standalone weapon tables selected"), 16, 73);
        Body->CancelEquippedWeaponReload();
    }

    FScopedReloadWorld Standalone;
    if (!Standalone.Initialize(NM_Standalone, InstallRoot, Error)) { AddError(Error); return false; }
    auto* StandaloneBody = MakeBody(Standalone, ROLE_Authority, true);
    if (!StandaloneBody) { return false; }
    Standalone.BeginPlay();
    if (!SelectWeapon(StandaloneBody, TEXT("12mm handgun"), 100, 5, true) || !StandaloneBody->TryStartEquippedWeaponReload()) { return false; }
    TestEqual(TEXT("The standalone control uses actual standalone mode"), StandaloneBody->GetNetMode(), NM_Standalone);
    CheckAmmo(StandaloneBody, TEXT("Selecting multiplayer tables cannot make standalone reload eager"), 5, 84);
    FinishReload(StandaloneBody);
    CheckAmmo(StandaloneBody, TEXT("Standalone still transfers at its completion deadline"), 16, 73);
    if (!SelectWeapon(StandaloneBody, TEXT("Riot Stick"), 130, 80, false) || !StandaloneBody->TryStartEquippedWeaponReload()) { return false; }
    CheckAmmo(StandaloneBody, TEXT("Standalone special-family admission preserves live ammo"), 80, 30);
    TestTrue(TEXT("Standalone retains the authored intermediate zero-drain deadline"),
        StandaloneBody->WeaponReloadZeroDrainTimeSeconds > Standalone.World->GetTimeSeconds());
    Standalone.World->TimeSeconds = StandaloneBody->WeaponReloadZeroDrainTimeSeconds + 0.01;
    StandaloneBody->UpdateEquippedWeaponReload();
    CheckAmmo(StandaloneBody, TEXT("Standalone zero drain empties only the live magazine"), 0, 30);
    FinishReload(StandaloneBody);
    CheckAmmo(StandaloneBody, TEXT("Standalone terminal commit retains its staged full magazine"), 100, 10);

    FScopedReloadWorld Client;
    if (!Client.Initialize(NM_Client, InstallRoot, Error)) { AddError(Error); return false; }
    auto* Autonomous = MakeBody(Client, ROLE_AutonomousProxy, true);
    auto* Simulated = MakeBody(Client, ROLE_SimulatedProxy, false);
    if (!Autonomous || !Simulated) { return false; }
    Client.BeginPlay();
    TestEqual(TEXT("Client assertions execute the actual UE client net-mode branch"), Autonomous->GetNetMode(), NM_Client);
    if (!TestTrue(TEXT("The predicted owner is actually local and non-authoritative"),
        Autonomous->IsLocallyControlled() && !Autonomous->HasAuthority())) { return false; }
    TestFalse(TEXT("The simulated body has neither local control nor authority"), Simulated->IsLocallyControlled() || Simulated->HasAuthority());
    if (!SelectWeapon(Autonomous, TEXT("12mm handgun"), 100, 5, true)) { return false; }
    TestTrue(TEXT("The autonomous owner can retain UE's existing reload presentation prediction"), Autonomous->TryStartEquippedWeaponReload());
    CheckAmmo(Autonomous, TEXT("Predicted admission cannot transfer client ammunition"), 5, 84);
    FinishReload(Autonomous);
    CheckAmmo(Autonomous, TEXT("Predicted timer expiry cannot manufacture client ammunition"), 5, 84);
    TestEqual(TEXT("The autonomous prediction timer retires its local presentation owner"), Autonomous->ReloadWeaponIndex, INDEX_NONE);

    for (auto* ClientBody : {Autonomous, Simulated})
    {
        ClientBody->AuthoritativeCombatSnapshot = ActiveAuthoritySnapshot;
        ClientBody->ApplyAuthoritativeCombatSnapshot();
        CheckAmmo(ClientBody, TEXT("The real snapshot application supplies authority-committed ammo"), 16, 73);
        TestEqual(TEXT("An active authority snapshot preserves reload presentation ownership"),
            ClientBody->ReloadWeaponIndex, ActiveAuthoritySnapshot.ReloadWeaponIndex);
        ClientBody->PendingReloadLoadedAmmo = 1;
        ClientBody->PendingReloadReserveAmmo = 2;
        FinishReload(ClientBody);
        CheckAmmo(ClientBody, TEXT("No client role can transfer obsolete snapshot staging"), 16, 73);
        if (ClientBody == Simulated)
        {
            TestEqual(TEXT("The simulated proxy remains snapshot-owned at timer expiry"),
                ClientBody->ReloadWeaponIndex, ActiveAuthoritySnapshot.ReloadWeaponIndex);
            TestFalse(TEXT("A simulated proxy cannot originate a reload transaction"), ClientBody->TryStartEquippedWeaponReload());
        }
        FRedFactionCharacterCombatSnapshot Completed = ActiveAuthoritySnapshot;
        ++Completed.Revision;
        Completed.ReloadWeaponIndex = INDEX_NONE;
        Completed.PendingReloadLoadedAmmo = Completed.PendingReloadReserveAmmo = 0;
        Completed.WeaponReloadCompletionTimeSeconds = Completed.WeaponReloadZeroDrainTimeSeconds = 0.0;
        ClientBody->AuthoritativeCombatSnapshot = Completed;
        ClientBody->ApplyAuthoritativeCombatSnapshot();
        CheckAmmo(ClientBody, TEXT("The completion snapshot grants no second reload transfer"), 16, 73);
        TestEqual(TEXT("The completion snapshot clears either client's reload state"), ClientBody->ReloadWeaponIndex, INDEX_NONE);
    }
    AddInfo(TEXT("Exercises real UE PIE net-mode/role branches, stock inventory, actual equip and combat-snapshot application. Snapshot delivery is explicit fixture input; sockets, RPC transport, replication latency and multi-process behavior are not exercised."));
    return !HasAnyErrors();
}
#endif
