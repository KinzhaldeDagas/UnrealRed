#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAISightSnapshotRuntimeTest,
    "UnrealRed.AI.Alt.SightSnapshotRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAISightSnapshotRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("SightSnapshotRuntime requires -RFInstallDir=<selected Red Faction installation>."));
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_sight_snapshot_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("The sensory regression owns a real game world"), Fixture.World)) { return false; }
    FString Error;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("The fixture has an install source"), Install) ||
        !TestTrue(TEXT("The real weapon source is selected locally"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    // Advance only this fixture's observation clock. No world tick is run:
    // every sense delivery below goes through RegisterStimulus/ProcessStimuli.
    Fixture.World->TimeSeconds = 100.0;
    auto* Shooter = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    auto* Player = Fixture.World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("The actual combat character spawns"), Shooter) ||
        !TestNotNull(TEXT("The actual target character spawns"), Target) ||
        !TestNotNull(TEXT("The Alt controller spawns"), Controller) ||
        !TestNotNull(TEXT("The target's player controller spawns"), Player)) { return false; }
    Shooter->CurrentLife = Shooter->MaximumLife = 100.0f;
    Shooter->bLifeInitialized = true;
    Shooter->bPreviewEnemy = true;
    Shooter->AIPipeline = ERedFactionAIPipeline::Unreal;
    Shooter->SetActorLocation(FVector(0, 0, 96));
    Target->CurrentLife = Target->MaximumLife = 100.0f;
    Target->bLifeInitialized = true;
    Target->SetActorLocation(FVector(1000, 0, 96));
    Target->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    Controller->Possess(Shooter);
    Controller->DispatchBeginPlay();
    Player->Possess(Target);
    Target->SetPlayerState(Fixture.World->SpawnActor<APlayerState>());
    auto* Perception = Controller->AIPerceptionComponent.Get();
    if (!TestNotNull(TEXT("The controller owns its real perception component"), Perception)) { return false; }
    const auto Sight = [&](const FVector& Location, const float Age = 0.0f,
        const float Strength = 1.0f, const FAIStimulus::FResult Result = FAIStimulus::SensingSucceeded)
    {
        FAIStimulus Stimulus(*GetDefault<UAISense_Sight>(), Strength, Location,
            Shooter->GetActorLocation(), Result);
        // Match sight's change-only notification policy. Our component must
        // still expose a newly accepted successful sample to the controller.
        Stimulus.SetWantsNotifyOnlyOnValueChange(true);
        Stimulus.SetStimulusAge(Age);
        Perception->RegisterStimulus(Target, Stimulus);
        Perception->ProcessStimuli();
    };
    const FVector FirstLocation = Target->GetActorLocation();
    const FVector FirstVelocity(120, 0, 0);
    Shooter->bRetailMissionAIHolsterState = true;
    Shooter->PreviewEnemyInterestRetargetSeconds = 0.0f;
    Shooter->PreviewEnemyCombatTargetThinkSeconds = 0.0f;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestFalse(TEXT("An unseen player's live position cannot become Alt idle interest"),
        Shooter->PreviewEnemyInterestLocation.Equals(FirstLocation, 0.0));
    Target->GetCharacterMovement()->Velocity = FirstVelocity;
    Sight(FirstLocation);
    FVector Location, Velocity;
    float Age = 0.0f;
    TestTrue(TEXT("An actual successful sight sample is admitted"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age));
    TestTrue(TEXT("Sight exposes the stored position and delivery-time velocity"),
        Location.Equals(FirstLocation, 0.0) && Velocity.Equals(FirstVelocity, 0.0));
    TestEqual(TEXT("Initial sight samples the observed health"),
        Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownHealthFraction, 1.0f);

    Target->SetActorLocation(FVector(-1500, 1100, 96));
    Target->GetCharacterMovement()->Velocity = FVector(0, 950, 0);
    Target->CurrentLife = 10;
    for (int32 Query = 0; Query < 3; ++Query)
    {
        TestEqual(TEXT("The observable target remains selectable from its stored sight"),
            Controller->ResolveUnrealCombatTarget(4200), static_cast<APawn*>(Target));
    }
    TestTrue(TEXT("Silent relocation never changes the successful sight snapshot"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age) &&
            Location.Equals(FirstLocation, 0.0) && Velocity.Equals(FirstVelocity, 0.0));
    const auto& FirstMemory = Controller->ThreatMemoryByPawn.FindChecked(Target);
    TestTrue(TEXT("Queries cannot sample hidden health or renew observation time"),
        FirstMemory.LastKnownHealthFraction == 1.0f && FirstMemory.LastSensedTimeSeconds == 100.0);

    Shooter->bRetailMissionAIHolsterState = true;
    Shooter->PreviewEnemyCombatTargetThinkSeconds = 0.0f;
    Shooter->PreviewEnemyCombatWeaponThinkSeconds = 1000.0f;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("The real combat update commits the observed position, not the silently moved pawn"),
        Shooter->bPreviewEnemyHasCombatTarget && Shooter->PreviewEnemyCombatTargetLocation.Equals(
            FirstLocation + FVector(0, 0, 46), 0.0));

    Fixture.World->TimeSeconds = 101.0;
    Perception->AgeStimuli(1.0f);
    Controller->ResolveUnrealCombatTarget(4200);
    TestEqual(TEXT("Aged successful sight does not gain a new timestamp from a query"),
        Controller->ThreatMemoryByPawn.FindChecked(Target).LastSensedTimeSeconds, 100.0);
    const FVector FreshLocation(600, 200, 96);
    Target->SetActorLocation(FreshLocation);
    Target->GetCharacterMovement()->Velocity = FVector(0, 100, 0);
    Target->CurrentLife = 40;
    Sight(FreshLocation);
    TestTrue(TEXT("A second successful sight sample refreshes despite unchanged success state"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age) &&
            Location.Equals(FreshLocation, 0.0) && Velocity.Equals(FVector(0, 100, 0), 0.0));
    TestTrue(TEXT("Only the new delivered sample refreshes health and observation time"),
        FMath::IsNearlyEqual(Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownHealthFraction, 0.4f) &&
            Controller->ThreatMemoryByPawn.FindChecked(Target).LastSensedTimeSeconds == 101.0);

    Fixture.World->TimeSeconds = 102.0;
    Sight(FVector(2100, -800, 96), 2.0f, 10.0f);
    TestTrue(TEXT("An older stronger UE stimulus cannot regress the newer threat memory"),
        Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownLocation.Equals(FreshLocation, 0.0) &&
            Controller->ThreatMemoryByPawn.FindChecked(Target).LastSensedTimeSeconds == 101.0);
    TestFalse(TEXT("An obsolete stored position cannot be paired with a newer velocity snapshot"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age));
    Sight(FreshLocation);
    TestTrue(TEXT("Fresh sight replaces the obsolete store and restores sight admission"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age));

    Fixture.World->TimeSeconds = 110.0;
    Target->CurrentLife = 5;
    Target->GetCharacterMovement()->Velocity = FVector(900, 900, 0);
    Sight(FVector(800, 200, 96), 3.0f, 20.0f);
    TestTrue(TEXT("An aged but current observation keeps its source age and conservative zero velocity"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age) && Age == 3.0f && Velocity.IsZero());
    TestTrue(TEXT("Aged sight does not sample present-day health or reset age to receipt time"),
        FMath::IsNearlyEqual(Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownHealthFraction, 0.4f) &&
            Controller->ThreatMemoryByPawn.FindChecked(Target).LastSensedTimeSeconds == 107.0);
    Fixture.World->TimeSeconds = 107.0 + FRedFactionAIPipelineProfile::ForPipeline(
        ERedFactionAIPipeline::Unreal).ThreatMemorySeconds + 0.1;
    TestFalse(TEXT("World-time expiry rejects a still-successful UE store without query renewal"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age));
    TestNull(TEXT("An expired target has no observable selection merely because UE still retains its record"),
        Controller->ResolveUnrealCombatTarget(4200));

    Fixture.World->TimeSeconds = 200.0;
    Target->CurrentLife = 100;
    Target->GetCharacterMovement()->Velocity = FVector::ZeroVector;
    Target->SetActorLocation(FVector(300, 0, 96));
    Sight(Target->GetActorLocation());
    const FVector BeforeLoss = Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownLocation;
    Sight(FVector(2000, 2000, 96), 0.0f, 1.0f, FAIStimulus::SensingFailed);
    TestFalse(TEXT("Failed sight at age zero is not a fresh successful observation"), Controller->HasUnrealLineOfSightTo(Target));
    TestTrue(TEXT("Failed sight preserves the last known observation rather than its failed-test position"),
        Controller->ThreatMemoryByPawn.FindChecked(Target).LastKnownLocation.Equals(BeforeLoss, 0.0));
    Sight(Target->GetActorLocation());

    if (!TestTrue(TEXT("A real loaded retail rifle establishes a meaningful final-fire guard"),
        Shooter->AcquireWeaponInternal(TEXT("Assault Rifle"), FString(), FString(), 84, false, false, Error)))
    {
        AddError(Error);
        return false;
    }
    const int32 Rifle = Shooter->FindOwnedWeaponIndexByName(TEXT("Assault Rifle"));
    if (!TestTrue(TEXT("The rifle receipt created actual inventory"), Shooter->OwnedWeapons.IsValidIndex(Rifle))) { return false; }
    Shooter->EquippedWeaponIndex = Rifle;
    Shooter->EquippedWeaponName = TEXT("Assault Rifle");
    Shooter->EquippedWeaponActionRecord = FRedFactionFpgunActionRecord();
    Shooter->bRetailMissionAIHolsterState = false;
    Shooter->bPreviewEnemyWeaponReady = true;
    Shooter->bPreviewEnemyWeaponReadinessTransitionsSuppressed = true;
    Shooter->UpdatePreviewEnemyCombatTarget(Target, Target->GetActorLocation() + FVector(0, 0, 46),
        ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Seen);
    bool bAltFire = false;
    TestTrue(TEXT("A possessed player with actual sight admits a loaded firing mode"),
        Shooter->TrySelectAltAICombatFireMode(Target, 300.0f, bAltFire));
    const int32 LoadedBeforeUnpossess = Shooter->OwnedWeapons[Rifle].LoadedAmmo;
    Player->UnPossess();
    TestFalse(TEXT("A former player is no longer an eligible Alt combat target"), Controller->IsEligibleUnrealCombatTarget(Target));
    TestFalse(TEXT("The final firing planner rejects an unpossessed cached target"),
        Shooter->TrySelectAltAICombatFireMode(Target, 300.0f, bAltFire));
    Shooter->PreviewEnemyCombatTargetThinkSeconds = 1.0f;
    Shooter->PreviewEnemyCombatFireThinkSeconds = 0.0f;
    Shooter->UpdatePreviewEnemyMovement(0.01f);
    TestFalse(TEXT("The actual cached-target combat path clears the former player"), Shooter->bPreviewEnemyHasCombatTarget);
    TestEqual(TEXT("Rejected cached-target firing cannot consume the loaded rifle"),
        Shooter->OwnedWeapons[Rifle].LoadedAmmo, LoadedBeforeUnpossess);
    Shooter->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestTrue(TEXT("Original generic target admission retains its separate decoded contract"),
        Shooter->IsValidPreviewEnemyCombatTarget(Target));
    TestFalse(TEXT("Original cannot obtain an Unreal sight observation"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age));
    return !HasAnyErrors();
}
#endif
