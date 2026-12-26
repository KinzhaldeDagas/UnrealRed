#include "RedFactionBrowserCharacter.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAILauncherReloadRuntimeTest,
    "UnrealRed.Weapon.AILauncherReloadRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAILauncherReloadRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("AILauncherReloadRuntime requires -RFInstallDir=<selected installation>."));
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
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    FString Error;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("Launcher reload world initialization failed.") : Error);
        return false;
    }
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    auto* SourceLevel = RedFactionRealLevelTest::SpawnDisplacedRetailLevel(Fixture.World, DisplacedLevelError);
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"), SourceLevel)) { AddError(DisplacedLevelError); return false; }
    auto* Body = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("A real authority body owns the reload transaction"), Body)) { return false; }

    // Load a real body so the exhaustion path can select its retained class
    // default through ordinary weapon/animation loading, without a test-only
    // replacement for EquipOwnedWeaponByIndex. No world or actor ticks run.
    FRedFactionLevelEntity Source;
    Source.EntityUid = 9401;
    Source.ClassName = TEXT("guard1");
    Source.PrimaryWeapon = TEXT("none");
    Source.SecondaryWeapon = TEXT("none");
    if (!TestTrue(TEXT("An exact authored guard can be prepared"),
            Body->PrepareAuthoredEntity(Source, ERedFactionAIPipeline::Original, Error)) ||
        !TestTrue(TEXT("The real guard body and its default weapon metadata load"), Body->RefreshRedFactionVisual()))
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("The guard is bound to its level entity"),
        RedFactionRealLevelTest::BindSourceEntity(SourceLevel, Body, Source))) { return false; }
    TestEqual(TEXT("The source guard retains its actual archetype default"),
        Body->LoadedArchetypeDefaultPrimaryWeaponName, FString(TEXT("12mm handgun")));

    const auto SelectWeapon = [&](const TCHAR* Name, const int32 Count,
        const bool bAI, const ERedFactionAIPipeline Pipeline)
    {
        Body->CancelEquippedWeaponReload();
        Body->OwnedWeapons.Reset();
        Body->WeaponAmmoPoolsByKey.Reset();
        Body->EquippedWeaponIndex = INDEX_NONE;
        Body->EquippedWeaponName.Reset();
        Body->EquippedWeaponResolvedMeshFileName.Reset();
        Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
        Body->bPreviewEnemy = bAI;
        Body->AIPipeline = Pipeline;
        Body->bUseMultiplayerWeaponRules = false;
        Body->bPlayerWeaponHolstered = false;
        Body->bCombatDead = false;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100.0f;
        if (!Body->AcquireWeaponInternal(Name, FString(), FString(), Count, false, false, Error))
        {
            AddError(Error);
            return false;
        }
        Body->EquippedWeaponIndex = Body->FindOwnedWeaponIndexByName(Name);
        if (!Body->OwnedWeapons.IsValidIndex(Body->EquippedWeaponIndex)) { return false; }
        Body->EquippedWeaponName = Body->OwnedWeapons[Body->EquippedWeaponIndex].WeaponName;
        return true;
    };
    const auto FinishReload = [&]()
    {
        // This fixture exercises the ammunition owner. Optional clip debris
        // has independent coverage and is not presented by this unstarted body.
        Body->WeaponReloadClipEjectTimeSeconds = 0.0;
        Fixture.World->TimeSeconds = Body->WeaponReloadCompletionTimeSeconds + 0.01;
        Body->UpdateEquippedWeaponReload();
    };
    const auto CheckReserve = [&](const TCHAR* Label, const int32 Expected)
    {
        const FRedFactionOwnedWeapon& Weapon = Body->OwnedWeapons[Body->EquippedWeaponIndex];
        TestEqual(Label, Weapon.AmmoCount, Expected);
        TestEqual(TEXT("The pickup-facing reserve cache follows the same committed count"), Weapon.PickupCount, Expected);
        if (TestEqual(TEXT("The single-weapon fixture has one actual shared reserve pool"), Body->WeaponAmmoPoolsByKey.Num(), 1))
        {
            for (const auto& Pool : Body->WeaponAmmoPoolsByKey)
            {
                TestEqual(TEXT("The real reserve pool agrees with the owned record"), Pool.Value, Expected);
            }
        }
    };

    for (const ERedFactionAIPipeline Pipeline : {ERedFactionAIPipeline::Original, ERedFactionAIPipeline::Unreal})
    {
        if (!SelectWeapon(TEXT("Rocket Launcher"), 13, true, Pipeline)) { return false; }
        const int32 Rocket = Body->EquippedWeaponIndex;
        TestEqual(TEXT("Stock rocket pickup fills the authored six-round magazine"), Body->OwnedWeapons[Rocket].LoadedAmmo, 6);
        CheckReserve(TEXT("Pickup excess supplies seven reserve rockets"), 7);
        Body->OwnedWeapons[Rocket].LoadedAmmo = 0;
        const double Start = Fixture.World->GetTimeSeconds();
        if (!TestTrue(TEXT("Empty AI rocket magazine admits a real reload"), Body->TryStartEquippedWeaponReload())) { return false; }
        TestEqual(TEXT("Full launcher reload stages six rounds"), Body->PendingReloadLoadedAmmo, 6);
        TestEqual(TEXT("AI launcher reload stages the depleted reserve"), Body->PendingReloadReserveAmmo, 1);
        TestTrue(TEXT("The existing authored reload deadline is unchanged"),
            FMath::IsNearlyEqual(Body->WeaponReloadCompletionTimeSeconds - Start, 1.7 * 0.6666, 0.0001));
        Body->UpdateEquippedWeaponReload();
        TestEqual(TEXT("Standalone admission does not commit the magazine early"), Body->OwnedWeapons[Rocket].LoadedAmmo, 0);
        CheckReserve(TEXT("Standalone admission does not spend live reserve before its deadline"), 7);
        const double Deadline = Body->WeaponReloadCompletionTimeSeconds;
        TestFalse(TEXT("An active launcher reload cannot be started twice"), Body->TryStartEquippedWeaponReload());
        TestEqual(TEXT("Rejected repeat retains the original deadline"), Body->WeaponReloadCompletionTimeSeconds, Deadline);
        FinishReload();
        TestEqual(TEXT("Completion fills the actual rocket magazine"), Body->OwnedWeapons[Rocket].LoadedAmmo, 6);
        CheckReserve(TEXT("Completion spends six reserve rockets exactly once"), 1);
        TestEqual(TEXT("Completion releases reload ownership"), Body->ReloadWeaponIndex, INDEX_NONE);
        Body->UpdateEquippedWeaponReload();
        CheckReserve(TEXT("A later update cannot double-spend a completed reload"), 1);

        Body->OwnedWeapons[Rocket].LoadedAmmo = 0;
        if (!TestTrue(TEXT("The last reserve rocket admits a partial reload"), Body->TryStartEquippedWeaponReload())) { return false; }
        TestEqual(TEXT("A partial launcher reload stages only the final available round"), Body->PendingReloadLoadedAmmo, 1);
        TestEqual(TEXT("Partial launcher reload can actually exhaust its reserve"), Body->PendingReloadReserveAmmo, 0);
        FinishReload();
        TestEqual(TEXT("The committed partial magazine has one round"), Body->OwnedWeapons[Rocket].LoadedAmmo, 1);
        CheckReserve(TEXT("The final reserve rocket is consumed"), 0);
        Body->OwnedWeapons[Rocket].LoadedAmmo = 0;
        TestFalse(TEXT("The next exhausted request switches instead of fabricating launcher reserve"), Body->TryStartEquippedWeaponReload());
        TestEqual(TEXT("Normal depletion reaches the actual archetype-owned fallback"), Body->EquippedWeaponName, FString(TEXT("12mm handgun")));
        const int32 DefaultWeapon = Body->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
        if (!TestTrue(TEXT("Exhaustion grants the missing default weapon"), Body->OwnedWeapons.IsValidIndex(DefaultWeapon))) { return false; }
        TestEqual(TEXT("The missing default receives exactly its stock full magazine"), Body->OwnedWeapons[DefaultWeapon].LoadedAmmo, 16);
        TestEqual(TEXT("Fallback does not invent default-weapon reserve"), Body->OwnedWeapons[DefaultWeapon].AmmoCount, 0);
        TestEqual(TEXT("The exhausted launcher remains empty"), Body->OwnedWeapons[Rocket].LoadedAmmo, 0);
        TestEqual(TEXT("The exhausted launcher reserve is not replenished"), Body->OwnedWeapons[Rocket].AmmoCount, 0);

        if (!SelectWeapon(TEXT("shoulder_cannon"), 3, true, Pipeline)) { return false; }
        Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo = 0;
        if (!TestTrue(TEXT("Fusion launcher admits its stock one-round reload"), Body->TryStartEquippedWeaponReload())) { return false; }
        TestEqual(TEXT("Fusion reload stages one loaded round"), Body->PendingReloadLoadedAmmo, 1);
        TestEqual(TEXT("The distinct Fusion identity also depletes AI reserve"), Body->PendingReloadReserveAmmo, 1);
        Body->CancelEquippedWeaponReload();
        TestEqual(TEXT("Cancellation grants no staged round"), Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo, 0);
        CheckReserve(TEXT("Cancellation leaves the original two reserve shells"), 2);
        if (!TestTrue(TEXT("Cancelled Fusion reload can be admitted afresh"), Body->TryStartEquippedWeaponReload())) { return false; }
        FinishReload();
        TestEqual(TEXT("Fusion completion loads its one round"), Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo, 1);
        CheckReserve(TEXT("Fusion completion spends exactly one reserve shell"), 1);

        if (!SelectWeapon(TEXT("Assault Rifle"), 84, true, Pipeline)) { return false; }
        Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo = 0;
        if (!TestTrue(TEXT("Ordinary AI rifle reload still starts"), Body->TryStartEquippedWeaponReload())) { return false; }
        TestEqual(TEXT("Ordinary AI preserves its pending reserve"), Body->PendingReloadReserveAmmo, 42);
        FinishReload();
        TestEqual(TEXT("Ordinary AI still fills its stock rifle magazine"), Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo, 42);
        CheckReserve(TEXT("Ordinary AI reserve remains non-depleting"), 42);

        if (!SelectWeapon(TEXT("Assault Rifle"), 42, true, Pipeline)) { return false; }
        Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo = 0;
        TestFalse(TEXT("Ordinary AI empty reserve is replenished in a separate update"), Body->TryStartEquippedWeaponReload());
        TestEqual(TEXT("Reserve-only refill does not start a transaction"), Body->ReloadWeaponIndex, INDEX_NONE);
        FRedFactionHUDStatusSnapshot RifleAmmo;
        Body->GetRetailHUDStatusSnapshot(RifleAmmo);
        TestEqual(TEXT("The stock rifle exposes its authored standalone reserve capacity"), RifleAmmo.MaximumAmmo, 200);
        CheckReserve(TEXT("Ordinary AI retains its authored maximum-ammo refill"), 200);
        TestTrue(TEXT("The following ordinary AI request can start its reload"), Body->TryStartEquippedWeaponReload());
        Body->CancelEquippedWeaponReload();
    }

    if (!SelectWeapon(TEXT("Rocket Launcher"), 13, false, ERedFactionAIPipeline::Original)) { return false; }
    Body->OwnedWeapons[Body->EquippedWeaponIndex].LoadedAmmo = 0;
    if (!TestTrue(TEXT("Player launcher reload remains admitted"), Body->TryStartEquippedWeaponReload())) { return false; }
    TestEqual(TEXT("The preexisting player reserve policy is unchanged"), Body->PendingReloadReserveAmmo, 1);
    FinishReload();
    CheckReserve(TEXT("Player completion still spends six reserve rockets"), 1);
    AddInfo(TEXT("Uses real stock grants, shared reload admission/timestamp completion and archetype fallback in standalone. Selection and spent magazines are fixture inputs; no firing, animation completion, network authority commit or multiplayer fallback is claimed."));
    return !HasAnyErrors();
}
#endif
