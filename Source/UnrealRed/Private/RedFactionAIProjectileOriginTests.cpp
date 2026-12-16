#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionWeaponProjectileActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIProjectileOriginRuntimeTest,
    "UnrealRed.AI.Alt.ProjectileOriginRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIProjectileOriginRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("ProjectileOriginRuntime requires -RFInstallDir=<selected Red Faction installation>."));
        return false;
    }
    struct FScopedWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_projectile_origin_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("Projectile clearance owns a real physics world"), Fixture.World)) { return false; }
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!TestNotNull(TEXT("The fixture owns its install selection"), Install) ||
        !TestTrue(TEXT("The real retail weapon source is selected"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Shooter = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(
        FVector(0, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(
        FVector(1500, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    auto* Player = Fixture.World->SpawnActor<APlayerController>();
    if (!Shooter || !Target || !Level || !Controller || !Player)
    {
        AddError(TEXT("The projectile-origin runtime actors failed to spawn."));
        return false;
    }
    // A synthetic committed owner isolates launch geometry from whole-RFL
    // import. ConfigureProjectile still validates the actual ready generation.
    Level->ImportedLevel.LogicalFileName = TEXT("projectile_origin_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Shooter->CurrentLife = Shooter->MaximumLife = 100;
    Shooter->bLifeInitialized = true;
    Shooter->bPreviewEnemy = true;
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;
    Shooter->PreviewEnemyLevelActor = Level;
    Target->CurrentLife = Target->MaximumLife = 100;
    Target->bLifeInitialized = true;
    Target->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    Target->GetCharacterMovement()->Velocity = FVector::ZeroVector;
    Controller->Possess(Shooter);
    Player->Possess(Target);
    Target->SetPlayerState(Fixture.World->SpawnActor<APlayerState>());
    if (!TestTrue(TEXT("The actual grenade receipt succeeds"), Shooter->AcquireWeaponInternal(
            TEXT("Grenade"), FString(), FString(), 8, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Grenade = Shooter->FindOwnedWeaponIndexByName(TEXT("Grenade"));
    if (!TestTrue(TEXT("The retail grenade is owned"), Shooter->OwnedWeapons.IsValidIndex(Grenade))) { return false; }
    Shooter->EquippedWeaponIndex = Grenade;
    Shooter->EquippedWeaponName = TEXT("Grenade");
    Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Shooter->bPreviewEnemyWeaponReady = true;
    Shooter->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Shooter->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Shooter->NextPrimaryFireAllowedTimeSeconds = 0;
    Shooter->NextAltFireAllowedTimeSeconds = 1000;
    // Keep the real inventory/profile while deliberately removing the optional
    // visual: streaming can leave the muzzle unavailable at firing time.
    Shooter->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
    Shooter->EquippedWeaponBindTransforms.Reset();
    Shooter->EquippedWeaponCurrentTransforms.Reset();
    Shooter->EquippedWeaponMeshComponent->ClearAllMeshSections();
    FTransform Muzzle;
    FString Anchor;
    if (!TestFalse(TEXT("This fixture discriminates the real missing-muzzle fallback"),
            Shooter->GetEquippedWeaponFireTransform(false, Muzzle, Anchor))) { return false; }
    FRedFactionWeaponRuntimeProfile Profile;
    Shooter->GetEquippedWeaponRuntimeProfile(false, Profile);
    TestEqual(TEXT("Stock Grenade is a physical projectile"), Profile.ImpactMode,
        ERedFactionWeaponImpactMode::TimedExplosiveProjectile);
    TestTrue(TEXT("Stock Grenade preserves its authored from_eye flag"), Profile.bSpawnProjectileFromViewpoint);
    TestEqual(TEXT("Stock Grenade retains its 15 cm collision sphere"), Profile.ProjectileCollisionRadius, 15.0f);
    TestEqual(TEXT("Stock Grenade has deterministic zero AI spread"), Profile.AISpreadDegrees, 0.0f);
    const FVector EyeOrigin = Shooter->GetActorLocation() + FVector(0, 0, 54);
    const FVector MuzzleFallback = Shooter->GetActorLocation() + FVector(0, 0, 46);
    const FVector AimPoint = Target->GetActorLocation() + FVector(0, 0, 46);
    TestTrue(TEXT("Alt physical eye launch resolves to the actual spawn origin"),
        Shooter->ResolveAltAIWeaponFireOrigin(Profile, false).Equals(EyeOrigin, 0.0));
    FRedFactionWeaponRuntimeProfile MuzzleProfile = Profile;
    MuzzleProfile.bSpawnProjectileFromViewpoint = false;
    TestTrue(TEXT("Non-eye projectiles retain their muzzle fallback"),
        Shooter->ResolveAltAIWeaponFireOrigin(MuzzleProfile, false).Equals(MuzzleFallback, 0.0));
    FRedFactionWeaponRuntimeProfile HitscanProfile = Profile;
    HitscanProfile.ImpactMode = ERedFactionWeaponImpactMode::Hitscan;
    TestTrue(TEXT("Hitscan keeps its existing muzzle origin even with an eye flag"),
        Shooter->ResolveAltAIWeaponFireOrigin(HitscanProfile, false).Equals(MuzzleFallback, 0.0));
    // Exercise actual prop-point selection as well as the absent-muzzle path.
    // These are fixture anchors, not modifications to the retail weapon table.
    const FTransform SavedMeshTransform = Shooter->EquippedWeaponMeshComponent->GetComponentTransform();
    Shooter->EquippedWeaponMeshComponent->SetWorldTransform(FTransform::Identity);
    auto& PropPoints = Shooter->EquippedWeaponMeshAsset.Submeshes.AddDefaulted_GetRef().Lods.AddDefaulted_GetRef().PropPoints;
    auto& PrimaryMuzzle = PropPoints.AddDefaulted_GetRef();
    PrimaryMuzzle.Name = TEXT("muzzle_1");
    PrimaryMuzzle.Position = FVector(30, 15, 130);
    auto& AlternateMuzzle = PropPoints.AddDefaulted_GetRef();
    AlternateMuzzle.Name = TEXT("muzzle_2");
    AlternateMuzzle.Position = FVector(45, -15, 135);
    TestTrue(TEXT("A non-eye primary launch retains its actual selected prop point"),
        Shooter->ResolveAltAIWeaponFireOrigin(MuzzleProfile, false).Equals(FVector(30, 15, 130), 0.0));
    TestTrue(TEXT("A non-eye alternate launch retains its actual selected prop point"),
        Shooter->ResolveAltAIWeaponFireOrigin(MuzzleProfile, true).Equals(FVector(45, -15, 135), 0.0));
    TestTrue(TEXT("An eye launch ignores even an available selected muzzle"),
        Shooter->ResolveAltAIWeaponFireOrigin(Profile, false).Equals(EyeOrigin, 0.0));
    Shooter->EquippedWeaponMeshAsset.Submeshes.Reset();
    Shooter->EquippedWeaponMeshComponent->SetWorldTransform(SavedMeshTransform);
    Shooter->AIPipeline = ERedFactionAIPipeline::Original;
    TestTrue(TEXT("Original retains its existing muzzle-based aim"),
        Shooter->ResolveAltAIWeaponFireOrigin(Profile, false).Equals(MuzzleFallback, 0.0));
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;

    auto* Perception = const_cast<UAIPerceptionComponent*>(Controller->GetRedFactionPerceptionComponent());
    if (!TestNotNull(TEXT("The shooter owns a real sight listener"), Perception)) { return false; }
    Perception->RegisterStimulus(Target, FAIStimulus(*GetDefault<UAISense_Sight>(), 1.0f,
        Target->GetActorLocation(), Shooter->GetActorLocation(), FAIStimulus::SensingSucceeded));
    Perception->ProcessStimuli();
    Shooter->UpdatePreviewEnemyCombatTarget(Target, AimPoint,
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    auto* Blocker = Fixture.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("The thin physical occluder spawns"), Blocker)) { return false; }
    auto* Box = NewObject<UBoxComponent>(Blocker);
    Blocker->SetRootComponent(Box);
    Blocker->AddInstanceComponent(Box);
    Box->SetBoxExtent(FVector(2, 3, 1));
    Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Box->SetCollisionObjectType(ECC_WorldStatic);
    Box->SetCollisionResponseToAllChannels(ECR_Block);
    Box->SetCanEverAffectNavigation(false);
    Box->RegisterComponent();
    Blocker->SetActorLocation(FVector(80, 0, EyeOrigin.Z + Profile.ProjectileCollisionRadius - 1));
    TestFalse(TEXT("The upper occluder clears the old muzzle sphere path"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, MuzzleProfile, false));
    TestTrue(TEXT("The same occluder intersects the actual eye-launched sphere path"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    bool bAltFire = true;
    TestFalse(TEXT("The real grenade mode rejects an obstructed eye launch before cost"),
        Shooter->TrySelectAltAICombatFireMode(Target, 1500, bAltFire));
    const int32 AmmoBefore = Shooter->OwnedWeapons[Grenade].AmmoCount;
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    int32 ProjectileCount = 0;
    for (TActorIterator<ARedFactionWeaponProjectileActor> It(Fixture.World); It; ++It) { ++ProjectileCount; }
    TestEqual(TEXT("Obstructed actual combat creates no projectile"), ProjectileCount, 0);
    TestEqual(TEXT("Obstructed actual combat preserves grenade ammunition"), Shooter->OwnedWeapons[Grenade].AmmoCount, AmmoBefore);

    Blocker->SetActorLocation(FVector(80, 0, MuzzleFallback.Z - Profile.ProjectileCollisionRadius + 1));
    TestTrue(TEXT("The lower occluder blocks the old muzzle sphere path"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, MuzzleProfile, false));
    TestFalse(TEXT("The lower occluder leaves the actual eye sphere path clear"),
        Shooter->IsAltAIWeaponActionObstructed(Target, AimPoint, Profile, false));
    TestTrue(TEXT("The real grenade mode admits the clear eye launch"),
        Shooter->TrySelectAltAICombatFireMode(Target, 1500, bAltFire));
    TestFalse(TEXT("The fixture's ready primary mode is selected"), bAltFire);
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    ARedFactionWeaponProjectileActor* Launched = nullptr;
    ProjectileCount = 0;
    for (TActorIterator<ARedFactionWeaponProjectileActor> It(Fixture.World); It; ++It)
    {
        if (It->GetOwner() == Shooter) { Launched = *It; ++ProjectileCount; }
    }
    TestEqual(TEXT("Actual combat launches exactly one grenade"), ProjectileCount, 1);
    if (!TestNotNull(TEXT("The physical grenade survives production configuration"), Launched)) { return false; }
    TestTrue(TEXT("The configured projectile starts at the checked eye origin"), Launched->GetActorLocation().Equals(EyeOrigin, 0.001));
    const FVector ExpectedDirection = (AimPoint - EyeOrigin).GetSafeNormal();
    const FVector ActualDirection = Launched->ProjectileMovementComponent->Velocity.GetSafeNormal();
    TestTrue(TEXT("Actual velocity aims from the spawn origin at the observed stationary target"),
        ActualDirection.Equals(ExpectedDirection, 0.00001));
    TestFalse(TEXT("The old muzzle-derived direction cannot pass the launch assertion"),
        ActualDirection.Equals((AimPoint - MuzzleFallback).GetSafeNormal(), 0.00001));
    TestTrue(TEXT("Production projectile movement retains the retail launch speed"),
        FMath::IsNearlyEqual(static_cast<float>(Launched->ProjectileMovementComponent->Velocity.Size()),
            Profile.ProjectileSpeed, 0.001f));
    TestEqual(TEXT("Production collision retains the retail sphere radius"),
        Launched->CollisionSphereComponent->GetUnscaledSphereRadius(), Profile.ProjectileCollisionRadius);
    TestTrue(TEXT("The same actual launch consumes its grenade cost"), Shooter->OwnedWeapons[Grenade].AmmoCount < AmmoBefore);
    return !HasAnyErrors();
}
#endif
