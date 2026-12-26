#include "RedFactionBrowserCharacter.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "ProceduralMeshComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIExhaustionFallbackRuntimeTest,
    "UnrealRed.Weapon.AIExhaustionFallbackRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIExhaustionFallbackRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("AIExhaustionFallbackRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedExhaustionWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedExhaustionWorld()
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
        bool Initialize(const ENetMode Mode, const FString& Root, FString& Error)
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            if (!World) { return false; }
            World->WorldType = EWorldType::PIE;
            World->SetPlayInEditorInitialNetMode(Mode);
            auto* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
            return Install && Install->SetRuntimeInstallRootOverride(Root, Error);
        }
    };
    FString Error;
    const auto PrepareBody = [&](FScopedExhaustionWorld& Fixture) -> ARedFactionBrowserCharacter*
    {
        // COMMON body identities need an imported level with published geometry.
        FString DisplacedLevelError;
        auto* SourceLevel = RedFactionRealLevelTest::SpawnDisplacedRetailLevel(Fixture.World, DisplacedLevelError);
        if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"), SourceLevel)) { AddError(DisplacedLevelError); return nullptr; }
        auto* Body = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (!Body) { return nullptr; }
        FRedFactionLevelEntity Source;
        Source.EntityUid = 9801;
        Source.ClassName = TEXT("guard1");
        Source.PrimaryWeapon = Source.SecondaryWeapon = TEXT("none");
        if (!Body->PrepareAuthoredEntity(Source, ERedFactionAIPipeline::Original, Error) ||
            !Body->RefreshRedFactionVisual())
        {
            AddError(Error.IsEmpty() ? TEXT("The real guard body did not load.") : Error);
            return nullptr;
        }
        if (!TestTrue(TEXT("The guard is bound to its level entity"),
            RedFactionRealLevelTest::BindSourceEntity(SourceLevel, Body, Source))) { return nullptr; }
        TestEqual(TEXT("The actual guard source resolves its own default primary"),
            Body->LoadedArchetypeDefaultPrimaryWeaponName, FString(TEXT("12mm handgun")));
        Body->AutoPossessAI = EAutoPossessAI::Disabled;
        Body->SetActorTickEnabled(false);
        return Body;
    };
    const auto ResetInventory = [&](ARedFactionBrowserCharacter* Body,
        const ERedFactionAIPipeline Pipeline, const bool bMultiplayerTables)
    {
        Body->CancelEquippedWeaponReload();
        Body->InvalidateDecodedOriginalAISelectedWeaponSlots();
        Body->OwnedWeapons.Reset();
        Body->WeaponAmmoPoolsByKey.Reset();
        Body->EquippedWeaponIndex = INDEX_NONE;
        Body->EquippedWeaponName.Reset();
        Body->EquippedWeaponResolvedMeshFileName.Reset();
        Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Body->bPreviewEnemy = true;
        Body->AIPipeline = Pipeline;
        Body->bCombatDead = false;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100.0f;
        Body->bPlayerWeaponHolstered = false;
        Body->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("12mm handgun");
        // The reload fallback is independent of player autoswitch settings.
        Body->bRetailAutoswitchWeapons = false;
        Body->bRetailAutoswitchExplosives = false;
        Body->SetWeaponMultiplayerRules(bMultiplayerTables);
    };
    const auto Grant = [&](ARedFactionBrowserCharacter* Body, const TCHAR* Name, const int32 Count) -> int32
    {
        if (!Body->AcquireWeaponInternal(Name, FString(), FString(), Count, false, false, Error))
        {
            AddError(Error);
            return INDEX_NONE;
        }
        return Body->FindOwnedWeaponIndexByName(Name);
    };
    const auto SelectEmptyLauncher = [&](ARedFactionBrowserCharacter* Body, const TCHAR* Name) -> int32
    {
        const int32 Index = Grant(Body, Name,
            FCString::Stricmp(Name, TEXT("Rocket Launcher")) == 0 ? 6 : 1);
        if (!Body->OwnedWeapons.IsValidIndex(Index)) { return INDEX_NONE; }
        Body->EquippedWeaponIndex = Index;
        Body->EquippedWeaponName = Body->OwnedWeapons[Index].WeaponName;
        Body->OwnedWeapons[Index].LoadedAmmo = 0;
        TestEqual(TEXT("The selected launcher starts with no reserve to reload"), Body->OwnedWeapons[Index].AmmoCount, 0);
        return Index;
    };
    const auto CheckExhaustedLauncher = [&](ARedFactionBrowserCharacter* Body, const int32 Index)
    {
        TestEqual(TEXT("Default selection does not refill the exhausted launcher magazine"), Body->OwnedWeapons[Index].LoadedAmmo, 0);
        TestEqual(TEXT("Default selection does not fabricate launcher reserve"), Body->OwnedWeapons[Index].AmmoCount, 0);
        TestEqual(TEXT("Default selection is not a staged launcher reload"), Body->ReloadWeaponIndex, INDEX_NONE);
    };
    const auto CheckMissingDefault = [&](ARedFactionBrowserCharacter* Body,
        const ERedFactionAIPipeline Pipeline, const bool bMultiplayerTables, const TCHAR* Launcher)
    {
        ResetInventory(Body, Pipeline, bMultiplayerTables);
        // No stock entity class authors Flamethrower as Default Primary. This
        // retained descriptor is an explicit fixture input; the weapon, clip
        // variants, grant, equip and body animation assets remain real stock.
        Body->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Flamethrower");
        const int32 LauncherIndex = SelectEmptyLauncher(Body, Launcher);
        if (!Body->OwnedWeapons.IsValidIndex(LauncherIndex)) { return false; }
        TestFalse(TEXT("An exhausted AI request takes default selection instead of starting a reload"), Body->TryStartEquippedWeaponReload());
        TestEqual(TEXT("The actual reload path equips the missing retained default"), Body->EquippedWeaponName, FString(TEXT("Flamethrower")));
        const int32 DefaultIndex = Body->FindOwnedWeaponIndexByName(TEXT("Flamethrower"));
        if (!TestTrue(TEXT("The missing default receives a real owned record"), Body->OwnedWeapons.IsValidIndex(DefaultIndex))) { return false; }
        TestEqual(TEXT("The -1-style grant uses the selected stock clip variant"),
            Body->OwnedWeapons[DefaultIndex].LoadedAmmo, bMultiplayerTables ? 200 : 100);
        TestEqual(TEXT("Granting a missing default adds no reserve"), Body->OwnedWeapons[DefaultIndex].AmmoCount, 0);
        TestEqual(TEXT("The default is granted only once"), Body->OwnedWeapons.Num(), 2);
        CheckExhaustedLauncher(Body, LauncherIndex);
        Body->UpdateEquippedWeaponReload();
        TestEqual(TEXT("The full default clip remains selected on the following update"), Body->EquippedWeaponIndex, DefaultIndex);
        TestEqual(TEXT("Following update cannot duplicate the default grant"), Body->OwnedWeapons.Num(), 2);
        return true;
    };

    for (const ENetMode Mode : {NM_ListenServer, NM_DedicatedServer})
    {
        FScopedExhaustionWorld Fixture;
        if (!Fixture.Initialize(Mode, InstallRoot, Error)) { AddError(Error); return false; }
        auto* Body = PrepareBody(Fixture);
        if (!TestNotNull(TEXT("A real authority AI body is available"), Body)) { return false; }
        TestEqual(TEXT("Exhaustion uses an actual UE server-mode branch"), Body->GetNetMode(), Mode);
        TestTrue(TEXT("The AI fixture owns authoritative inventory"), Body->HasAuthority());
        for (const ERedFactionAIPipeline Pipeline : {ERedFactionAIPipeline::Original, ERedFactionAIPipeline::Unreal})
        {
            for (const TCHAR* Launcher : {TEXT("Rocket Launcher"), TEXT("shoulder_cannon")})
            {
                if (!CheckMissingDefault(Body, Pipeline, true, Launcher)) { return false; }
                ResetInventory(Body, Pipeline, true);
                const int32 DefaultIndex = Grant(Body, TEXT("12mm handgun"), 21);
                const int32 BetterPreference = Grant(Body, TEXT("heavy_machine_gun"), 120);
                if (!Body->OwnedWeapons.IsValidIndex(DefaultIndex) || !Body->OwnedWeapons.IsValidIndex(BetterPreference)) { return false; }
                Body->OwnedWeapons[DefaultIndex].LoadedAmmo = 3;
                const int32 LauncherIndex = SelectEmptyLauncher(Body, Launcher);
                if (!Body->OwnedWeapons.IsValidIndex(LauncherIndex)) { return false; }
                const int32 InventoryCount = Body->OwnedWeapons.Num();
                TestFalse(TEXT("The existing-default path does not start a launcher reload"), Body->TryStartEquippedWeaponReload());
                TestEqual(TEXT("Reload exhaustion selects the archetype default rather than a higher player preference"), Body->EquippedWeaponIndex, DefaultIndex);
                TestEqual(TEXT("An already-owned default keeps its partially spent magazine"), Body->OwnedWeapons[DefaultIndex].LoadedAmmo, 3);
                TestEqual(TEXT("An already-owned default keeps its actual reserve"), Body->OwnedWeapons[DefaultIndex].AmmoCount, 5);
                TestEqual(TEXT("The higher-preference alternative is not consumed"), Body->OwnedWeapons[BetterPreference].LoadedAmmo, 99);
                TestEqual(TEXT("Selecting an existing default does not add an inventory entry"), Body->OwnedWeapons.Num(), InventoryCount);
                CheckExhaustedLauncher(Body, LauncherIndex);
            }

            ResetInventory(Body, Pipeline, true);
            const int32 Rifle = Grant(Body, TEXT("Assault Rifle"), 42);
            if (!Body->OwnedWeapons.IsValidIndex(Rifle)) { return false; }
            Body->EquippedWeaponIndex = Rifle;
            Body->EquippedWeaponName = TEXT("Assault Rifle");
            Body->OwnedWeapons[Rifle].LoadedAmmo = 0;
            TestFalse(TEXT("Ordinary empty AI reserve still refills before the reload transaction"), Body->TryStartEquippedWeaponReload());
            TestEqual(TEXT("Ordinary AI keeps the same rifle instead of an archetype fallback"), Body->EquippedWeaponIndex, Rifle);
            TestEqual(TEXT("Ordinary AI retains its stock multiplayer reserve refill"), Body->OwnedWeapons[Rifle].AmmoCount, 210);
            TestEqual(TEXT("Ordinary reserve refill does not grant a new default"), Body->OwnedWeapons.Num(), 1);
            TestTrue(TEXT("The next ordinary AI request still starts a reload"), Body->TryStartEquippedWeaponReload());
            Body->CancelEquippedWeaponReload();

            ResetInventory(Body, Pipeline, true);
            const int32 PlayerLauncher = SelectEmptyLauncher(Body, TEXT("Rocket Launcher"));
            if (!Body->OwnedWeapons.IsValidIndex(PlayerLauncher)) { return false; }
            Body->bPreviewEnemy = false;
            TestFalse(TEXT("Player reload cannot grant an AI archetype default"), Body->TryStartEquippedWeaponReload());
            TestEqual(TEXT("The player stays on its empty launcher in this reload path"), Body->EquippedWeaponIndex, PlayerLauncher);
            TestEqual(TEXT("Player rejection adds no weapon"), Body->OwnedWeapons.Num(), 1);
            CheckExhaustedLauncher(Body, PlayerLauncher);
        }
        // A runtime server still selects its default when SP table values are
        // requested; table selection decides the granted clip, not admission.
        if (!CheckMissingDefault(Body, ERedFactionAIPipeline::Original, false, TEXT("Rocket Launcher"))) { return false; }
    }

    FScopedExhaustionWorld Standalone;
    if (!Standalone.Initialize(NM_Standalone, InstallRoot, Error)) { AddError(Error); return false; }
    auto* StandaloneBody = PrepareBody(Standalone);
    if (!StandaloneBody) { return false; }
    TestEqual(TEXT("The control uses real standalone mode"), StandaloneBody->GetNetMode(), NM_Standalone);
    if (!CheckMissingDefault(StandaloneBody, ERedFactionAIPipeline::Original, false, TEXT("Rocket Launcher")) ||
        !CheckMissingDefault(StandaloneBody, ERedFactionAIPipeline::Original, true, TEXT("Rocket Launcher"))) { return false; }

    // RF 0x431DF0 requests the retained default with quantity -1. These stock
    // no-clip/invalid-ammo definitions exercise the separate 0x403AB0 paths;
    // guard1's retained default is deliberately overridden, not represented
    // as an authored guard loadout or support for its native creature/vehicle.
    for (const ERedFactionAIPipeline Pipeline : {ERedFactionAIPipeline::Original, ERedFactionAIPipeline::Unreal})
    {
        for (const bool bMultiplayerTables : {false, true})
        {
            for (const int32 InitialReserve : {0, 5, 20})
            {
                ResetInventory(StandaloneBody, Pipeline, bMultiplayerTables);
                const int32 Handgun = Grant(StandaloneBody, TEXT("12mm handgun"), 21);
                if (!StandaloneBody->OwnedWeapons.IsValidIndex(Handgun)) { return false; }
                StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Grenade");
                const int32 Launcher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
                if (!StandaloneBody->OwnedWeapons.IsValidIndex(Launcher)) { return false; }
                // Retained ammo can outlive ownership. The explicit over-cap
                // input discriminates the selected SP8/MP9 upper clamp.
                if (InitialReserve > 0)
                {
                    StandaloneBody->WeaponAmmoPoolsByKey.Add(TEXT("grenade"), InitialReserve);
                }
                TestFalse(TEXT("A no-clip default takes the actual reload-exhaustion fallback"), StandaloneBody->TryStartEquippedWeaponReload());
                const int32 Grenade = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Grenade"));
                if (!TestTrue(TEXT("The absent no-clip default receives ownership"), StandaloneBody->OwnedWeapons.IsValidIndex(Grenade))) { return false; }
                const int32 ExpectedReserve = InitialReserve == 0 ? 0 : (InitialReserve == 5 ? 4 : (bMultiplayerTables ? 9 : 8));
                TestEqual(TEXT("The actual equip path selects the no-clip default even at zero reserve"), StandaloneBody->EquippedWeaponIndex, Grenade);
                FRedFactionWeaponRuntimeProfile Profile;
                StandaloneBody->GetEquippedWeaponRuntimeProfile(false, Profile);
                TestEqual(TEXT("The runtime parser resolves the real stock Grenade ammo type"), Profile.AmmoType, FString(TEXT("grenade")));
                TestEqual(TEXT("The real stock Grenade has no positive clip"), Profile.ClipSize, 0);
                TestEqual(TEXT("No-clip grant does not fabricate a loaded magazine"), StandaloneBody->OwnedWeapons[Grenade].LoadedAmmo, 0);
                TestEqual(TEXT("Quantity minus one uses the signed lower/selected upper reserve clamps"), StandaloneBody->OwnedWeapons[Grenade].AmmoCount, ExpectedReserve);
                TestEqual(TEXT("The no-clip pickup mirror agrees with the new reserve"), StandaloneBody->OwnedWeapons[Grenade].PickupCount, ExpectedReserve);
                TestTrue(TEXT("A valid ammo type has a reserve pool even when the result is zero"), StandaloneBody->WeaponAmmoPoolsByKey.Contains(TEXT("grenade")));
                TestEqual(TEXT("The authoritative Grenade pool agrees with its owned record"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(TEXT("grenade")), ExpectedReserve);
                TestEqual(TEXT("Granting the no-clip default preserves unrelated shared reserve"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(TEXT("12mm")), 5);
                TestEqual(TEXT("Granting the no-clip default preserves unrelated loaded ammo"), StandaloneBody->OwnedWeapons[Handgun].LoadedAmmo, 16);
                CheckExhaustedLauncher(StandaloneBody, Launcher);
                StandaloneBody->UpdateEquippedWeaponReload();
                TestEqual(TEXT("A later reload update cannot transfer default-grant ammo again"), StandaloneBody->OwnedWeapons[Grenade].AmmoCount, ExpectedReserve);
            }

            ResetInventory(StandaloneBody, Pipeline, bMultiplayerTables);
            const int32 Handgun = Grant(StandaloneBody, TEXT("12mm handgun"), 21);
            if (!StandaloneBody->OwnedWeapons.IsValidIndex(Handgun)) { return false; }
            StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Drill");
            const int32 Launcher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
            if (!StandaloneBody->OwnedWeapons.IsValidIndex(Launcher)) { return false; }
            const TMap<FString, int32> PoolsBeforeDrill = StandaloneBody->WeaponAmmoPoolsByKey;
            TestFalse(TEXT("An ammo-less default takes the actual reload-exhaustion fallback"), StandaloneBody->TryStartEquippedWeaponReload());
            const int32 Drill = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Drill"));
            if (!TestTrue(TEXT("Invalid ammo type does not prevent stock Drill ownership"), StandaloneBody->OwnedWeapons.IsValidIndex(Drill))) { return false; }
            TestEqual(TEXT("The real equip path selects the stock ammo-less default"), StandaloneBody->EquippedWeaponIndex, Drill);
            FRedFactionWeaponRuntimeProfile DrillProfile;
            StandaloneBody->GetEquippedWeaponRuntimeProfile(false, DrillProfile);
            TestTrue(TEXT("The stock Drill's runtime ammo type is empty"), DrillProfile.AmmoType.IsEmpty());
            TestEqual(TEXT("The stock Drill's runtime clip is absent"), DrillProfile.ClipSize, 0);
            TestEqual(TEXT("Ammo-less ownership grants no loaded ammo"), StandaloneBody->OwnedWeapons[Drill].LoadedAmmo, 0);
            TestEqual(TEXT("Ammo-less ownership grants no reserve"), StandaloneBody->OwnedWeapons[Drill].AmmoCount, 0);
            TestEqual(TEXT("Ammo-less ownership grants no pickup count"), StandaloneBody->OwnedWeapons[Drill].PickupCount, 0);
            TestFalse(TEXT("Ammo-less default grant does not fabricate a weapon-name pool"), StandaloneBody->WeaponAmmoPoolsByKey.Contains(TEXT("drill")));
            TestEqual(TEXT("Ammo-less default grant leaves the number of existing pools unchanged"), StandaloneBody->WeaponAmmoPoolsByKey.Num(), PoolsBeforeDrill.Num());
            for (const TPair<FString, int32>& ExistingPool : PoolsBeforeDrill)
            {
                TestTrue(TEXT("Ammo-less grant retains each existing pool identity"), StandaloneBody->WeaponAmmoPoolsByKey.Contains(ExistingPool.Key));
                TestEqual(TEXT("Ammo-less grant retains each existing pool value"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(ExistingPool.Key), ExistingPool.Value);
            }
            TestEqual(TEXT("Ammo-less grant preserves the unrelated handgun magazine"), StandaloneBody->OwnedWeapons[Handgun].LoadedAmmo, 16);
            CheckExhaustedLauncher(StandaloneBody, Launcher);
        }

        for (const int32 InitialReserve : {0, 5, 205})
        {
            ResetInventory(StandaloneBody, Pipeline, true);
            // A real Riot Stick pickup supplies a shared power-cell pool. Its
            // maximum900 legitimately permits more than Cane's maximum200.
            const int32 Riot = Grant(StandaloneBody, TEXT("Riot Stick"), 100 + InitialReserve);
            if (!StandaloneBody->OwnedWeapons.IsValidIndex(Riot)) { return false; }
            TestEqual(TEXT("The actual Riot Stick grant establishes the requested shared reserve"), StandaloneBody->OwnedWeapons[Riot].AmmoCount, InitialReserve);
            StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Capek Cane");
            const int32 Launcher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
            if (!StandaloneBody->OwnedWeapons.IsValidIndex(Launcher)) { return false; }
            TestFalse(TEXT("A shared-pool no-clip default takes actual reload exhaustion"), StandaloneBody->TryStartEquippedWeaponReload());
            const int32 Cane = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Capek Cane"));
            if (!TestTrue(TEXT("The stock Capek Cane is granted"), StandaloneBody->OwnedWeapons.IsValidIndex(Cane))) { return false; }
            const int32 ExpectedReserve = InitialReserve == 0 ? 0 : (InitialReserve == 5 ? 4 : 200);
            TestEqual(TEXT("The stock shared-pool default is actually equipped"), StandaloneBody->EquippedWeaponIndex, Cane);
            TestEqual(TEXT("The Cane resolves the same authored ammo type as Riot Stick"), StandaloneBody->OwnedWeapons[Cane].AmmoType, StandaloneBody->OwnedWeapons[Riot].AmmoType);
            TestEqual(TEXT("The no-clip default subtracts one then clamps to its own maximum"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(TEXT("power_cell")), ExpectedReserve);
            TestEqual(TEXT("The new default's reserve mirror is synchronized"), StandaloneBody->OwnedWeapons[Cane].AmmoCount, ExpectedReserve);
            TestEqual(TEXT("The new default's pickup mirror is synchronized"), StandaloneBody->OwnedWeapons[Cane].PickupCount, ExpectedReserve);
            TestEqual(TEXT("An existing shared weapon's reserve mirror is synchronized"), StandaloneBody->OwnedWeapons[Riot].AmmoCount, ExpectedReserve);
            TestEqual(TEXT("An existing shared weapon's pickup mirror is synchronized"), StandaloneBody->OwnedWeapons[Riot].PickupCount, ExpectedReserve);
            TestEqual(TEXT("Updating shared reserve preserves the existing weapon's full magazine"), StandaloneBody->OwnedWeapons[Riot].LoadedAmmo, 100);
            TestEqual(TEXT("The no-clip Cane receives no loaded magazine"), StandaloneBody->OwnedWeapons[Cane].LoadedAmmo, 0);
            CheckExhaustedLauncher(StandaloneBody, Launcher);
        }

        ResetInventory(StandaloneBody, Pipeline, true);
        const int32 ExistingGrenade = Grant(StandaloneBody, TEXT("Grenade"), 5);
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(ExistingGrenade)) { return false; }
        StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Grenade");
        const int32 ExistingLauncher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(ExistingLauncher)) { return false; }
        TestFalse(TEXT("Selecting an already-owned no-clip default is not a new grant"), StandaloneBody->TryStartEquippedWeaponReload());
        TestEqual(TEXT("The already-owned no-clip default is selected"), StandaloneBody->EquippedWeaponIndex, ExistingGrenade);
        TestEqual(TEXT("Already-owned default keeps all five reserve rounds instead of subtracting one"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(TEXT("grenade")), 5);
        TestEqual(TEXT("Already-owned no-clip reserve mirror is unchanged"), StandaloneBody->OwnedWeapons[ExistingGrenade].AmmoCount, 5);
        TestEqual(TEXT("Already-owned no-clip pickup mirror is unchanged"), StandaloneBody->OwnedWeapons[ExistingGrenade].PickupCount, 5);
        TestEqual(TEXT("Already-owned default selection cannot duplicate ownership"), StandaloneBody->OwnedWeapons.Num(), 2);
        CheckExhaustedLauncher(StandaloneBody, ExistingLauncher);

        for (const int32 OrdinaryPickupCount : {0, -1})
        {
            ResetInventory(StandaloneBody, Pipeline, true);
            // The ordinary pickup ingress still interprets nonpositive count
            // as items.tbl's authored grenades count3, not the RF default grant.
            if (!StandaloneBody->AcquireWeaponInternal(TEXT("Grenade"), TEXT("grenades"),
                FString(), OrdinaryPickupCount, false, false, Error)) { AddError(Error); return false; }
            const int32 Grenade = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Grenade"));
            if (!TestTrue(TEXT("An ordinary nonpositive-count pickup still grants the stock weapon"), StandaloneBody->OwnedWeapons.IsValidIndex(Grenade))) { return false; }
            TestEqual(TEXT("Ordinary nonpositive-count pickup preserves authored count three"), StandaloneBody->OwnedWeapons[Grenade].AmmoCount, 3);
            TestEqual(TEXT("Ordinary pickup retains its authoritative reserve pool"), StandaloneBody->WeaponAmmoPoolsByKey.FindRef(TEXT("grenade")), 3);
        }

        ResetInventory(StandaloneBody, Pipeline, true);
        StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Machine Pistol");
        const int32 MachinePistolLauncher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(MachinePistolLauncher)) { return false; }
        TestFalse(TEXT("Default grant uses the actual Machine Pistol exhaustion path"), StandaloneBody->TryStartEquippedWeaponReload());
        const int32 DefaultMachinePistol = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Machine Pistol"));
        if (!TestTrue(TEXT("The selected Machine Pistol default is owned"), StandaloneBody->OwnedWeapons.IsValidIndex(DefaultMachinePistol))) { return false; }
        TestEqual(TEXT("The actual equip path selects the requested default record"), StandaloneBody->EquippedWeaponIndex, DefaultMachinePistol);
        TestEqual(TEXT("Positive-clip default grants still fill the active multiplayer magazine"), StandaloneBody->OwnedWeapons[DefaultMachinePistol].LoadedAmmo, 64);
        TestEqual(TEXT("Default grant does not fabricate the pickup-only alternate magazine record"), StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Machine Pistol Special")), INDEX_NONE);
        TestEqual(TEXT("Default grant adds only the requested inventory record"), StandaloneBody->OwnedWeapons.Num(), 2);
        CheckExhaustedLauncher(StandaloneBody, MachinePistolLauncher);
        ResetInventory(StandaloneBody, Pipeline, true);
        const int32 OrdinaryMachinePistol = Grant(StandaloneBody, TEXT("Machine Pistol"), 64);
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(OrdinaryMachinePistol)) { return false; }
        TestTrue(TEXT("Ordinary Machine Pistol pickup retains its existing alternate-record side effect"),
            StandaloneBody->OwnedWeapons.IsValidIndex(StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Machine Pistol Special"))));
        StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Machine Pistol");
        StandaloneBody->bMachinePistolSpecialModeActive = true;
        const int32 AliasLauncher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(AliasLauncher)) { return false; }
        TestFalse(TEXT("AI reload exhaustion requests the exact native default identity"), StandaloneBody->TryStartEquippedWeaponReload());
        TestEqual(TEXT("Player special-mode aliases cannot replace an AI archetype default"), StandaloneBody->EquippedWeaponIndex, OrdinaryMachinePistol);
        StandaloneBody->bMachinePistolSpecialModeActive = false;
        ResetInventory(StandaloneBody, Pipeline, true);
        StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Remote Charge");
        const int32 ChargeLauncher = SelectEmptyLauncher(StandaloneBody, TEXT("Rocket Launcher"));
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(ChargeLauncher)) { return false; }
        TestFalse(TEXT("The actual AI default grant can select an empty Remote Charge"), StandaloneBody->TryStartEquippedWeaponReload());
        TestEqual(TEXT("Player detonator substitution cannot change the native AI default identity"), StandaloneBody->EquippedWeaponName, FString(TEXT("Remote Charge")));
        TestEqual(TEXT("Exact AI selection does not fabricate the pickup-only detonator companion"), StandaloneBody->FindOwnedWeaponIndexByName(TEXT("Remote Charge Detonator")), INDEX_NONE);
        TestEqual(TEXT("Remote Charge default recovery adds exactly one owned weapon"), StandaloneBody->OwnedWeapons.Num(), 2);
    }
    // Failed-fire recovery is distinct from reload. In particular Grenade and
    // HEAP have no magazine, so the reload path can never recover them.
    const auto SelectEmptyFireWeapon = [&](ARedFactionBrowserCharacter* Body, const TCHAR* Name) -> int32
    {
        const int32 Index = Grant(Body, Name, 1);
        if (!Body->OwnedWeapons.IsValidIndex(Index)) { return INDEX_NONE; }
        Body->EquippedWeaponIndex = Index;
        Body->EquippedWeaponName = Name;
        Body->OwnedWeapons[Index].LoadedAmmo = 0;
        Body->OwnedWeapons[Index].AmmoCount = 0;
        Body->OwnedWeapons[Index].PickupCount = 0;
        for (auto& Pool : Body->WeaponAmmoPoolsByKey) { Pool.Value = 0; }
        Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Body->NextPrimaryFireAllowedTimeSeconds = 0.0;
        Body->NextAltFireAllowedTimeSeconds = 0.0;
        return Index;
    };
    for (const ERedFactionAIPipeline Pipeline : {ERedFactionAIPipeline::Original, ERedFactionAIPipeline::Unreal})
    {
        for (const bool bMultiplayerTables : {false, true})
        {
            for (const TCHAR* Weapon : {TEXT("Grenade"), TEXT("Rocket Launcher"), TEXT("shoulder_cannon"), TEXT("HEAP")})
            {
                for (const bool bDefaultAlreadyOwned : {false, true})
                {
                    ResetInventory(StandaloneBody, Pipeline, bMultiplayerTables);
                    if (bDefaultAlreadyOwned)
                    {
                        const int32 Default = Grant(StandaloneBody, TEXT("12mm handgun"), 21);
                        if (!StandaloneBody->OwnedWeapons.IsValidIndex(Default)) { return false; }
                        StandaloneBody->OwnedWeapons[Default].LoadedAmmo = 3;
                    }
                    const int32 FailedIndex = SelectEmptyFireWeapon(StandaloneBody, Weapon);
                    if (!StandaloneBody->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
                    StandaloneBody->bPreviewEnemyWeaponBurstActive = true;
                    StandaloneBody->PreviewEnemyBurstRoundsRemaining = 2;
                    StandaloneBody->ActivePreviewEnemyBurstWeaponName = Weapon;
                    StandaloneBody->EquippedWeaponLoopFireHoldSeconds = 1.0f;
                    FRedFactionWeaponRuntimeProfile Applied;
                    Applied.WeaponName = TEXT("not_applied");
                    TestFalse(TEXT("A depleted fire request remains failed even when recovery equips another weapon"),
                        StandaloneBody->ConsumeEquippedWeaponFireCost(false, &Applied, Error));
                    TestEqual(TEXT("The failed request does not return a launch profile"), Applied.WeaponName, FString(TEXT("not_applied")));
                    TestEqual(TEXT("The failed-fire path selects the real archetype default"), StandaloneBody->EquippedWeaponName, FString(TEXT("12mm handgun")));
                    const int32 Default = StandaloneBody->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
                    if (!TestTrue(TEXT("The default is represented by an owned weapon"), StandaloneBody->OwnedWeapons.IsValidIndex(Default))) { return false; }
                    TestEqual(TEXT("Recovery preserves existing default ammo or grants the missing full clip"),
                        StandaloneBody->OwnedWeapons[Default].LoadedAmmo, bDefaultAlreadyOwned ? 3 : 16);
                    TestEqual(TEXT("Recovery creates no unrelated inventory records"), StandaloneBody->OwnedWeapons.Num(), 2);
                    CheckExhaustedLauncher(StandaloneBody, FailedIndex);
                    TestFalse(TEXT("The rejected weapon's burst is retired"), StandaloneBody->bPreviewEnemyWeaponBurstActive);
                    TestEqual(TEXT("The rejected weapon's loop hold is retired"), StandaloneBody->EquippedWeaponLoopFireHoldSeconds, 0.0f);
                    TestEqual(TEXT("Live selection references the granted or preserved inventory entry"),
                        StandaloneBody->EquippedWeaponIndex, Default);
                }
            }
        }
    }
    // An empty clip with retained reserves must reach reload, not default selection.
    ResetInventory(StandaloneBody, ERedFactionAIPipeline::Original, false);
    int32 FailedIndex = SelectEmptyFireWeapon(StandaloneBody, TEXT("Rocket Launcher"));
    if (!StandaloneBody->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
    for (auto& Pool : StandaloneBody->WeaponAmmoPoolsByKey) { Pool.Value = 2; }
    StandaloneBody->OwnedWeapons[FailedIndex].AmmoCount = 2;
    TestFalse(TEXT("An empty magazine cannot launch despite retained reserve"), StandaloneBody->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
    TestEqual(TEXT("Positive reserve keeps the launcher selected for reload"), StandaloneBody->EquippedWeaponIndex, FailedIndex);
    TestEqual(TEXT("Positive reserve does not grant a default"), StandaloneBody->OwnedWeapons.Num(), 1);
    for (const TCHAR* Weapon : {TEXT("Assault Rifle"), TEXT("Rocket Launcher")})
    {
        ResetInventory(StandaloneBody, ERedFactionAIPipeline::Original, false);
        FailedIndex = SelectEmptyFireWeapon(StandaloneBody, Weapon);
        if (!StandaloneBody->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
        // Player failure must remain under the independent player autoswitch owner.
        StandaloneBody->bPreviewEnemy = FCString::Stricmp(Weapon, TEXT("Assault Rifle")) == 0;
        TestFalse(TEXT("Control fire requests fail on their empty inventory"), StandaloneBody->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
        TestEqual(TEXT("Ordinary AI and player failure do not use this recovery branch"), StandaloneBody->EquippedWeaponIndex, FailedIndex);
        TestEqual(TEXT("Control failure grants no default"), StandaloneBody->OwnedWeapons.Num(), 1);
    }
    ResetInventory(StandaloneBody, ERedFactionAIPipeline::Original, false);
    FailedIndex = SelectEmptyFireWeapon(StandaloneBody, TEXT("Grenade"));
    StandaloneBody->LoadedArchetypeDefaultPrimaryWeaponName.Reset();
    TestFalse(TEXT("A missing authored default cannot turn a rejected fire into success"), StandaloneBody->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
    TestEqual(TEXT("Missing authored defaults do not fabricate a replacement"), StandaloneBody->OwnedWeapons.Num(), 1);
    TestTrue(TEXT("Failed recovery returns its diagnostic"), Error.Contains(TEXT("Default-weapon recovery failed")));
    for (const ENetMode Mode : {NM_ListenServer, NM_DedicatedServer})
    {
        FScopedExhaustionWorld Network;
        if (!Network.Initialize(Mode, InstallRoot, Error)) { AddError(Error); return false; }
        auto* Body = PrepareBody(Network);
        if (!Body) { return false; }
        ResetInventory(Body, ERedFactionAIPipeline::Original, true);
        FailedIndex = SelectEmptyFireWeapon(Body, TEXT("Grenade"));
        if (!Body->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
        TestFalse(TEXT("Network failed fire does not dispatch the standalone default helper"), Body->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
        TestEqual(TEXT("Unregistered selection does not grant the chosen weapon"), Body->OwnedWeapons.Num(), 1);
        TestEqual(TEXT("The unregistered selector selects stock registry ID3"), Body->EquippedWeaponName, FString(TEXT("12mm handgun")));
        TestEqual(TEXT("An unowned selection does not pretend to own an inventory entry"), Body->EquippedWeaponIndex, INDEX_NONE);
        TestTrue(TEXT("Unowned selection builds the real authored weapon geometry"), Body->EquippedWeaponMeshComponent && Body->EquippedWeaponMeshComponent->GetNumSections() > 0);
        TestFalse(TEXT("Selecting an unowned handgun cannot fire it"), Body->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
        TestEqual(TEXT("Rejected unowned fire still grants no ammo or ownership"), Body->OwnedWeapons.Num(), 1);
        for (const int32 LoadedDefault : {0, 3})
        {
            ResetInventory(Body, ERedFactionAIPipeline::Original, true);
            Body->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Flamethrower");
            const int32 Default = Grant(Body, TEXT("12mm handgun"), 21);
            if (!Body->OwnedWeapons.IsValidIndex(Default)) { return false; }
            Body->OwnedWeapons[Default].LoadedAmmo = LoadedDefault;
            FailedIndex = SelectEmptyFireWeapon(Body, TEXT("Assault Rifle"));
            if (!Body->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
            TestFalse(TEXT("Ordinary multiplayer AI exhaustion reaches forced selection"), Body->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
            TestEqual(TEXT("Unregistered selection ignores the archetype default and player preference"), Body->EquippedWeaponIndex, Default);
            TestEqual(TEXT("ID3 selection does not refill even an empty selected magazine"), Body->OwnedWeapons[Default].LoadedAmmo, LoadedDefault);
            TestEqual(TEXT("Selection does not grant the differing archetype default"), Body->OwnedWeapons.Num(), 2);
            TestFalse(TEXT("Selecting ID3 again is an idempotent no-change result"), Body->TrySelectUnregisteredAIWeaponAfterFailedFire(Error));
            TestTrue(TEXT("Idempotent selection is not a load failure"), Error.IsEmpty());
        }
        ResetInventory(Body, ERedFactionAIPipeline::Original, true);
        FailedIndex = SelectEmptyFireWeapon(Body, TEXT("Grenade"));
        Body->CharacterMetadata.bHumanoidEntityClass = false;
        TestFalse(TEXT("A nonhumanoid failed fire cannot use the humanoid selector"), Body->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
        TestEqual(TEXT("Nonhumanoid selection is preserved"), Body->EquippedWeaponIndex, FailedIndex);
    }
    FScopedExhaustionWorld SplitScreen;
    if (!SplitScreen.Initialize(NM_Standalone, InstallRoot, Error)) { AddError(Error); return false; }
    SplitScreen.Instance->AddLocalPlayer(NewObject<ULocalPlayer>(GEngine), FPlatformUserId::CreateFromInternalId(0));
    SplitScreen.Instance->AddLocalPlayer(NewObject<ULocalPlayer>(GEngine), FPlatformUserId::CreateFromInternalId(1));
    auto* SplitBody = PrepareBody(SplitScreen);
    if (!SplitBody) { return false; }
    ResetInventory(SplitBody, ERedFactionAIPipeline::Original, true);
    SplitBody->LoadedArchetypeDefaultPrimaryWeaponName = TEXT("Flamethrower");
    FailedIndex = SelectEmptyFireWeapon(SplitBody, TEXT("Grenade"));
    if (!SplitBody->OwnedWeapons.IsValidIndex(FailedIndex)) { return false; }
    TestEqual(TEXT("The split-screen fixture has two actual local players"), SplitScreen.Instance->GetNumLocalPlayers(), 2);
    TestFalse(TEXT("Split-screen exhausted fire remains rejected"), SplitBody->ConsumeEquippedWeaponFireCost(false, nullptr, Error));
    TestEqual(TEXT("Standalone split-screen dispatches ID3 selection rather than an archetype grant"), SplitBody->EquippedWeaponName, FString(TEXT("12mm handgun")));
    TestEqual(TEXT("Split-screen does not grant selected ownership"), SplitBody->OwnedWeapons.Num(), 1);
    AddInfo(TEXT("Exercises actual stock grants, reload exhaustion and weapon equip in listen/dedicated/standalone modes for both AI pipelines. Default no-clip grant covers signed reserve subtraction/clamps, shared-pool synchronization, ammo-less ownership and unchanged ordinary pickup semantics. Selected empty magazines, retained reserve seeds and non-guard default descriptors are explicit fixture inputs. No socket transport, native creature/vehicle support or registered eight-entry fire selector is claimed."));
    return !HasAnyErrors();
}
#endif
