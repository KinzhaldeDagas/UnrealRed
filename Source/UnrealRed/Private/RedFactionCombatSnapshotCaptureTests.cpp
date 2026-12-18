#include "RedFactionBrowserCharacter.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "RedFactionInstallSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include <cmath>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionCombatSnapshotCaptureRuntimeTest,
    "UnrealRed.Weapon.CharacterCombatSnapshotCaptureRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCombatSnapshotCaptureRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("CombatSnapshotCaptureRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedCombatWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedCombatWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_snapshot_capture_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("Combat fixture initialization failed.") : Error);
        return false;
    }
    Fixture.World->WorldType = EWorldType::PIE;
    Fixture.World->SetPlayInEditorInitialNetMode(NM_DedicatedServer);
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    Fixture.World->TimeSeconds = 100.0;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(Fixture.World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
    if (!TestNotNull(TEXT("Combat damage target spawned"), Target)) { return false; }
    if (!TestTrue(TEXT("Selected-install character has initialized combat state"),
        Target->HasActorBegunPlay() && Target->IsAltAICombatTargetAvailable())) { return false; }
    Target->SetActorTickEnabled(false);
    TestEqual(TEXT("Capture fixture uses a dedicated-server role"), Target->GetNetMode(), NM_DedicatedServer);
    Target->OwnedWeapons.Reset();
    Target->WeaponAmmoPoolsByKey.Reset();
    FRedFactionOwnedWeapon Weapon;
    Weapon.WeaponName = TEXT("Assault Rifle");
    Weapon.AmmoType = TEXT("5.56mm");
    Weapon.AmmoCount = 5;
    Weapon.LoadedAmmo = 12;
    Target->OwnedWeapons.Add(Weapon);
    Target->WeaponAmmoPoolsByKey.Add(TEXT("5.56mm"), 80);
    Target->EquippedWeaponName = Weapon.WeaponName;
    Target->EquippedWeaponIndex = 0;
    Target->CurrentLife = Target->MaximumLife = 100;
    Target->CurrentArmor = 0;
    Target->CommitAuthoritativeCombatSnapshot(true);
    uint32 Revision = Target->AuthoritativeCombatSnapshot.Revision;
    TestEqual(TEXT("Initial capture reads the shared reserve"),
        Target->AuthoritativeCombatSnapshot.OwnedWeapons[0].ReserveAmmo, 80);
    const auto* Payload = Target->AuthoritativeCombatSnapshot.OwnedWeapons.GetData();
    for (int32 Index = 0; Index < 100; ++Index) { Target->CommitAuthoritativeCombatSnapshot(); }
    TestEqual(TEXT("Unchanged captures retain the revision"), Target->AuthoritativeCombatSnapshot.Revision, Revision);
    TestTrue(TEXT("Unchanged captures retain the published inventory storage"),
        Target->AuthoritativeCombatSnapshot.OwnedWeapons.GetData() == Payload);
    Target->CurrentLife = 90;
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Life change publishes a new revision"), Target->AuthoritativeCombatSnapshot.Revision, ++Revision);
    TestEqual(TEXT("Life-only change retains a complete inventory"), Target->AuthoritativeCombatSnapshot.OwnedWeapons.Num(), 1);
    TestEqual(TEXT("Life-only change preserves reserve"), Target->AuthoritativeCombatSnapshot.OwnedWeapons[0].ReserveAmmo, 80);
    Target->WeaponAmmoPoolsByKey[TEXT("5.56mm")] = 79;
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Reserve-only change publishes"), Target->AuthoritativeCombatSnapshot.Revision, ++Revision);
    TestEqual(TEXT("Reserve-only change reaches payload"), Target->AuthoritativeCombatSnapshot.OwnedWeapons[0].ReserveAmmo, 79);
    Target->OwnedWeapons[0].LoadedAmmo = 11;
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Loaded-only change publishes"), Target->AuthoritativeCombatSnapshot.Revision, ++Revision);
    Target->ReloadWeaponIndex = 0;
    Target->PendingReloadLoadedAmmo = 30;
    Target->PendingReloadReserveAmmo = 60;
    Target->WeaponReloadCompletionTimeSeconds = 150.0;
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Reload-only change publishes"), Target->AuthoritativeCombatSnapshot.Revision, ++Revision);
    TestEqual(TEXT("Reusable inventory keeps a valid reload index"), Target->AuthoritativeCombatSnapshot.ReloadWeaponIndex, 0);
    Target->EquippedWeaponIndex = INDEX_NONE;
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Name recovery preserves an equivalent selected index"), Target->AuthoritativeCombatSnapshot.Revision, Revision);
    TestEqual(TEXT("Name recovery resolves through the reused inventory"), Target->AuthoritativeCombatSnapshot.EquippedWeaponIndex, 0);
    Target->CommitAuthoritativeCombatSnapshot(true);
    TestEqual(TEXT("Forced corrections still advance unchanged payloads"), Target->AuthoritativeCombatSnapshot.Revision, ++Revision);
    TestEqual(TEXT("Forced correction contains full inventory"), Target->AuthoritativeCombatSnapshot.OwnedWeapons.Num(), 1);
    Target->AuthoritativeCombatSnapshot.Revision = MAX_uint32;
    Target->CommitAuthoritativeCombatSnapshot(true);
    TestEqual(TEXT("Forced correction skips revision zero on wrap"), Target->AuthoritativeCombatSnapshot.Revision, 1u);
    Target->OwnedWeapons.Reset();
    Target->CommitAuthoritativeCombatSnapshot();
    TestEqual(TEXT("Inventory removal clears the serialized payload"), Target->AuthoritativeCombatSnapshot.OwnedWeapons.Num(), 0);
    TestEqual(TEXT("Inventory removal clears reload index"), Target->AuthoritativeCombatSnapshot.ReloadWeaponIndex, INDEX_NONE);
    TestEqual(TEXT("Inventory removal clears pending reload"), Target->AuthoritativeCombatSnapshot.PendingReloadLoadedAmmo, 0);
    TestEqual(TEXT("Inventory removal clears selected index"), Target->AuthoritativeCombatSnapshot.EquippedWeaponIndex, INDEX_NONE);
    // Exercise the same authority body classification used by the LAN bot
    // controller. Preview-only bodies remain outside this network stream.
    Revision = Target->AuthoritativeCombatSnapshot.Revision;
    Target->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    Target->CurrentLife = 70;
    Target->CommitAuthoritativeCombatSnapshot(true);
    TestEqual(TEXT("An ordinary preview body does not publish combat state"),
        Target->AuthoritativeCombatSnapshot.Revision, Revision);
    Target->ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill::Hard);
    Target->CommitAuthoritativeCombatSnapshot(true);
    TestEqual(TEXT("A configured LAN bot publishes its initialized health"),
        Target->AuthoritativeCombatSnapshot.CurrentLife, 70.0f);
    TestTrue(TEXT("The LAN bot correction advances the published revision"),
        Target->AuthoritativeCombatSnapshot.Revision != Revision);
    Target->ApplyDecodedWeaponDamage(20,TEXT("energy"),nullptr,Error);
    TestEqual(TEXT("Normal LAN bot damage reaches the authoritative stream"),
        Target->AuthoritativeCombatSnapshot.CurrentLife, 50.0f);
    Target->ApplyDecodedWeaponDamage(100,TEXT("energy"),nullptr,Error);
    TestTrue(TEXT("LAN bot death reaches the authoritative stream"),
        Target->AuthoritativeCombatSnapshot.bCombatDead);
    return !HasAnyErrors();
}
#endif
