#include "RedFactionBrowserCharacter.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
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
    FRedFactionArmorDamageRuntimeTest,
    "UnrealRed.Combat.ArmorDamageRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionArmorDamageRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ArmorDamageRuntime requires -RFInstallDir=<selected installation>."));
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_armor_damage_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!Fixture.World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("Combat fixture initialization failed.") : Error);
        return false;
    }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    Fixture.World->TimeSeconds = 100.0;
    // Damage admission requires a COMMON body identity, which is only issued
    // once an imported level has published geometry.
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(Fixture.World, Error))) { AddError(Error); return false; }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
    if (!TestNotNull(TEXT("Combat damage target spawned"), Target)) { return false; }
    if (!TestTrue(TEXT("Selected-install character has initialized combat state"),
        Target->HasActorBegunPlay() && Target->IsAltAICombatTargetAvailable())) { return false; }
    Target->SetActorTickEnabled(false);
    // Exercise the real damage entry and pool mutation. The default context
    // represents unlocated damage; collision-region multipliers are tested elsewhere.
    const auto Check = [&](const TCHAR* Label, const FString& Type, float Armor,
        float Factor, float ExpectedArmor, float ExpectedLife, bool bMultiplayer = false,
        bool bSelfDamage = false)
    {
        Target->CurrentLife = Target->MaximumLife = 500.0f;
        Target->CurrentArmor = Target->MaximumArmor = Armor;
        Target->CharacterDamageTypeFactors.Reset();
        if (!Type.IsEmpty()) { Target->CharacterDamageTypeFactors.Add(Type, Factor); }
        Target->SetWeaponMultiplayerRules(bMultiplayer);
        FString DamageError;
        TestTrue(FString(Label) + TEXT(" accepted"), Target->ApplyDecodedWeaponDamage(
            100.0f, Type, bSelfDamage ? Target : nullptr, DamageError));
        TestTrue(FString(Label) + TEXT(" armor"), FMath::IsNearlyEqual(Target->CurrentArmor, ExpectedArmor, 0.0001f));
        TestTrue(FString(Label) + TEXT(" life"), FMath::IsNearlyEqual(Target->CurrentLife, ExpectedLife, 0.0001f));
    };
    // RF 0x4221E0 and its caller 0x421C69-0x421C9A: armor absorbs
    // 52 percent for ordinary types; only the remainder goes to life.
    for (const TCHAR* Type : { TEXT("bash"), TEXT("bullet"), TEXT("armor piercing bullet"),
        TEXT("explosive"), TEXT("acid"), TEXT("scalding"), TEXT("") })
    {
        Check(Type, Type, 100.0f, 1.0f, 48.0f, 452.0f);
    }
    Check(TEXT("Armor depletion spills into life"), TEXT("bullet"), 10, 1, 0, 410);
    Check(TEXT("No armor"), TEXT("bullet"), 0, 1, 0, 400);
    Check(TEXT("Fire full absorption"), TEXT("fire"), 150, 1, 50, 500);
    Check(TEXT("Fire depleted armor"), TEXT("fire"), 10, 1, 0, 410);
    Check(TEXT("Energy bypass"), TEXT("energy"), 100, 1, 100, 400);
    Check(TEXT("Electrical bypass"), TEXT("electrical"), 100, 1, 100, 400);
    Check(TEXT("Entity factor precedes absorption"), TEXT("bullet"), 200, 1.5f, 122, 428);
    Check(TEXT("Energy entity factor"), TEXT("energy"), 100, 1.5f, 100, 350);
    Check(TEXT("Immune entity"), TEXT("bullet"), 100, 0, 100, 500);
    // The separate multiplayer two-damage-per-armor path remains unchanged.
    Check(TEXT("MP absorption"), TEXT("bullet"), 100, 9, 50, 500, true);
    Check(TEXT("MP spill"), TEXT("energy"), 25, 9, 0, 450, true);
    Check(TEXT("MP self damage"), TEXT("bullet"), 25, 9, 0, 475, true, true);
    // A fresh real actor per lethal case preserves the actual death transition
    // and avoids resetting dead-body state merely to reuse the test target.
    const auto CheckLethalBoundary = [&](const TCHAR* Label, float InitialLife, bool bMultiplayer,
        bool bExpectedDead)
    {
        auto* BoundaryTarget = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
        if (!TestNotNull(FString(Label) + TEXT(" target"), BoundaryTarget)) { return; }
        BoundaryTarget->SetActorTickEnabled(false);
        BoundaryTarget->CurrentLife = BoundaryTarget->MaximumLife = InitialLife;
        BoundaryTarget->CurrentArmor = BoundaryTarget->MaximumArmor = 0.0f;
        BoundaryTarget->CharacterDamageTypeFactors.Reset();
        BoundaryTarget->SetWeaponMultiplayerRules(bMultiplayer);
        FString DamageError;
        TestTrue(FString(Label) + TEXT(" accepted"), BoundaryTarget->ApplyDecodedWeaponDamage(
            100.0f, TEXT("bullet"), nullptr, DamageError));
        TestEqual(FString(Label) + TEXT(" actual death transition"), BoundaryTarget->bCombatDead, bExpectedDead);
        TestEqual(FString(Label) + TEXT(" remaining life"), BoundaryTarget->CurrentLife,
            bExpectedDead && InitialLife >= 100.0f ? -0.1f : InitialLife - 100.0f);
    };
    CheckLethalBoundary(TEXT("SP below half-point residual"),
        std::nextafter(100.5f, 0.0f), false, true);
    CheckLethalBoundary(TEXT("SP half-point residual is lethal"), 100.5f, false, true);
    CheckLethalBoundary(TEXT("SP above half-point residual survives"),
        std::nextafter(100.5f, std::numeric_limits<float>::infinity()), false, false);
    CheckLethalBoundary(TEXT("MP shares half-point lethal threshold"), 100.5f, true, true);
    CheckLethalBoundary(TEXT("SP exact depletion uses negative sentinel"), 100.0f, false, true);
    CheckLethalBoundary(TEXT("MP exact depletion uses negative sentinel"), 100.0f, true, true);
    CheckLethalBoundary(TEXT("SP preserves overkill health"), 50.0f, false, true);
    CheckLethalBoundary(TEXT("MP preserves overkill health"), 50.0f, true, true);
    return !HasAnyErrors();
}
#endif
