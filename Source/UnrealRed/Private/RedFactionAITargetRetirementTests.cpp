#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAITargetRetirementRuntimeTest,
    "UnrealRed.AI.Alt.TargetRetirementRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAITargetRetirementRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("TargetRetirementRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedTargetWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedTargetWorld()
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_target_retirement_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    UWorld* World = Fixture.World;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("The target retirement world failed to initialize.") : Error);
        return false;
    }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    // Only the observation/fire-admission clock advances in this fixture.
    // Every tested sense sample is delivered through the real component queue.
    World->TimeSeconds = 100.0;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(0, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(300, 0, 96), FRotator::ZeroRotator, Spawn);
    auto* Controller = World->SpawnActor<ARedFactionAIController>();
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Level = World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Body || !Target || !Controller || !Player || !Level)
    {
        AddError(TEXT("The live target retirement actors failed to spawn."));
        return false;
    }
    Level->ImportedLevel.LogicalFileName = TEXT("target_retirement_fixture.rfl");
    Level->bCreateCollision = false;
    Level->bEnableGeomod = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    const auto InitializeLiveBody = [&](ARedFactionBrowserCharacter* Character)
    {
        Character->CurrentLife = Character->MaximumLife = 500;
        Character->CurrentArmor = Character->MaximumArmor = 0;
        Character->bLifeInitialized = true;
        Character->CharacterDamageTypeFactors.Reset();
        Character->GetCapsuleComponent()->SetCapsuleSize(42, 96);
        Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Character->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Character->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Character->GetCharacterMovement()->Velocity = FVector::ZeroVector;
        Character->GetCharacterMovement()->SetComponentTickEnabled(false);
        Character->SetActorTickEnabled(false);
        return TestTrue(TEXT("A positive-fire fixture keeps its initialized body/action ownership coherent"),
            Character->HasActorBegunPlay() && Character->bCharacterVisualLoaded && Character->LoadedVisualMeshAsset.IsValid());
    };
    if (!InitializeLiveBody(Body) || !InitializeLiveBody(Target)) { return false; }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->PreviewEnemyLevelActor = Level;
    Body->bPreviewEnemyWeaponReady = true;
    Body->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Body->PreviewEnemyCombatWeaponThinkSeconds = 1000;
    Body->PreviewEnemyCombatStrafeSeconds = 1000;
    Body->PreviewEnemyCombatTargetThinkSeconds = 1000;
    Body->PreviewEnemyInterestRetargetSeconds = 1000;
    Body->PreviewEnemyRetargetSeconds = 1000;
    Body->PreviewEnemyActionThinkSeconds = 1000;
    Body->PreviewEnemyDesiredMoveSpeed = 450;
    Controller->Possess(Body);
    Player->Possess(Target);
    APlayerState* TargetPlayerState = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("The player owns a real PlayerState fixture"), TargetPlayerState)) { return false; }
    Target->SetPlayerState(TargetPlayerState);
    Controller->SetActorTickEnabled(false);
    Player->SetActorTickEnabled(false);
    Level->SetActorTickEnabled(false);
    {
        TGuardValue<bool> UninitializedLife(Target->bLifeInitialized, false);
        TestFalse(TEXT("Uninitialized life cannot qualify as an Unreal combat target"), Target->IsAltAICombatTargetAvailable());
        TestFalse(TEXT("Controller admission rejects an uninitialized live body"), Controller->IsEligibleUnrealCombatTarget(Target));
    }
    for (const float InvalidLife : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
    {
        TGuardValue<float> InvalidLifeGuard(Target->CurrentLife, InvalidLife);
        TestFalse(TEXT("Nonpositive or nonfinite life cannot qualify as an Unreal combat target"), Target->IsAltAICombatTargetAvailable());
        TestFalse(TEXT("Controller admission rejects invalid target life"), Controller->IsEligibleUnrealCombatTarget(Target));
    }
    {
        TGuardValue<bool> CorpsePresentation(Target->bMultiplayerCorpsePresentation, true);
        TestFalse(TEXT("A retained corpse presentation cannot qualify as an Unreal combat target"), Target->IsAltAICombatTargetAvailable());
        TestFalse(TEXT("Controller admission rejects corpse presentation"), Controller->IsEligibleUnrealCombatTarget(Target));
    }
    TestTrue(TEXT("Guarded invalid-state controls restore the live target"), Target->IsAltAICombatTargetAvailable());
    if (!TestTrue(TEXT("The real retail handgun receipt succeeds"), Body->AcquireWeaponInternal(
            TEXT("12mm handgun"), FString(), FString(), 48, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Handgun = Body->FindOwnedWeaponIndexByName(TEXT("12mm handgun"));
    if (!TestTrue(TEXT("The actual handgun inventory record exists"), Body->OwnedWeapons.IsValidIndex(Handgun))) { return false; }
    Body->EquippedWeaponIndex = Handgun;
    Body->EquippedWeaponName = TEXT("12mm handgun");
    Body->EquippedWeaponMeshAsset = FRedFactionMeshAsset();
    Body->EquippedWeaponBindTransforms.Reset();
    Body->EquippedWeaponCurrentTransforms.Reset();
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Body->NextPrimaryFireAllowedTimeSeconds = 0;
    Body->NextAltFireAllowedTimeSeconds = 1000;
    FRedFactionWeaponRuntimeProfile Profile;
    Body->GetEquippedWeaponRuntimeProfile(false, Profile);
    TestEqual(TEXT("The retail handgun has the expected loaded clip"), Profile.ClipSize, 16);
    TestEqual(TEXT("The real primary event costs one round"), Profile.PrimaryAmmoCost, 1);
    TestEqual(TEXT("The real handgun is hitscan"), Profile.ImpactMode, ERedFactionWeaponImpactMode::Hitscan);
    auto* Perception = Controller->AIPerceptionComponent.Get();
    if (!TestNotNull(TEXT("The shooter owns its actual perception component"), Perception)) { return false; }
    Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    const auto QueueSight = [&](APawn* Source, const FVector& Location)
    {
        FAIStimulus Stimulus(*GetDefault<UAISense_Sight>(), 1.0f, Location,
            Body->GetActorLocation(), FAIStimulus::SensingSucceeded);
        Stimulus.SetWantsNotifyOnlyOnValueChange(true);
        Perception->RegisterStimulus(Source, Stimulus);
    };
    const auto QueueAllSenses = [&](APawn* Source, const FVector& Location)
    {
        QueueSight(Source, Location);
        Perception->RegisterStimulus(Source, FAIStimulus(*GetDefault<UAISense_Hearing>(), 1.0f,
            Location + FVector(0, 20, 0), Body->GetActorLocation(), FAIStimulus::SensingSucceeded));
        Perception->RegisterStimulus(Source, FAIStimulus(*GetDefault<UAISense_Damage>(), 20.0f,
            Location + FVector(0, 40, 0), Body->GetActorLocation(), FAIStimulus::SensingSucceeded));
    };
    const auto StepCombat = [&]()
    {
        Body->PreviewEnemyCombatFireThinkSeconds = 0;
        Body->UpdatePreviewEnemyMovement(0.01f);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    };
    QueueSight(Target, Target->GetActorLocation());
    Perception->ProcessStimuli();
    FVector Location, Velocity;
    float Age = 0;
    if (!TestTrue(TEXT("An initialized live possessed target is available"), Target->IsAltAICombatTargetAvailable()) ||
        !TestTrue(TEXT("The controller admits the actual player owner"), Controller->IsEligibleUnrealCombatTarget(Target)) ||
        !TestTrue(TEXT("Processed sight actually admits the target"), Controller->GetUnrealSightObservation(Target, Location, Velocity, Age)))
    {
        return false;
    }
    TestEqual(TEXT("The real selector returns the observed player"), Controller->ResolveUnrealCombatTarget(4000), static_cast<APawn*>(Target));
    Body->UpdatePreviewEnemyCombatTarget(Target, Target->GetActorLocation() + FVector(0, 0, 46),
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    const int32 InitialLoaded = Body->OwnedWeapons[Handgun].LoadedAmmo;
    const int32 InitialReserve = Body->OwnedWeapons[Handgun].AmmoCount;
    StepCombat();
    if (!TestEqual(TEXT("The positive actual shot consumes one loaded round"),
            Body->OwnedWeapons[Handgun].LoadedAmmo, InitialLoaded - 1) ||
        !TestTrue(TEXT("The positive actual shot damages the real live target"), Target->CurrentLife < 500 && Target->CurrentLife > 0))
    {
        return false;
    }
    TestEqual(TEXT("The positive shot preserves the shared reserve"), Body->OwnedWeapons[Handgun].AmmoCount, InitialReserve);
    TestTrue(TEXT("The positive shot arms its real cooldown"), Body->NextPrimaryFireAllowedTimeSeconds > World->GetTimeSeconds());
    const float TargetLifeAfterShot = Target->CurrentLife;
    const int32 LoadedAfterShot = Body->OwnedWeapons[Handgun].LoadedAmmo;
    const double PrimaryDeadline = Body->NextPrimaryFireAllowedTimeSeconds;
    World->TimeSeconds = PrimaryDeadline + 0.1;
    Body->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    bool bAltFire = true;
    if (!TestTrue(TEXT("The real shooter is ready for another event before retirement"),
        Body->TrySelectAltAICombatFireMode(Target, 300, bAltFire))) { return false; }
    TestFalse(TEXT("The handgun's non-launch alternate is not selected"), bAltFire);

    // Queue these while the source is still eligible, then retire it before
    // processing. The target deliberately remains alive, possessed and solid.
    QueueAllSenses(Target, FVector(320, 50, 96));
    Target->ReleaseRuntimeMemory();
    TestTrue(TEXT("Runtime release is terminal without destroying this actor"),
        Target->bRuntimeMemoryReleased && IsValid(Target) && !Target->IsActorBeingDestroyed());
    TestTrue(TEXT("The released target still has real initialized player ownership"),
        Target->IsActorInitialized() && Target->IsPlayerControlled() &&
        Target->GetController() == Player && Player->GetPawn() == Target);
    TestTrue(TEXT("Runtime retirement is independent of health/death"),
        Target->CurrentLife == TargetLifeAfterShot && !Target->IsCombatDead());
    const FVector ShotOrigin = Body->ResolveAltAIWeaponFireOrigin(Profile, false);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionTargetRetirementFixture), true, Body);
    FHitResult Hit;
    TestTrue(TEXT("The retired target still has a real queryable capsule"), World->LineTraceSingleByChannel(
        Hit, ShotOrigin, Target->GetActorLocation() + FVector(0, 0, 46), ECC_Visibility, Query) && Hit.GetActor() == Target);
    TestFalse(TEXT("A terminally released body is no longer available to Unreal combat"), Target->IsAltAICombatTargetAvailable());
    Perception->ProcessStimuli();
    FActorPerceptionBlueprintInfo RetiredInfo;
    TestTrue(TEXT("The real engine perception store processed the deferred source entries"),
        Perception->GetActorsPerception(Target, RetiredInfo) && RetiredInfo.LastSensedStimuli.Num() >= 3);
    const auto CheckRejectedTarget = [&](ARedFactionBrowserCharacter* Candidate, const FString& Prefix)
    {
        TestFalse(*FString::Printf(TEXT("%s fails controller admission"), *Prefix), Controller->IsEligibleUnrealCombatTarget(Candidate));
        TestFalse(*FString::Printf(TEXT("%s fails the character's central target boundary"), *Prefix), Body->IsValidPreviewEnemyCombatTarget(Candidate));
        TestFalse(*FString::Printf(TEXT("%s cannot provide sight"), *Prefix), Controller->GetUnrealSightObservation(Candidate, Location, Velocity, Age));
        TestFalse(*FString::Printf(TEXT("%s cannot provide remembered location"), *Prefix), Controller->GetUnrealLastKnownTargetLocation(Candidate, Location, Age));
        TestNull(*FString::Printf(TEXT("%s cannot be selected"), *Prefix), Controller->ResolveUnrealCombatTarget(4000));
        TestFalse(*FString::Printf(TEXT("%s is pruned from usable threat memory"), *Prefix), Controller->ThreatMemoryByPawn.Contains(Candidate));
        TestFalse(*FString::Printf(TEXT("%s cannot admit a ready weapon mode"), *Prefix), Body->TrySelectAltAICombatFireMode(Candidate, 300, bAltFire));
    };
    CheckRejectedTarget(Target, TEXT("Released target with deferred stimuli"));
    StepCombat();
    TestFalse(TEXT("Actual cached-target combat clears the retired actor"), Body->bPreviewEnemyHasCombatTarget);
    TestEqual(TEXT("Retired-target fire preserves loaded ammunition"), Body->OwnedWeapons[Handgun].LoadedAmmo, LoadedAfterShot);
    TestEqual(TEXT("Retired-target fire preserves reserve ammunition"), Body->OwnedWeapons[Handgun].AmmoCount, InitialReserve);
    TestEqual(TEXT("Retired-target fire preserves the expired real primary deadline"), Body->NextPrimaryFireAllowedTimeSeconds, PrimaryDeadline);
    TestEqual(TEXT("Retired-target fire preserves alternate cooldown"), Body->NextAltFireAllowedTimeSeconds, 1000.0);
    TestEqual(TEXT("Retired-target fire cannot damage a released body"), Target->CurrentLife, TargetLifeAfterShot);
    TestFalse(TEXT("Retired-target fire cannot start a burst"), Body->bPreviewEnemyWeaponBurstActive);
    TestFalse(TEXT("Retired-target fire cannot start continuous fire"), Body->bContinuousWeaponFireActive);

    QueueAllSenses(Target, FVector(340, -50, 96));
    Perception->ProcessStimuli();
    CheckRejectedTarget(Target, TEXT("Released target with newly delivered sight/hearing/damage"));
    TestFalse(TEXT("Late stimuli cannot recreate a retired target's threat row"), Controller->ThreatMemoryByPawn.Contains(Target));
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    TestTrue(TEXT("Original retains its existing separate central target-admission contract"), Body->IsValidPreviewEnemyCombatTarget(Target));
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;

    // A second live body isolates actual controller ownership from terminal
    // retirement. Retained replicated PlayerState alone passes UE's historical
    // IsPlayerControlled query but must not impersonate a possessed player.
    auto* OwnershipTarget = World->SpawnActor<ARedFactionBrowserCharacter>(FVector(300, 0, 96), FRotator::ZeroRotator, Spawn);
    if (!OwnershipTarget || !InitializeLiveBody(OwnershipTarget)) { return false; }
    Target->SetActorLocation(FVector(1000, 1000, 96));
    Player->Possess(OwnershipTarget);
    APlayerState* OwnershipPlayerState = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("The ownership control has a real PlayerState"), OwnershipPlayerState)) { return false; }
    OwnershipTarget->SetPlayerState(OwnershipPlayerState);
    QueueSight(OwnershipTarget, OwnershipTarget->GetActorLocation());
    Perception->ProcessStimuli();
    TestTrue(TEXT("The second live body is available before and after ownership changes"), OwnershipTarget->IsAltAICombatTargetAvailable());
    if (!TestTrue(TEXT("The real second player possession is admitted"), Controller->IsEligibleUnrealCombatTarget(OwnershipTarget)) ||
        !TestTrue(TEXT("Fresh processed sight admits the second live target"), Controller->GetUnrealSightObservation(OwnershipTarget, Location, Velocity, Age))) { return false; }
    Body->UpdatePreviewEnemyCombatTarget(OwnershipTarget, OwnershipTarget->GetActorLocation() + FVector(0, 0, 46),
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    TestTrue(TEXT("The actual ready handgun can fire at the owned second body"),
        Body->TrySelectAltAICombatFireMode(OwnershipTarget, 300, bAltFire));
    QueueSight(OwnershipTarget, FVector(310, 0, 96));
    Player->UnPossess();
    OwnershipTarget->SetPlayerState(OwnershipPlayerState);
    TestTrue(TEXT("A retained PlayerState alone still satisfies UE IsPlayerControlled"), OwnershipTarget->IsPlayerControlled());
    TestTrue(TEXT("The ownership discriminator has no actual pawn/controller relationship"),
        OwnershipTarget->GetController() == nullptr && Player->GetPawn() == nullptr);
    TestTrue(TEXT("The unowned control remains an otherwise live runtime body"), OwnershipTarget->IsAltAICombatTargetAvailable());
    Perception->ProcessStimuli();
    CheckRejectedTarget(OwnershipTarget, TEXT("Live body with only a retained PlayerState"));
    StepCombat();
    TestFalse(TEXT("Actual cached-target combat clears the unowned live body"), Body->bPreviewEnemyHasCombatTarget);
    TestEqual(TEXT("Unowned-target fire preserves loaded ammo"), Body->OwnedWeapons[Handgun].LoadedAmmo, LoadedAfterShot);
    TestEqual(TEXT("Unowned-target fire preserves reserve ammo"), Body->OwnedWeapons[Handgun].AmmoCount, InitialReserve);
    TestEqual(TEXT("Unowned-target fire preserves the real primary deadline"), Body->NextPrimaryFireAllowedTimeSeconds, PrimaryDeadline);
    TestEqual(TEXT("Unowned-target fire preserves alternate cooldown"), Body->NextAltFireAllowedTimeSeconds, 1000.0);
    TestEqual(TEXT("Unowned-target fire preserves live body health"), OwnershipTarget->CurrentLife, 500.0f);
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    TestTrue(TEXT("Original central admission retains its generic living-pawn rule"), Body->IsValidPreviewEnemyCombatTarget(OwnershipTarget));
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Player->Possess(OwnershipTarget);
    OwnershipTarget->SetPlayerState(OwnershipPlayerState);
    QueueSight(OwnershipTarget, OwnershipTarget->GetActorLocation());
    Perception->ProcessStimuli();
    TestTrue(TEXT("Actual ownership and new sight restore the nonretired control"),
        Controller->IsEligibleUnrealCombatTarget(OwnershipTarget) &&
        Controller->GetUnrealSightObservation(OwnershipTarget, Location, Velocity, Age));
    AddInfo(FString::Printf(TEXT("Target retirement: positive_damage=%.3f loaded=%d->%d reserve=%d cooldown=%.3f retired_possession_preserved_at_release=1 retained_PlayerState_without_controller_rejected=1"),
        500.0f - TargetLifeAfterShot, InitialLoaded, LoadedAfterShot, InitialReserve, PrimaryDeadline));
    return !HasAnyErrors();
}
#endif
